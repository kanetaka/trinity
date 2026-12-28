#include "scene/io/rgbd_video_recorder.h"
#include <algorithm>
#include <cstring>
#include <nlohmann/json.hpp>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

using namespace tri;

namespace
{
    constexpr AVRational MICROSECOND_TIME_BASE = { 1, 1000000 };
    constexpr int64_t MIN_PTS_STEP_US = 1000; // 1 ms, matching Matroska default timecode scale
    constexpr double DEPTH_UNIT_METERS = 0.001;

    std::string FormatAvError(const std::string& context, int errnum)
    {
        char err_buf[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(errnum, err_buf, sizeof(err_buf));
        return context + ": " + err_buf;
    }

    int64_t ComputeRgbBitrate(int width, int height, int fps)
    {
        // Roughly 0.25 bits per pixel per frame, clamped to a practical range for OpenH264.
        const int64_t pixels_per_sec = static_cast<int64_t>(width) * height * fps;
        const int64_t target = pixels_per_sec / 4;
        return std::clamp<int64_t>(target, 2000000, 20000000);
    }

    const char* DistortionModelToString(CameraDistortionModel model)
    {
        switch (model)
        {
            case CameraDistortionModel::Pinhole: return "pinhole";
            case CameraDistortionModel::Rational6kt: return "rational_6kt";
            case CameraDistortionModel::BrownConrady:
            default: return "brown_conrady";
        }
    }

    nlohmann::json SerializeCameraIntrinsics(const CameraIntrinsics& intr)
    {
        return nlohmann::json
        {
            { "width", intr.width },
            { "height", intr.height },
            { "model", DistortionModelToString(intr.model) },
            { "fx", intr.fx },
            { "fy", intr.fy },
            { "cx", intr.cx },
            { "cy", intr.cy },
            {
                "distortion",
                {
                    { "k1", intr.k1 },
                    { "k2", intr.k2 },
                    { "k3", intr.k3 },
                    { "k4", intr.k4 },
                    { "k5", intr.k5 },
                    { "k6", intr.k6 },
                    { "p1", intr.p1 },
                    { "p2", intr.p2 },
                    { "codx", intr.codx },
                    { "cody", intr.cody },
                    { "metric_radius", intr.metric_radius }
                }
            }
        };
    }

    std::string SerializeFrameMetadataJson(
        size_t frame_index,
        int64_t timestamp_us,
        const RgbdFrameMetadata& metadata)
    {
        nlohmann::json j = SerializeCameraIntrinsics(metadata.depth_intrinsics);
        j["frame_index"] = frame_index;
        j["timestamp_us"] = timestamp_us;
        j["depth_unit_meters"] = DEPTH_UNIT_METERS;
        j["aligned"] = metadata.aligned;
        j["undistorted"] = metadata.undistorted;

        if (!metadata.aligned)
        {
            j["color_camera"] = SerializeCameraIntrinsics(metadata.color_intrinsics);
            j["depth_to_color"] =
            {
                { "rotation", metadata.depth_to_color.rotation },
                { "translation_meters", metadata.depth_to_color.translation_meters }
            };
        }

        return j.dump();
    }
} // namespace

RgbdVideoRecorder::~RgbdVideoRecorder()
{
    if (is_open_)
    {
        std::string ignored_error;
        Close(ignored_error);
    }
    else
    {
        Cleanup();
    }
}

bool RgbdVideoRecorder::Open(const RgbdRecorderConfig& config, std::string& out_error)
{
    if (is_open_)
    {
        out_error = "Recorder is already open.";
        return false;
    }

    if (config.output_path.empty())
    {
        out_error = "Output path is empty.";
        return false;
    }

    if (config.rgb_width <= 0 || config.rgb_height <= 0 ||
        (config.rgb_width % 2) != 0 || (config.rgb_height % 2) != 0)
    {
        out_error = "RGB frame dimensions must be positive even integers for H.264 encoding.";
        return false;
    }

    if (config.depth_width <= 0 || config.depth_height <= 0)
    {
        out_error = "Depth frame dimensions must be positive integers.";
        return false;
    }

    if (config.fps <= 0)
    {
        out_error = "Frame rate must be positive.";
        return false;
    }

    rgb_width_ = config.rgb_width;
    rgb_height_ = config.rgb_height;
    depth_width_ = config.depth_width;
    depth_height_ = config.depth_height;
    fps_ = config.fps;

    int ret = avformat_alloc_output_context2(&format_ctx_, nullptr, "matroska", config.output_path.c_str());
    if (ret < 0 || !format_ctx_)
    {
        out_error = FormatAvError("Failed to allocate Matroska output context", ret);
        Cleanup();
        return false;
    }

    if (!InitializeRgbStream(config, out_error) ||
        !InitializeDepthStream(config, out_error) ||
        !InitializeMetadataStream(out_error))
    {
        Cleanup();
        return false;
    }

    packet_ = av_packet_alloc();
    if (!packet_)
    {
        out_error = "Failed to allocate AVPacket.";
        Cleanup();
        return false;
    }

    if (!(format_ctx_->oformat->flags & AVFMT_NOFILE))
    {
        ret = avio_open(&format_ctx_->pb, config.output_path.c_str(), AVIO_FLAG_WRITE);
        if (ret < 0)
        {
            out_error = FormatAvError("Failed to open output file", ret);
            Cleanup();
            return false;
        }
    }

    ret = avformat_write_header(format_ctx_, nullptr);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to write Matroska header", ret);
        Cleanup();
        return false;
    }

    header_written_ = true;
    is_open_ = true;
    has_base_timestamp_ = false;
    base_timestamp_us_ = 0;
    last_pts_us_ = -1;
    frame_count_ = 0;
    return true;
}

bool RgbdVideoRecorder::InitializeRgbStream(const RgbdRecorderConfig& config, std::string& out_error)
{
    const AVCodec* rgb_codec = avcodec_find_encoder_by_name("libopenh264");
    if (!rgb_codec)
    {
        rgb_codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    }
    if (!rgb_codec)
    {
        out_error = "No H.264 encoder is available in FFmpeg.";
        return false;
    }

    rgb_stream_ = avformat_new_stream(format_ctx_, nullptr);
    if (!rgb_stream_)
    {
        out_error = "Failed to create RGB stream.";
        return false;
    }

    rgb_codec_ctx_ = avcodec_alloc_context3(rgb_codec);
    if (!rgb_codec_ctx_)
    {
        out_error = "Failed to allocate RGB codec context.";
        return false;
    }

    rgb_codec_ctx_->codec_id = rgb_codec->id;
    rgb_codec_ctx_->codec_type = AVMEDIA_TYPE_VIDEO;
    rgb_codec_ctx_->width = config.rgb_width;
    rgb_codec_ctx_->height = config.rgb_height;
    rgb_codec_ctx_->pix_fmt = AV_PIX_FMT_YUV420P;
    rgb_codec_ctx_->time_base = MICROSECOND_TIME_BASE;
    rgb_codec_ctx_->framerate = AVRational{ config.fps, 1 };
    rgb_codec_ctx_->gop_size = config.fps;
    rgb_codec_ctx_->max_b_frames = 0;
    rgb_codec_ctx_->bit_rate = ComputeRgbBitrate(config.rgb_width, config.rgb_height, config.fps);
    rgb_codec_ctx_->color_range = AVCOL_RANGE_MPEG;

    if (format_ctx_->oformat->flags & AVFMT_GLOBALHEADER)
    {
        rgb_codec_ctx_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    int ret = avcodec_open2(rgb_codec_ctx_, rgb_codec, nullptr);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to open H.264 encoder", ret);
        return false;
    }

    ret = avcodec_parameters_from_context(rgb_stream_->codecpar, rgb_codec_ctx_);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to copy RGB codec parameters", ret);
        return false;
    }

    rgb_stream_->time_base = MICROSECOND_TIME_BASE;
    rgb_stream_->avg_frame_rate = AVRational{ config.fps, 1 };
    av_dict_set(&rgb_stream_->metadata, "title", "RGB", 0);

    rgb_frame_ = av_frame_alloc();
    if (!rgb_frame_)
    {
        out_error = "Failed to allocate RGB AVFrame.";
        return false;
    }
    rgb_frame_->format = rgb_codec_ctx_->pix_fmt;
    rgb_frame_->width = config.rgb_width;
    rgb_frame_->height = config.rgb_height;
    ret = av_frame_get_buffer(rgb_frame_, 0);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to allocate RGB frame buffer", ret);
        return false;
    }

    sws_ctx_ = sws_getContext(
        config.rgb_width,
        config.rgb_height,
        AV_PIX_FMT_BGRA,
        config.rgb_width,
        config.rgb_height,
        AV_PIX_FMT_YUV420P,
        SWS_BILINEAR,
        nullptr,
        nullptr,
        nullptr);
    if (!sws_ctx_)
    {
        out_error = "Failed to create BGRA-to-YUV420P scaler context.";
        return false;
    }

    return true;
}

bool RgbdVideoRecorder::InitializeDepthStream(const RgbdRecorderConfig& config, std::string& out_error)
{
    const AVCodec* depth_codec = avcodec_find_encoder(AV_CODEC_ID_FFV1);
    if (!depth_codec)
    {
        out_error = "FFV1 encoder is not available in FFmpeg.";
        return false;
    }

    depth_stream_ = avformat_new_stream(format_ctx_, nullptr);
    if (!depth_stream_)
    {
        out_error = "Failed to create depth stream.";
        return false;
    }

    depth_codec_ctx_ = avcodec_alloc_context3(depth_codec);
    if (!depth_codec_ctx_)
    {
        out_error = "Failed to allocate depth codec context.";
        return false;
    }

    depth_codec_ctx_->codec_id = AV_CODEC_ID_FFV1;
    depth_codec_ctx_->codec_type = AVMEDIA_TYPE_VIDEO;
    depth_codec_ctx_->width = config.depth_width;
    depth_codec_ctx_->height = config.depth_height;
    depth_codec_ctx_->pix_fmt = AV_PIX_FMT_GRAY16LE;
    depth_codec_ctx_->time_base = MICROSECOND_TIME_BASE;
    depth_codec_ctx_->framerate = AVRational{ config.fps, 1 };
    depth_codec_ctx_->gop_size = 1;
    depth_codec_ctx_->level = 3;

    if (format_ctx_->oformat->flags & AVFMT_GLOBALHEADER)
    {
        depth_codec_ctx_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    AVDictionary* options = nullptr;
    av_dict_set(&options, "coder", "1", 0);
    av_dict_set(&options, "context", "1", 0);
    av_dict_set(&options, "slices", "4", 0);

    int ret = avcodec_open2(depth_codec_ctx_, depth_codec, &options);
    av_dict_free(&options);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to open FFV1 encoder", ret);
        return false;
    }

    ret = avcodec_parameters_from_context(depth_stream_->codecpar, depth_codec_ctx_);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to copy depth codec parameters", ret);
        return false;
    }

    depth_stream_->time_base = MICROSECOND_TIME_BASE;
    depth_stream_->avg_frame_rate = AVRational{ config.fps, 1 };
    av_dict_set(&depth_stream_->metadata, "title", "DEPTH", 0);

    depth_frame_ = av_frame_alloc();
    if (!depth_frame_)
    {
        out_error = "Failed to allocate depth AVFrame.";
        return false;
    }
    depth_frame_->format = AV_PIX_FMT_GRAY16LE;
    depth_frame_->width = config.depth_width;
    depth_frame_->height = config.depth_height;
    ret = av_frame_get_buffer(depth_frame_, 0);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to allocate depth frame buffer", ret);
        return false;
    }

    return true;
}

bool RgbdVideoRecorder::InitializeMetadataStream(std::string& out_error)
{
    metadata_stream_ = avformat_new_stream(format_ctx_, nullptr);
    if (!metadata_stream_)
    {
        out_error = "Failed to create camera intrinsics metadata stream.";
        return false;
    }

    metadata_stream_->codecpar->codec_type = AVMEDIA_TYPE_SUBTITLE;
    metadata_stream_->codecpar->codec_id = AV_CODEC_ID_SUBRIP;
    metadata_stream_->time_base = MICROSECOND_TIME_BASE;
    av_dict_set(&metadata_stream_->metadata, "title", "CAMERA_INTRINSICS", 0);
    return true;
}

bool RgbdVideoRecorder::WriteFrame(
    const uint8_t* bgra_data,
    int bgra_stride,
    const uint16_t* depth_data,
    int depth_stride_bytes,
    int64_t timestamp_us,
    const RgbdFrameMetadata& metadata,
    std::string& out_error)
{
    if (!is_open_)
    {
        out_error = "Recorder is not open.";
        return false;
    }

    if (!bgra_data || !depth_data)
    {
        out_error = "Input image buffer is null.";
        return false;
    }

    if (!has_base_timestamp_)
    {
        base_timestamp_us_ = timestamp_us;
        has_base_timestamp_ = true;
    }

    int64_t pts_us = timestamp_us - base_timestamp_us_;
    if (last_pts_us_ >= 0 && pts_us < last_pts_us_ + MIN_PTS_STEP_US)
    {
        pts_us = last_pts_us_ + MIN_PTS_STEP_US;
    }
    last_pts_us_ = pts_us;

    int ret = av_frame_make_writable(rgb_frame_);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to prepare RGB frame", ret);
        return false;
    }

    const uint8_t* src_slices[1] = { bgra_data };
    const int src_strides[1] = { bgra_stride };
    sws_scale(sws_ctx_, src_slices, src_strides, 0, rgb_height_, rgb_frame_->data, rgb_frame_->linesize);
    rgb_frame_->pts = pts_us;

    if (!EncodeAndWriteFrame(rgb_codec_ctx_, rgb_stream_, rgb_frame_, out_error))
    {
        return false;
    }

    ret = av_frame_make_writable(depth_frame_);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to prepare depth frame", ret);
        return false;
    }

    const size_t row_bytes = static_cast<size_t>(depth_width_) * sizeof(uint16_t);
    const auto* depth_bytes = reinterpret_cast<const uint8_t*>(depth_data);
    for (int y = 0; y < depth_height_; ++y)
    {
        std::memcpy(
            depth_frame_->data[0] + static_cast<size_t>(y) * depth_frame_->linesize[0],
            depth_bytes + static_cast<size_t>(y) * depth_stride_bytes,
            row_bytes);
    }
    depth_frame_->pts = pts_us;

    if (!EncodeAndWriteFrame(depth_codec_ctx_, depth_stream_, depth_frame_, out_error))
    {
        return false;
    }

    if (!WriteMetadataPacket(pts_us, timestamp_us, metadata, out_error))
    {
        return false;
    }

    ++frame_count_;
    return true;
}

bool RgbdVideoRecorder::EncodeAndWriteFrame(
    AVCodecContext* codec_ctx,
    AVStream* stream,
    AVFrame* frame,
    std::string& out_error)
{
    int ret = avcodec_send_frame(codec_ctx, frame);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to send frame to encoder", ret);
        return false;
    }

    while (true)
    {
        ret = avcodec_receive_packet(codec_ctx, packet_);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
        {
            return true;
        }
        if (ret < 0)
        {
            out_error = FormatAvError("Failed to receive encoded packet", ret);
            return false;
        }

        av_packet_rescale_ts(packet_, codec_ctx->time_base, stream->time_base);
        packet_->stream_index = stream->index;

        ret = av_interleaved_write_frame(format_ctx_, packet_);
        av_packet_unref(packet_);
        if (ret < 0)
        {
            out_error = FormatAvError("Failed to write packet to Matroska container", ret);
            return false;
        }
    }
}

bool RgbdVideoRecorder::WriteMetadataPacket(
    int64_t pts_us,
    int64_t device_timestamp_us,
    const RgbdFrameMetadata& metadata,
    std::string& out_error)
{
    const std::string payload = SerializeFrameMetadataJson(frame_count_, device_timestamp_us, metadata);

    AVPacket* meta_packet = av_packet_alloc();
    if (!meta_packet)
    {
        out_error = "Failed to allocate metadata packet.";
        return false;
    }

    int ret = av_new_packet(meta_packet, static_cast<int>(payload.size()));
    if (ret < 0)
    {
        av_packet_free(&meta_packet);
        out_error = FormatAvError("Failed to allocate metadata payload", ret);
        return false;
    }

    std::memcpy(meta_packet->data, payload.data(), payload.size());
    const int64_t duration_us = 1000000 / fps_;
    meta_packet->stream_index = metadata_stream_->index;
    meta_packet->pts = av_rescale_q(pts_us, MICROSECOND_TIME_BASE, metadata_stream_->time_base);
    meta_packet->dts = meta_packet->pts;
    meta_packet->duration = (std::max)(
        static_cast<int64_t>(1),
        av_rescale_q(duration_us, MICROSECOND_TIME_BASE, metadata_stream_->time_base));

    ret = av_interleaved_write_frame(format_ctx_, meta_packet);
    av_packet_free(&meta_packet);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to write camera intrinsics packet", ret);
        return false;
    }
    return true;
}

bool RgbdVideoRecorder::Close(std::string& out_error)
{
    if (!is_open_)
    {
        return true;
    }

    bool ok = true;
    std::string flush_error;

    if (rgb_codec_ctx_ && !EncodeAndWriteFrame(rgb_codec_ctx_, rgb_stream_, nullptr, flush_error))
    {
        ok = false;
        out_error = flush_error;
    }

    if (depth_codec_ctx_ && !EncodeAndWriteFrame(depth_codec_ctx_, depth_stream_, nullptr, flush_error))
    {
        if (ok)
        {
            out_error = flush_error;
        }
        ok = false;
    }

    if (header_written_ && format_ctx_)
    {
        int ret = av_write_trailer(format_ctx_);
        if (ret < 0)
        {
            if (ok)
            {
                out_error = FormatAvError("Failed to write Matroska trailer", ret);
            }
            ok = false;
        }
    }

    Cleanup();
    return ok;
}

void RgbdVideoRecorder::Cleanup()
{
    is_open_ = false;
    header_written_ = false;
    has_base_timestamp_ = false;
    base_timestamp_us_ = 0;
    last_pts_us_ = -1;

    if (sws_ctx_)
    {
        sws_freeContext(sws_ctx_);
        sws_ctx_ = nullptr;
    }
    if (rgb_frame_)
    {
        av_frame_free(&rgb_frame_);
    }
    if (depth_frame_)
    {
        av_frame_free(&depth_frame_);
    }
    if (packet_)
    {
        av_packet_free(&packet_);
    }
    if (rgb_codec_ctx_)
    {
        avcodec_free_context(&rgb_codec_ctx_);
    }
    if (depth_codec_ctx_)
    {
        avcodec_free_context(&depth_codec_ctx_);
    }
    if (format_ctx_)
    {
        if (format_ctx_->pb && !(format_ctx_->oformat->flags & AVFMT_NOFILE))
        {
            avio_closep(&format_ctx_->pb);
        }
        avformat_free_context(format_ctx_);
        format_ctx_ = nullptr;
    }

    rgb_stream_ = nullptr;
    depth_stream_ = nullptr;
    metadata_stream_ = nullptr;
}
