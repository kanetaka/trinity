#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "scene/io/point_cloud_types.h"
#include "scene/io/rgbd_video_types.h"

struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;

namespace tri
{
    struct DecodedRgbFrame
    {
        double pts_sec;
        std::vector<uint8_t> rgb24;
    };

    struct DecodedDepthFrame
    {
        double pts_sec;
        std::vector<uint16_t> depth16;
    };

    struct DecodedMetadataFrame
    {
        double pts_sec;
        int64_t timestamp_us;
        size_t frame_index;
        bool has_frame_index;
        double depth_unit_meters;
        RgbdFrameMetadata metadata;
    };

    struct SyncedRgbdFrame
    {
        double pts_sec;
        double depth_unit_meters;
        size_t frame_index;
        RgbdFrameMetadata metadata;
        std::vector<uint8_t> rgb24;
        std::vector<uint16_t> depth16;
    };

    // Plays back Matroska (.mkv) RGB-D videos written by RgbdVideoRecorder and
    // unprojects each frame into colored 3D points in the engine coordinate system.
    // Supports aligned/unaligned and distorted/undistorted depth frames automatically.
    class RgbdVideoPlayer
    {
    public:
        RgbdVideoPlayer() = default;
        ~RgbdVideoPlayer();

        RgbdVideoPlayer(const RgbdVideoPlayer&) = delete;
        RgbdVideoPlayer& operator=(const RgbdVideoPlayer&) = delete;

        bool Open(const std::string& path, std::vector<PointCloudVertex>& out_first_frame, std::string& out_error);
        void Close();

        // Advances playback by delta_time_sec. Returns true if out_points was updated with a new frame.
        bool Update(double delta_time_sec, std::vector<PointCloudVertex>& out_points);
        bool StepForward(std::vector<PointCloudVertex>& out_points);
        bool SeekToTime(double target_time_sec, std::vector<PointCloudVertex>& out_points);

        bool IsOpen() const { return is_open_; }
        bool IsPlaying() const { return is_playing_; }
        void SetPlaying(bool playing) { is_playing_ = playing; }
        bool IsLooping() const { return is_looping_; }
        void SetLooping(bool looping) { is_looping_ = looping; }
        float GetPlaybackSpeed() const { return playback_speed_; }
        void SetPlaybackSpeed(float speed);

        double GetCurrentTimeSec() const { return current_time_sec_; }
        double GetDurationSec() const { return duration_sec_; }
        size_t GetCurrentFrameIndex() const { return current_frame_index_; }
        size_t GetPointCount() const { return point_count_; }
        int GetRgbWidth() const { return rgb_width_; }
        int GetRgbHeight() const { return rgb_height_; }
        int GetDepthWidth() const { return depth_width_; }
        int GetDepthHeight() const { return depth_height_; }
        bool IsAligned() const { return current_aligned_; }
        bool IsUndistorted() const { return current_undistorted_; }
        float GetFps() const { return fps_; }
        size_t GetMaxPoints() const { return static_cast<size_t>(depth_width_) * static_cast<size_t>(depth_height_); }
        const std::string& GetFilePath() const { return file_path_; }

    private:
        bool FindStreams(std::string& out_error);
        bool OpenDecoder(int stream_index, AVCodecContext** out_ctx, std::string& out_error);
        void ClearDecodeQueues();
        bool PumpOnePacket();
        void DrainRgbDecoder();
        void DrainDepthDecoder();
        void ParseMetadataPacket(const AVPacket* pkt);
        bool ReadNextSyncedFrame(SyncedRgbdFrame& out_frame);
        void ApplyFrame(const SyncedRgbdFrame& frame, std::vector<PointCloudVertex>& out_points);
        void EnsureUnprojectionLut(const CameraIntrinsics& intrinsics);
        void Cleanup();

        AVFormatContext* format_ctx_{ nullptr };
        AVCodecContext* rgb_codec_ctx_{ nullptr };
        AVCodecContext* depth_codec_ctx_{ nullptr };
        SwsContext* sws_ctx_{ nullptr };
        AVFrame* decode_frame_{ nullptr };
        AVPacket* packet_{ nullptr };

        int rgb_stream_index_{ -1 };
        int depth_stream_index_{ -1 };
        int metadata_stream_index_{ -1 };
        int sws_src_format_{ -1 };
        int sws_src_width_{ 0 };
        int sws_src_height_{ 0 };

        std::string file_path_;
        int rgb_width_{ 0 };
        int rgb_height_{ 0 };
        int depth_width_{ 0 };
        int depth_height_{ 0 };
        bool current_aligned_{ true };
        bool current_undistorted_{ false };
        float fps_{ 30.0f };
        double duration_sec_{ 0.0 };
        double current_time_sec_{ 0.0 };
        double playback_time_sec_{ 0.0 };
        size_t current_frame_index_{ 0 };
        size_t next_decoded_index_{ 0 };
        size_t point_count_{ 0 };
        float playback_speed_{ 1.0f };
        bool is_open_{ false };
        bool is_playing_{ false };
        bool is_looping_{ true };
        bool eof_reached_{ false };
        bool decoders_flushed_{ false };

        std::deque<DecodedRgbFrame> rgb_queue_;
        std::deque<DecodedDepthFrame> depth_queue_;
        std::deque<DecodedMetadataFrame> metadata_queue_;
        bool has_last_metadata_{ false };
        DecodedMetadataFrame last_metadata_{};
        bool has_next_frame_{ false };
        SyncedRgbdFrame next_frame_{};

        bool has_lut_{ false };
        CameraIntrinsics lut_intrinsics_{};
        std::vector<glm::vec2> unproject_lut_;
    };
} // namespace tri
