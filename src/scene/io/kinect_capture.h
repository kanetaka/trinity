#pragma once
#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "scene/io/point_cloud_types.h"
#include "scene/io/rgbd_video_types.h"

namespace tri
{
    enum class KinectDepthMode
    {
        NarrowBinned,
        NarrowUnbinned,
        WideBinned,
        WideUnbinned,
        Count
    };

    enum class KinectStatus
    {
        Idle,
        Starting,
        Streaming,
        Stopping,
        Failed
    };

    struct KinectDepthModeInfo
    {
        const char* name;
        size_t max_points;
        float point_size; // Default size of a rendered point in meters
    };

    // Streams colored point clouds from an Azure Kinect on a worker thread.
    // Points are in meters, in the engine coordinate system (+X right, +Y forward, +Z up),
    // with the depth camera at the origin.
    class KinectCapture
    {
    public:
        KinectCapture() = default;
        ~KinectCapture();

        KinectCapture(const KinectCapture&) = delete;
        KinectCapture& operator=(const KinectCapture&) = delete;

        // False if the engine was built without the Azure Kinect Sensor SDK.
        static bool IsSupported();
        static const KinectDepthModeInfo& GetDepthModeInfo(KinectDepthMode mode);

        bool Start(KinectDepthMode mode);

        // Requests the worker to stop without waiting for the device to be closed.
        void RequestStop();

        // Moves the latest frame into out_points. Returns false if there is no new frame.
        bool ConsumeFrame(std::vector<PointCloudVertex>& out_points);

        bool StartRecording(const std::string& output_path, const KinectRecordingOptions& options);
        void StopRecording();

        bool IsRunning() const { return is_running_; }
        bool IsRecording() const { return is_recording_; }
        KinectStatus GetStatus() const { return status_; }
        KinectDepthMode GetDepthMode() const { return depth_mode_; }
        float GetFps() const { return fps_; }
        size_t GetPointCount() const { return point_count_; }
        size_t GetRecordedFrameCount() const { return recorded_frame_count_; }
        std::string GetErrorMessage() const;
        std::string GetRecordingPath() const;
        std::string GetRecordingError() const;
        KinectRecordingOptions GetRecordingOptions() const;

    private:
        void RunWorker(KinectDepthMode mode);
        void Stream(KinectDepthMode mode);
        void Fail(const std::string& message);

        std::thread worker_thread_;
        std::atomic<bool> is_running_{ false };
        std::atomic<bool> stop_requested_{ false };
        std::atomic<KinectStatus> status_{ KinectStatus::Idle };
        std::atomic<KinectDepthMode> depth_mode_{ KinectDepthMode::NarrowBinned };
        std::atomic<float> fps_{ 0.0f };
        std::atomic<size_t> point_count_{ 0 };
        std::atomic<bool> is_recording_{ false };
        std::atomic<size_t> recorded_frame_count_{ 0 };

        mutable std::mutex mutex_;
        std::vector<PointCloudVertex> latest_points_;
        bool has_new_frame_{ false };
        std::string error_message_;

        mutable std::mutex recording_mutex_;
        bool recording_start_requested_{ false };
        bool recording_stop_requested_{ false };
        KinectRecordingOptions recording_options_{ true, false };
        std::string recording_path_;
        std::string recording_error_;
    };
} // namespace tri
