#include "scene/io/rgbd_video_player.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <nlohmann/json.hpp>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

using namespace tri;

namespace
{
    constexpr double DEFAULT_DEPTH_UNIT_METERS = 0.001;
    constexpr double MAX_UPDATE_DELTA_SEC = 0.1;
    constexpr double SYNC_TOLERANCE_SEC = 0.005;
    constexpr int MAX_CATCHUP_FRAMES = 4;
    constexpr int UNPROJECT_MAX_ITERATIONS = 20;
    constexpr double UNPROJECT_TOLERANCE_SQ = 1e-16;
    constexpr double MIN_JACOBIAN_DET = 1e-12;

    std::string FormatAvError(const std::string& context, int errnum)
    {
        char err_buf[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(errnum, err_buf, sizeof(err_buf));
        return context + ": " + err_buf;
    }

    std::string GetStreamTitle(const AVStream* stream)
    {
        if (!stream || !stream->metadata)
        {
            return {};
        }
        const AVDictionaryEntry* entry = av_dict_get(stream->metadata, "title", nullptr, 0);
        return entry && entry->value ? std::string(entry->value) : std::string{};
    }

    bool IntrinsicsEqual(const CameraIntrinsics& a, const CameraIntrinsics& b)
    {
        return a.width == b.width &&
            a.height == b.height &&
            a.model == b.model &&
            a.cx == b.cx &&
            a.cy == b.cy &&
            a.fx == b.fx &&
            a.fy == b.fy &&
            a.k1 == b.k1 &&
            a.k2 == b.k2 &&
            a.k3 == b.k3 &&
            a.k4 == b.k4 &&
            a.k5 == b.k5 &&
            a.k6 == b.k6 &&
            a.codx == b.codx &&
            a.cody == b.cody &&
            a.p1 == b.p1 &&
            a.p2 == b.p2 &&
            a.metric_radius == b.metric_radius;
    }

    // Inverts Azure Kinect Brown-Conrady / Rational 6KT lens distortion via 2D Newton-Raphson.
    glm::vec2 UnprojectPixel(double u, double v, const CameraIntrinsics& intr)
    {
        const float nan_val = std::numeric_limits<float>::quiet_NaN();
        if (intr.fx <= 0.0f || intr.fy <= 0.0f)
        {
            return glm::vec2(nan_val, nan_val);
        }

        const double xd_target = (u - static_cast<double>(intr.cx)) / static_cast<double>(intr.fx) - static_cast<double>(intr.codx);
        const double yd_target = (v - static_cast<double>(intr.cy)) / static_cast<double>(intr.fy) - static_cast<double>(intr.cody);
        const double t = (intr.model == CameraDistortionModel::Rational6kt) ? 1.0 : 2.0;

        double xp = xd_target;
        double yp = yd_target;
        const double max_r2 = (intr.metric_radius > 0.0f)
            ? static_cast<double>(intr.metric_radius) * static_cast<double>(intr.metric_radius)
            : std::numeric_limits<double>::infinity();

        for (int iter = 0; iter < UNPROJECT_MAX_ITERATIONS; ++iter)
        {
            const double xp2 = xp * xp;
            const double yp2 = yp * yp;
            const double xyp = xp * yp;
            const double rs = xp2 + yp2;
            const double rs2 = rs * rs;
            const double rs3 = rs2 * rs;

            const double num = 1.0 + intr.k1 * rs + intr.k2 * rs2 + intr.k3 * rs3;
            const double den = 1.0 + intr.k4 * rs + intr.k5 * rs2 + intr.k6 * rs3;
            if (std::abs(den) < MIN_JACOBIAN_DET)
            {
                return glm::vec2(nan_val, nan_val);
            }

            const double d = num / den;
            const double xp_d = xp * d + (rs + 2.0 * xp2) * intr.p2 + t * xyp * intr.p1;
            const double yp_d = yp * d + (rs + 2.0 * yp2) * intr.p1 + t * xyp * intr.p2;

            const double ex = xp_d - xd_target;
            const double ey = yp_d - yd_target;
            if (ex * ex + ey * ey < UNPROJECT_TOLERANCE_SQ)
            {
                break;
            }

            const double dnum_drs = intr.k1 + 2.0 * intr.k2 * rs + 3.0 * intr.k3 * rs2;
            const double dden_drs = intr.k4 + 2.0 * intr.k5 * rs + 3.0 * intr.k6 * rs2;
            const double dd_drs = (dnum_drs * den - num * dden_drs) / (den * den);

            const double j00 = d + 2.0 * xp2 * dd_drs + 6.0 * xp * intr.p2 + t * yp * intr.p1;
            const double j01 = 2.0 * xyp * dd_drs + 2.0 * yp * intr.p2 + t * xp * intr.p1;
            const double j10 = 2.0 * xyp * dd_drs + 2.0 * xp * intr.p1 + t * yp * intr.p2;
            const double j11 = d + 2.0 * yp2 * dd_drs + 6.0 * yp * intr.p1 + t * xp * intr.p2;

            const double det = j00 * j11 - j01 * j10;
            if (std::abs(det) < MIN_JACOBIAN_DET)
            {
                return glm::vec2(nan_val, nan_val);
            }

            const double step_x = (j11 * ex - j01 * ey) / det;
            const double step_y = (-j10 * ex + j00 * ey) / det;
            xp -= step_x;
            yp -= step_y;

            if (!std::isfinite(xp) || !std::isfinite(yp))
            {
                return glm::vec2(nan_val, nan_val);
            }
        }

        const double final_r2 = xp * xp + yp * yp;
        if (final_r2 > max_r2)
        {
            return glm::vec2(nan_val, nan_val);
        }

        return glm::vec2(
            static_cast<float>(xp + static_cast<double>(intr.codx)),
            static_cast<float>(yp + static_cast<double>(intr.cody)));
    }
} // namespace

RgbdVideoPlayer::~RgbdVideoPlayer()
{
    Close();
}

void RgbdVideoPlayer::SetPlaybackSpeed(float speed)
{
    playback_speed_ = std::clamp(speed, 0.1f, 4.0f);
}

bool RgbdVideoPlayer::Open(
    const std::string& path,
    std::vector<PointCloudVertex>& out_first_frame,
    std::string& out_error)
{
    Close();

    if (path.empty())
    {
        out_error = "Video file path is empty.";
        return false;
    }

    int ret = avformat_open_input(&format_ctx_, path.c_str(), nullptr, nullptr);
    if (ret < 0 || !format_ctx_)
    {
        out_error = FormatAvError("Failed to open MKV file", ret);
        Cleanup();
        return false;
    }

    ret = avformat_find_stream_info(format_ctx_, nullptr);
    if (ret < 0)
    {
        out_error = FormatAvError("Failed to read stream information", ret);
        Cleanup();
        return false;
    }

    if (!FindStreams(out_error))
    {
        Cleanup();
        return false;
    }

    if (!OpenDecoder(rgb_stream_index_, &rgb_codec_ctx_, out_error) ||
        !OpenDecoder(depth_stream_index_, &depth_codec_ctx_, out_error))
    {
        Cleanup();
        return false;
    }

    if (rgb_codec_ctx_->width <= 0 || rgb_codec_ctx_->height <= 0 ||
        rgb_codec_ctx_->width != depth_codec_ctx_->width ||
        rgb_codec_ctx_->height != depth_codec_ctx_->height)
    {
        out_error = "RGB and Depth streams must have matching positive dimensions.";
        Cleanup();
        return false;
    }

    width_ = depth_codec_ctx_->width;
    height_ = depth_codec_ctx_->height;

    const AVStream* depth_stream = format_ctx_->streams[depth_stream_index_];
    if (depth_stream->avg_frame_rate.num > 0 && depth_stream->avg_frame_rate.den > 0)
    {
        fps_ = static_cast<float>(av_q2d(depth_stream->avg_frame_rate));
    }
    else
    {
        fps_ = 30.0f;
    }

    if (format_ctx_->duration != AV_NOPTS_VALUE && format_ctx_->duration > 0)
    {
        duration_sec_ = static_cast<double>(format_ctx_->duration) / static_cast<double>(AV_TIME_BASE);
    }
    else if (depth_stream->duration != AV_NOPTS_VALUE && depth_stream->duration > 0)
    {
        duration_sec_ = static_cast<double>(depth_stream->duration) * av_q2d(depth_stream->time_base);
    }
    else
    {
        duration_sec_ = 0.0;
    }

    decode_frame_ = av_frame_alloc();
    packet_ = av_packet_alloc();
    if (!decode_frame_ || !packet_)
    {
        out_error = "Failed to allocate FFmpeg decode frame or packet.";
        Cleanup();
        return false;
    }

    file_path_ = path;
    is_open_ = true;
    is_playing_ = false;
    eof_reached_ = false;
    decoders_flushed_ = false;
    next_decoded_index_ = 0;

    SyncedRgbdFrame first_frame{};
    if (!ReadNextSyncedFrame(first_frame))
    {
        out_error = "No synchronized RGB-D frames could be decoded from the file.";
        Cleanup();
        return false;
    }

    ApplyFrame(first_frame, out_first_frame);
    playback_time_sec_ = current_time_sec_;
    has_next_frame_ = ReadNextSyncedFrame(next_frame_);
    return true;
}

void RgbdVideoPlayer::Close()
{
    Cleanup();
}

bool RgbdVideoPlayer::FindStreams(std::string& out_error)
{
    rgb_stream_index_ = -1;
    depth_stream_index_ = -1;
    metadata_stream_index_ = -1;

    for (unsigned int i = 0; i < format_ctx_->nb_streams; ++i)
    {
        const AVStream* stream = format_ctx_->streams[i];
        const AVCodecParameters* par = stream->codecpar;
        const std::string title = GetStreamTitle(stream);

        if (par->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            if (title == "RGB")
            {
                rgb_stream_index_ = static_cast<int>(i);
            }
            else if (title == "DEPTH")
            {
                depth_stream_index_ = static_cast<int>(i);
            }
        }
        else if (par->codec_type == AVMEDIA_TYPE_SUBTITLE)
        {
            if (title == "CAMERA_INTRINSICS" || metadata_stream_index_ < 0)
            {
                metadata_stream_index_ = static_cast<int>(i);
            }
        }
    }

    // Fall back to codec-based detection when track titles are absent
    for (unsigned int i = 0; i < format_ctx_->nb_streams; ++i)
    {
        const AVStream* stream = format_ctx_->streams[i];
        const AVCodecParameters* par = stream->codecpar;
        if (par->codec_type != AVMEDIA_TYPE_VIDEO)
        {
            continue;
        }
        const int idx = static_cast<int>(i);
        if (idx == rgb_stream_index_ || idx == depth_stream_index_)
        {
            continue;
        }
        if (depth_stream_index_ < 0 && (par->codec_id == AV_CODEC_ID_FFV1 || par->format == AV_PIX_FMT_GRAY16LE))
        {
            depth_stream_index_ = idx;
        }
        else if (rgb_stream_index_ < 0)
        {
            rgb_stream_index_ = idx;
        }
    }

    if (rgb_stream_index_ < 0 || depth_stream_index_ < 0)
    {
        out_error = "MKV file does not contain both RGB and Depth video tracks.";
        return false;
    }

    if (metadata_stream_index_ < 0)
    {
        out_error = "MKV file does not contain a camera intrinsics metadata track.";
        return false;
    }

    return true;
}

bool RgbdVideoPlayer::OpenDecoder(int stream_index, AVCodecContext** out_ctx, std::string& out_error)
{
    const AVStream* stream = format_ctx_->streams[stream_index];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!decoder)
    {
        out_error = std::string("Decoder not found for codec: ") + avcodec_get_name(stream->codecpar->codec_id);
        return false;
    }

    AVCodecContext* ctx = avcodec_alloc_context3(decoder);
    if (!ctx)
    {
        out_error = "Failed to allocate decoder context.";
        return false;
    }

    int ret = avcodec_parameters_to_context(ctx, stream->codecpar);
    if (ret < 0)
    {
        avcodec_free_context(&ctx);
        out_error = FormatAvError("Failed to copy codec parameters to decoder", ret);
        return false;
    }

    ret = avcodec_open2(ctx, decoder, nullptr);
    if (ret < 0)
    {
        avcodec_free_context(&ctx);
        out_error = FormatAvError("Failed to open decoder", ret);
        return false;
    }

    *out_ctx = ctx;
    return true;
}

void RgbdVideoPlayer::ClearDecodeQueues()
{
    rgb_queue_.clear();
    depth_queue_.clear();
    metadata_queue_.clear();
    has_next_frame_ = false;
    next_frame_ = {};
}

bool RgbdVideoPlayer::PumpOnePacket()
{
    if (eof_reached_)
    {
        if (!decoders_flushed_)
        {
            avcodec_send_packet(rgb_codec_ctx_, nullptr);
            DrainRgbDecoder();
            avcodec_send_packet(depth_codec_ctx_, nullptr);
            DrainDepthDecoder();
            decoders_flushed_ = true;
            return true;
        }
        return false;
    }

    int ret = av_read_frame(format_ctx_, packet_);
    if (ret < 0)
    {
        eof_reached_ = true;
        avcodec_send_packet(rgb_codec_ctx_, nullptr);
        DrainRgbDecoder();
        avcodec_send_packet(depth_codec_ctx_, nullptr);
        DrainDepthDecoder();
        decoders_flushed_ = true;
        return true;
    }

    if (packet_->stream_index == rgb_stream_index_)
    {
        if (avcodec_send_packet(rgb_codec_ctx_, packet_) >= 0)
        {
            DrainRgbDecoder();
        }
    }
    else if (packet_->stream_index == depth_stream_index_)
    {
        if (avcodec_send_packet(depth_codec_ctx_, packet_) >= 0)
        {
            DrainDepthDecoder();
        }
    }
    else if (packet_->stream_index == metadata_stream_index_)
    {
        ParseMetadataPacket(packet_);
    }

    av_packet_unref(packet_);
    return true;
}

void RgbdVideoPlayer::DrainRgbDecoder()
{
    const AVStream* stream = format_ctx_->streams[rgb_stream_index_];
    while (avcodec_receive_frame(rgb_codec_ctx_, decode_frame_) == 0)
    {
        if (!sws_ctx_ ||
            sws_src_format_ != decode_frame_->format ||
            sws_src_width_ != decode_frame_->width ||
            sws_src_height_ != decode_frame_->height)
        {
            if (sws_ctx_)
            {
                sws_freeContext(sws_ctx_);
            }
            sws_ctx_ = sws_getContext(
                decode_frame_->width,
                decode_frame_->height,
                static_cast<AVPixelFormat>(decode_frame_->format),
                width_,
                height_,
                AV_PIX_FMT_RGB24,
                SWS_BILINEAR,
                nullptr,
                nullptr,
                nullptr);
            sws_src_format_ = decode_frame_->format;
            sws_src_width_ = decode_frame_->width;
            sws_src_height_ = decode_frame_->height;
        }

        if (!sws_ctx_)
        {
            continue;
        }

        DecodedRgbFrame rgb{};
        const int64_t ts = (decode_frame_->best_effort_timestamp != AV_NOPTS_VALUE)
            ? decode_frame_->best_effort_timestamp
            : decode_frame_->pts;
        rgb.pts_sec = (ts != AV_NOPTS_VALUE) ? static_cast<double>(ts) * av_q2d(stream->time_base) : 0.0;
        rgb.rgb24.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 3);

        uint8_t* dst_slices[1] = { rgb.rgb24.data() };
        int dst_strides[1] = { width_ * 3 };
        sws_scale(
            sws_ctx_,
            decode_frame_->data,
            decode_frame_->linesize,
            0,
            decode_frame_->height,
            dst_slices,
            dst_strides);

        rgb_queue_.push_back(std::move(rgb));
    }
}

void RgbdVideoPlayer::DrainDepthDecoder()
{
    const AVStream* stream = format_ctx_->streams[depth_stream_index_];
    while (avcodec_receive_frame(depth_codec_ctx_, decode_frame_) == 0)
    {
        if (decode_frame_->format != AV_PIX_FMT_GRAY16LE ||
            decode_frame_->width != width_ ||
            decode_frame_->height != height_)
        {
            continue;
        }

        DecodedDepthFrame depth{};
        const int64_t ts = (decode_frame_->best_effort_timestamp != AV_NOPTS_VALUE)
            ? decode_frame_->best_effort_timestamp
            : decode_frame_->pts;
        depth.pts_sec = (ts != AV_NOPTS_VALUE) ? static_cast<double>(ts) * av_q2d(stream->time_base) : 0.0;
        depth.depth16.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_));

        const size_t row_bytes = static_cast<size_t>(width_) * sizeof(uint16_t);
        auto* dst_bytes = reinterpret_cast<uint8_t*>(depth.depth16.data());
        for (int y = 0; y < height_; ++y)
        {
            std::memcpy(
                dst_bytes + static_cast<size_t>(y) * row_bytes,
                decode_frame_->data[0] + static_cast<size_t>(y) * decode_frame_->linesize[0],
                row_bytes);
        }

        depth_queue_.push_back(std::move(depth));
    }
}

void RgbdVideoPlayer::ParseMetadataPacket(const AVPacket* pkt)
{
    if (!pkt || !pkt->data || pkt->size <= 0)
    {
        return;
    }

    try
    {
        const std::string payload(reinterpret_cast<const char*>(pkt->data), static_cast<size_t>(pkt->size));
        const nlohmann::json j = nlohmann::json::parse(payload);

        DecodedIntrinsicsFrame meta{};
        const AVStream* stream = format_ctx_->streams[metadata_stream_index_];
        meta.pts_sec = (pkt->pts != AV_NOPTS_VALUE) ? static_cast<double>(pkt->pts) * av_q2d(stream->time_base) : 0.0;
        meta.timestamp_us = j.value("timestamp_us", static_cast<int64_t>(0));
        meta.has_frame_index = j.contains("frame_index");
        meta.frame_index = j.value("frame_index", static_cast<size_t>(0));
        meta.depth_unit_meters = j.value("depth_unit_meters", DEFAULT_DEPTH_UNIT_METERS);

        CameraIntrinsics& intr = meta.intrinsics;
        intr.width = j.value("width", width_);
        intr.height = j.value("height", height_);
        const std::string model_str = j.value("model", std::string("brown_conrady"));
        intr.model = (model_str == "rational_6kt")
            ? CameraDistortionModel::Rational6kt
            : CameraDistortionModel::BrownConrady;
        intr.fx = j.value("fx", 0.0f);
        intr.fy = j.value("fy", 0.0f);
        intr.cx = j.value("cx", 0.0f);
        intr.cy = j.value("cy", 0.0f);

        if (j.contains("distortion") && j["distortion"].is_object())
        {
            const auto& dist = j["distortion"];
            intr.k1 = dist.value("k1", 0.0f);
            intr.k2 = dist.value("k2", 0.0f);
            intr.k3 = dist.value("k3", 0.0f);
            intr.k4 = dist.value("k4", 0.0f);
            intr.k5 = dist.value("k5", 0.0f);
            intr.k6 = dist.value("k6", 0.0f);
            intr.p1 = dist.value("p1", 0.0f);
            intr.p2 = dist.value("p2", 0.0f);
            intr.codx = dist.value("codx", 0.0f);
            intr.cody = dist.value("cody", 0.0f);
            intr.metric_radius = dist.value("metric_radius", 0.0f);
        }

        last_metadata_ = meta;
        has_last_metadata_ = true;
        metadata_queue_.push_back(meta);
    }
    catch (const std::exception&)
    {
        // Ignore malformed subtitle packets and fall back to last valid intrinsics if available.
    }
}

bool RgbdVideoPlayer::ReadNextSyncedFrame(SyncedRgbdFrame& out_frame)
{
    while (true)
    {
        while (rgb_queue_.empty() || depth_queue_.empty() || (metadata_queue_.empty() && !eof_reached_))
        {
            if (!PumpOnePacket())
            {
                break;
            }
        }

        if (rgb_queue_.empty() || depth_queue_.empty())
        {
            return false;
        }

        // Drop stale frames from whichever video stream is lagging behind after a seek
        const double pts_diff = rgb_queue_.front().pts_sec - depth_queue_.front().pts_sec;
        if (pts_diff < -SYNC_TOLERANCE_SEC)
        {
            rgb_queue_.pop_front();
            continue;
        }
        if (pts_diff > SYNC_TOLERANCE_SEC)
        {
            depth_queue_.pop_front();
            continue;
        }
        break;
    }

    DecodedRgbFrame rgb = std::move(rgb_queue_.front());
    rgb_queue_.pop_front();

    DecodedDepthFrame depth = std::move(depth_queue_.front());
    depth_queue_.pop_front();

    while (!metadata_queue_.empty() && metadata_queue_.front().pts_sec < depth.pts_sec - SYNC_TOLERANCE_SEC)
    {
        last_metadata_ = metadata_queue_.front();
        has_last_metadata_ = true;
        metadata_queue_.pop_front();
    }

    DecodedIntrinsicsFrame meta{};
    if (!metadata_queue_.empty() && metadata_queue_.front().pts_sec <= depth.pts_sec + SYNC_TOLERANCE_SEC)
    {
        meta = metadata_queue_.front();
        metadata_queue_.pop_front();
    }
    else if (has_last_metadata_)
    {
        meta = last_metadata_;
    }
    else if (!metadata_queue_.empty())
    {
        meta = metadata_queue_.front();
        metadata_queue_.pop_front();
    }
    else
    {
        return false;
    }

    out_frame.pts_sec = depth.pts_sec;
    out_frame.depth_unit_meters = meta.depth_unit_meters;
    out_frame.frame_index = meta.has_frame_index ? meta.frame_index : next_decoded_index_;
    ++next_decoded_index_;
    out_frame.intrinsics = meta.intrinsics;
    out_frame.rgb24 = std::move(rgb.rgb24);
    out_frame.depth16 = std::move(depth.depth16);

    if (out_frame.pts_sec > duration_sec_)
    {
        duration_sec_ = out_frame.pts_sec;
    }
    return true;
}

void RgbdVideoPlayer::EnsureUnprojectionLut(const CameraIntrinsics& intrinsics)
{
    if (has_lut_ && IntrinsicsEqual(lut_intrinsics_, intrinsics))
    {
        return;
    }

    unproject_lut_.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_));
    for (int y = 0; y < height_; ++y)
    {
        const size_t row_offset = static_cast<size_t>(y) * static_cast<size_t>(width_);
        for (int x = 0; x < width_; ++x)
        {
            unproject_lut_[row_offset + static_cast<size_t>(x)] =
                UnprojectPixel(static_cast<double>(x), static_cast<double>(y), intrinsics);
        }
    }

    lut_intrinsics_ = intrinsics;
    has_lut_ = true;
}

void RgbdVideoPlayer::ApplyFrame(const SyncedRgbdFrame& frame, std::vector<PointCloudVertex>& out_points)
{
    EnsureUnprojectionLut(frame.intrinsics);

    const size_t pixel_count = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    const float depth_scale = static_cast<float>(frame.depth_unit_meters);
    const uint16_t* depth_ptr = frame.depth16.data();
    const uint8_t* rgb_ptr = frame.rgb24.data();

    out_points.clear();
    out_points.reserve(pixel_count);
    for (size_t i = 0; i < pixel_count; ++i, rgb_ptr += 3)
    {
        const uint16_t raw_depth = depth_ptr[i];
        if (raw_depth == 0)
        {
            continue;
        }

        const glm::vec2 ray = unproject_lut_[i];
        if (!std::isfinite(ray.x) || !std::isfinite(ray.y))
        {
            continue;
        }

        // Camera coordinates (+X right, +Y down, +Z forward) to engine coordinates (+X right, +Y forward, +Z up).
        const float z_cam = static_cast<float>(raw_depth) * depth_scale;
        const float x_cam = ray.x * z_cam;
        const float y_cam = ray.y * z_cam;

        PointCloudVertex point;
        point.position = glm::vec3(x_cam, z_cam, -y_cam);
        point.color = glm::vec3(rgb_ptr[0], rgb_ptr[1], rgb_ptr[2]) / 255.0f;
        out_points.push_back(point);
    }

    current_time_sec_ = frame.pts_sec;
    current_frame_index_ = frame.frame_index;
    point_count_ = out_points.size();
}

bool RgbdVideoPlayer::Update(double delta_time_sec, std::vector<PointCloudVertex>& out_points)
{
    if (!is_open_ || !is_playing_)
    {
        return false;
    }

    const double clamped_dt = std::clamp(delta_time_sec, 0.0, MAX_UPDATE_DELTA_SEC);
    playback_time_sec_ += clamped_dt * static_cast<double>(playback_speed_);

    if (!has_next_frame_)
    {
        const double frame_interval = (fps_ > 0.0f) ? (1.0 / static_cast<double>(fps_)) : (1.0 / 30.0);
        if (playback_time_sec_ >= current_time_sec_ + frame_interval)
        {
            if (is_looping_)
            {
                return SeekToTime(0.0, out_points);
            }
            is_playing_ = false;
        }
        return false;
    }

    if (playback_time_sec_ < next_frame_.pts_sec)
    {
        return false;
    }

    SyncedRgbdFrame frame_to_show{};
    bool has_frame = false;
    for (int step = 0; step < MAX_CATCHUP_FRAMES && has_next_frame_; ++step)
    {
        if (playback_time_sec_ < next_frame_.pts_sec && has_frame)
        {
            break;
        }
        frame_to_show = std::move(next_frame_);
        has_frame = true;
        has_next_frame_ = ReadNextSyncedFrame(next_frame_);
    }

    if (!has_frame)
    {
        return false;
    }

    ApplyFrame(frame_to_show, out_points);
    if (playback_time_sec_ > current_time_sec_ + MAX_UPDATE_DELTA_SEC)
    {
        playback_time_sec_ = current_time_sec_;
    }
    return true;
}

bool RgbdVideoPlayer::StepForward(std::vector<PointCloudVertex>& out_points)
{
    if (!is_open_)
    {
        return false;
    }

    is_playing_ = false;
    if (!has_next_frame_)
    {
        if (is_looping_)
        {
            return SeekToTime(0.0, out_points);
        }
        return false;
    }

    SyncedRgbdFrame frame = std::move(next_frame_);
    has_next_frame_ = ReadNextSyncedFrame(next_frame_);
    ApplyFrame(frame, out_points);
    playback_time_sec_ = current_time_sec_;
    return true;
}

bool RgbdVideoPlayer::SeekToTime(double target_time_sec, std::vector<PointCloudVertex>& out_points)
{
    if (!is_open_)
    {
        return false;
    }

    const double clamped_target = std::clamp(target_time_sec, 0.0, std::max(0.0, duration_sec_));
    const int64_t seek_ts = static_cast<int64_t>(clamped_target * static_cast<double>(AV_TIME_BASE));
    if (av_seek_frame(format_ctx_, -1, seek_ts, AVSEEK_FLAG_BACKWARD) < 0)
    {
        return false;
    }

    avcodec_flush_buffers(rgb_codec_ctx_);
    avcodec_flush_buffers(depth_codec_ctx_);
    ClearDecodeQueues();
    eof_reached_ = false;
    decoders_flushed_ = false;
    next_decoded_index_ = 0;

    SyncedRgbdFrame candidate{};
    bool has_candidate = false;
    SyncedRgbdFrame decoded{};
    while (ReadNextSyncedFrame(decoded))
    {
        candidate = std::move(decoded);
        has_candidate = true;
        if (candidate.pts_sec >= clamped_target - 0.001)
        {
            break;
        }
    }

    if (!has_candidate)
    {
        return false;
    }

    ApplyFrame(candidate, out_points);
    playback_time_sec_ = current_time_sec_;
    has_next_frame_ = ReadNextSyncedFrame(next_frame_);
    return true;
}

void RgbdVideoPlayer::Cleanup()
{
    is_open_ = false;
    is_playing_ = false;
    eof_reached_ = false;
    decoders_flushed_ = false;
    ClearDecodeQueues();

    has_last_metadata_ = false;
    last_metadata_ = {};
    has_lut_ = false;
    lut_intrinsics_ = {};
    unproject_lut_.clear();

    if (sws_ctx_)
    {
        sws_freeContext(sws_ctx_);
        sws_ctx_ = nullptr;
    }
    sws_src_format_ = -1;
    sws_src_width_ = 0;
    sws_src_height_ = 0;

    if (decode_frame_)
    {
        av_frame_free(&decode_frame_);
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
        avformat_close_input(&format_ctx_);
    }

    rgb_stream_index_ = -1;
    depth_stream_index_ = -1;
    metadata_stream_index_ = -1;
    file_path_.clear();
    width_ = 0;
    height_ = 0;
    fps_ = 30.0f;
    duration_sec_ = 0.0;
    current_time_sec_ = 0.0;
    playback_time_sec_ = 0.0;
    current_frame_index_ = 0;
    next_decoded_index_ = 0;
    point_count_ = 0;
}
