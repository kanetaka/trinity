#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct AVStream;
struct SwsContext;

namespace tri
{
    // Brown-Conrady camera intrinsics matching Azure Kinect calibration parameters.
    struct CameraIntrinsics
    {
        int width;
        int height;
        float cx;
        float cy;
        float fx;
        float fy;
        float k1;
        float k2;
        float k3;
        float k4;
        float k5;
        float k6;
        float codx;
        float cody;
        float p2;
        float p1;
        float metric_radius;
    };

    struct RgbdRecorderConfig
    {
        std::string output_path;
        int width;
        int height;
        int fps;
    };

    // Writes aligned RGB (8-bit 3-channel H.264), Depth (16-bit 1-channel lossless FFV1),
    // and per-frame camera intrinsics (JSON subtitle track) into a Matroska (.mkv) container.
    class RgbdVideoRecorder
    {
    public:
        RgbdVideoRecorder() = default;
        ~RgbdVideoRecorder();

        RgbdVideoRecorder(const RgbdVideoRecorder&) = delete;
        RgbdVideoRecorder& operator=(const RgbdVideoRecorder&) = delete;

        bool Open(const RgbdRecorderConfig& config, std::string& out_error);
        bool WriteFrame(
            const uint8_t* bgra_data,
            int bgra_stride,
            const uint16_t* depth_data,
            int depth_stride_bytes,
            int64_t timestamp_us,
            const CameraIntrinsics& intrinsics,
            std::string& out_error);
        bool Close(std::string& out_error);

        bool IsOpen() const { return is_open_; }
        size_t GetRecordedFrameCount() const { return frame_count_; }

    private:
        bool InitializeRgbStream(const RgbdRecorderConfig& config, std::string& out_error);
        bool InitializeDepthStream(const RgbdRecorderConfig& config, std::string& out_error);
        bool InitializeMetadataStream(std::string& out_error);
        bool EncodeAndWriteFrame(
            AVCodecContext* codec_ctx,
            AVStream* stream,
            AVFrame* frame,
            std::string& out_error);
        bool WriteMetadataPacket(
            int64_t pts_us,
            int64_t device_timestamp_us,
            const CameraIntrinsics& intrinsics,
            std::string& out_error);
        void Cleanup();

        AVFormatContext* format_ctx_{ nullptr };
        AVCodecContext* rgb_codec_ctx_{ nullptr };
        AVCodecContext* depth_codec_ctx_{ nullptr };
        AVStream* rgb_stream_{ nullptr };
        AVStream* depth_stream_{ nullptr };
        AVStream* metadata_stream_{ nullptr };
        SwsContext* sws_ctx_{ nullptr };
        AVFrame* rgb_frame_{ nullptr };
        AVFrame* depth_frame_{ nullptr };
        AVPacket* packet_{ nullptr };

        int width_{ 0 };
        int height_{ 0 };
        int fps_{ 30 };
        bool is_open_{ false };
        bool header_written_{ false };
        bool has_base_timestamp_{ false };
        int64_t base_timestamp_us_{ 0 };
        int64_t last_pts_us_{ -1 };
        size_t frame_count_{ 0 };
    };
} // namespace tri
