#include "scene/io/kinect_capture.h"
#include "scene/io/rgbd_camera_model.h"
#include "scene/io/rgbd_video_recorder.h"
#include "core/logger.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <stdexcept>
#include <utility>

#if defined(TRI_HAS_KINECT)
#include <k4a/k4a.hpp>
#endif

using namespace tri;

KinectCapture::~KinectCapture()
{
    RequestStop();
    if (worker_thread_.joinable())
    {
        worker_thread_.join();
    }
}

bool KinectCapture::IsSupported()
{
#if defined(TRI_HAS_KINECT)
    return true;
#else
    return false;
#endif
}

const KinectDepthModeInfo& KinectCapture::GetDepthModeInfo(KinectDepthMode mode)
{
    static constexpr std::array<KinectDepthModeInfo, static_cast<size_t>(KinectDepthMode::Count)> DEPTH_MODES =
    { {
        { "Narrow FOV, Fast (320x288, 30 fps)", 320 * 288, 0.010f },
        { "Narrow FOV, Detailed (640x576, 30 fps)", 640 * 576, 0.005f },
        { "Wide FOV, Fast (512x512, 30 fps)", 512 * 512, 0.010f },
        { "Wide FOV, Detailed (1024x1024, 15 fps)", 1024 * 1024, 0.005f },
    } };
    return DEPTH_MODES[static_cast<size_t>(mode)];
}

bool KinectCapture::Start(KinectDepthMode mode)
{
    if (is_running_)
    {
        return false;
    }
    if (worker_thread_.joinable())
    {
        worker_thread_.join();
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        has_new_frame_ = false;
        error_message_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(recording_mutex_);
        recording_start_requested_ = false;
        recording_stop_requested_ = false;
        recording_path_.clear();
        recording_error_.clear();
    }
    depth_mode_ = mode;
    fps_ = 0.0f;
    point_count_ = 0;
    is_recording_ = false;
    recorded_frame_count_ = 0;
    stop_requested_ = false;
    status_ = KinectStatus::Starting;
    is_running_ = true;

    worker_thread_ = std::thread(&KinectCapture::RunWorker, this, mode);
    return true;
}

void KinectCapture::RequestStop()
{
    stop_requested_ = true;
}

bool KinectCapture::ConsumeFrame(std::vector<PointCloudVertex>& out_points)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!has_new_frame_ || stop_requested_)
    {
        return false;
    }
    std::swap(out_points, latest_points_);
    has_new_frame_ = false;
    return true;
}

bool KinectCapture::StartRecording(const std::string& output_path, const KinectRecordingOptions& options)
{
    if (!is_running_ || status_ != KinectStatus::Streaming || output_path.empty())
    {
        return false;
    }

    std::lock_guard<std::mutex> lock(recording_mutex_);
    if (is_recording_ || recording_start_requested_)
    {
        return false;
    }

    recording_path_ = output_path;
    recording_options_ = options;
    recording_error_.clear();
    recording_start_requested_ = true;
    recording_stop_requested_ = false;
    recorded_frame_count_ = 0;
    is_recording_ = true;
    return true;
}

void KinectCapture::StopRecording()
{
    std::lock_guard<std::mutex> lock(recording_mutex_);
    if (!is_recording_ && !recording_start_requested_)
    {
        return;
    }
    recording_start_requested_ = false;
    recording_stop_requested_ = true;
}

std::string KinectCapture::GetErrorMessage() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return error_message_;
}

std::string KinectCapture::GetRecordingPath() const
{
    std::lock_guard<std::mutex> lock(recording_mutex_);
    return recording_path_;
}

std::string KinectCapture::GetRecordingError() const
{
    std::lock_guard<std::mutex> lock(recording_mutex_);
    return recording_error_;
}

KinectRecordingOptions KinectCapture::GetRecordingOptions() const
{
    std::lock_guard<std::mutex> lock(recording_mutex_);
    return recording_options_;
}

void KinectCapture::Fail(const std::string& message)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        error_message_ = message;
    }
    status_ = KinectStatus::Failed;
    TRI_LOG_ERROR("Kinect", message);
}

void KinectCapture::RunWorker(KinectDepthMode mode)
{
    try
    {
        Stream(mode);
        status_ = KinectStatus::Idle;
        TRI_LOG_INFO("Kinect", "Streaming stopped.");
    }
    catch (const std::exception& e)
    {
        Fail(e.what());
    }
    is_running_ = false;
}

#if defined(TRI_HAS_KINECT)

namespace
{
    constexpr std::chrono::milliseconds CAPTURE_TIMEOUT{ 100 };
    constexpr std::chrono::seconds NO_FRAME_TIMEOUT{ 5 };
    constexpr float METERS_PER_MILLIMETER = 0.001f;

    k4a_depth_mode_t ToK4aDepthMode(KinectDepthMode mode)
    {
        switch (mode)
        {
            case KinectDepthMode::NarrowBinned: return K4A_DEPTH_MODE_NFOV_2X2BINNED;
            case KinectDepthMode::NarrowUnbinned: return K4A_DEPTH_MODE_NFOV_UNBINNED;
            case KinectDepthMode::WideBinned: return K4A_DEPTH_MODE_WFOV_2X2BINNED;
            case KinectDepthMode::WideUnbinned: return K4A_DEPTH_MODE_WFOV_UNBINNED;
            default: throw std::invalid_argument("Unknown Kinect depth mode.");
        }
    }

    CameraIntrinsics ExtractCameraIntrinsics(const k4a_calibration_camera_t& cam)
    {
        const auto& param = cam.intrinsics.parameters.param;

        CameraIntrinsics intrinsics{};
        intrinsics.width = cam.resolution_width;
        intrinsics.height = cam.resolution_height;
        intrinsics.model = (cam.intrinsics.type == K4A_CALIBRATION_LENS_DISTORTION_MODEL_RATIONAL_6KT)
            ? CameraDistortionModel::Rational6kt
            : CameraDistortionModel::BrownConrady;
        intrinsics.cx = param.cx;
        intrinsics.cy = param.cy;
        intrinsics.fx = param.fx;
        intrinsics.fy = param.fy;
        intrinsics.k1 = param.k1;
        intrinsics.k2 = param.k2;
        intrinsics.k3 = param.k3;
        intrinsics.k4 = param.k4;
        intrinsics.k5 = param.k5;
        intrinsics.k6 = param.k6;
        intrinsics.codx = param.codx;
        intrinsics.cody = param.cody;
        intrinsics.p2 = param.p2;
        intrinsics.p1 = param.p1;
        intrinsics.metric_radius = param.metric_radius;
        return intrinsics;
    }

    CameraExtrinsics ExtractDepthToColorExtrinsics(const k4a::calibration& calibration)
    {
        const k4a_calibration_extrinsics_t& ext =
            calibration.extrinsics[K4A_CALIBRATION_TYPE_DEPTH][K4A_CALIBRATION_TYPE_COLOR];
        CameraExtrinsics result{};
        for (size_t i = 0; i < 9; ++i)
        {
            result.rotation[i] = ext.rotation[i];
        }
        for (size_t i = 0; i < 3; ++i)
        {
            result.translation_meters[i] = ext.translation[i] * METERS_PER_MILLIMETER;
        }
        return result;
    }

    // Converts the aligned depth and color images, skipping pixels without depth or color.
    void ConvertPoints(const k4a::image& xyz_image, const k4a::image& color_image, std::vector<PointCloudVertex>& out_points)
    {
        const auto* xyz = reinterpret_cast<const int16_t*>(xyz_image.get_buffer());
        const auto* bgra = color_image.get_buffer();
        const size_t pixel_count = static_cast<size_t>(xyz_image.get_width_pixels()) * xyz_image.get_height_pixels();

        out_points.clear();
        out_points.reserve(pixel_count);
        for (size_t i = 0; i < pixel_count; ++i, xyz += 3, bgra += 4)
        {
            const bool has_color = (bgra[0] | bgra[1] | bgra[2] | bgra[3]) != 0;
            if (xyz[2] <= 0 || !has_color)
            {
                continue;
            }

            // Kinect: +X right, +Y down, +Z forward. Engine: +X right, +Y forward, +Z up.
            PointCloudVertex point;
            point.position = glm::vec3(xyz[0], xyz[2], -xyz[1]) * METERS_PER_MILLIMETER;
            point.color = glm::vec3(bgra[2], bgra[1], bgra[0]) / 255.0f;
            out_points.push_back(point);
        }
    }
} // namespace

void KinectCapture::Stream(KinectDepthMode mode)
{
    if (k4a::device::get_installed_count() == 0)
    {
        throw std::runtime_error("No Azure Kinect was found. Check the USB and power connections.");
    }

    TRI_LOG_INFO("Kinect", std::string("Opening Azure Kinect: ") + GetDepthModeInfo(mode).name);

    k4a::device device = k4a::device::open(K4A_DEVICE_DEFAULT);
    k4a_device_configuration_t config = K4A_DEVICE_CONFIG_INIT_DISABLE_ALL;
    config.color_format = K4A_IMAGE_FORMAT_COLOR_BGRA32;
    config.color_resolution = K4A_COLOR_RESOLUTION_720P;
    config.depth_mode = ToK4aDepthMode(mode);
    config.camera_fps = (mode == KinectDepthMode::WideUnbinned) ? K4A_FRAMES_PER_SECOND_15 : K4A_FRAMES_PER_SECOND_30;
    config.synchronized_images_only = true;
    device.start_cameras(&config);

    const k4a::calibration calibration = device.get_calibration(config.depth_mode, config.color_resolution);
    const CameraIntrinsics raw_depth_intrinsics = ExtractCameraIntrinsics(calibration.depth_camera_calibration);
    const CameraIntrinsics raw_color_intrinsics = ExtractCameraIntrinsics(calibration.color_camera_calibration);
    const CameraIntrinsics pinhole_depth_intrinsics = RgbdCameraModel::MakeUndistortedIntrinsics(raw_depth_intrinsics);
    const CameraIntrinsics pinhole_color_intrinsics = RgbdCameraModel::MakeUndistortedIntrinsics(raw_color_intrinsics);
    const CameraExtrinsics depth_to_color_extrinsics = ExtractDepthToColorExtrinsics(calibration);
    const int target_fps = (mode == KinectDepthMode::WideUnbinned) ? 15 : 30;
    k4a::transformation transformation(calibration);

    RgbdVideoRecorder recorder;
    KinectRecordingOptions active_rec_options{ true, false };
    RgbdFrameMetadata active_rec_metadata{};
    std::vector<glm::vec2> depth_undistort_map;
    std::vector<glm::vec2> color_undistort_map;
    std::vector<uint8_t> undistorted_bgra;
    std::vector<uint16_t> undistorted_depth;
    auto close_recorder = [&](const std::string& reason_error)
    {
        if (recorder.IsOpen())
        {
            std::string close_error;
            const size_t total_frames = recorder.GetRecordedFrameCount();
            const bool closed_ok = recorder.Close(close_error);
            if (!closed_ok)
            {
                TRI_LOG_ERROR("Kinect", "Failed to finalize recording: " + close_error);
            }
            else
            {
                TRI_LOG_INFO("Kinect", "Recording stopped (" + std::to_string(total_frames) + " frames).");
            }
            if (!reason_error.empty() || !closed_ok)
            {
                std::lock_guard<std::mutex> lock(recording_mutex_);
                recording_error_ = !reason_error.empty() ? reason_error : close_error;
            }
        }
        else if (!reason_error.empty())
        {
            std::lock_guard<std::mutex> lock(recording_mutex_);
            recording_error_ = reason_error;
        }
        is_recording_ = false;
    };

    class RecorderGuard
    {
    public:
        explicit RecorderGuard(std::function<void()> on_exit)
            : on_exit_(std::move(on_exit))
        {
        }
        ~RecorderGuard()
        {
            if (on_exit_)
            {
                on_exit_();
            }
        }

    private:
        std::function<void()> on_exit_;
    };
    RecorderGuard recorder_guard([&]() { close_recorder(""); });

    using Clock = std::chrono::steady_clock;
    std::vector<PointCloudVertex> points;
    auto last_frame_time = Clock::now();
    auto fps_start_time = last_frame_time;
    int fps_frame_count = 0;

    while (!stop_requested_)
    {
        k4a::capture capture;
        if (!device.get_capture(&capture, CAPTURE_TIMEOUT))
        {
            bool should_stop_rec = false;
            {
                std::lock_guard<std::mutex> lock(recording_mutex_);
                if (recording_stop_requested_)
                {
                    recording_stop_requested_ = false;
                    should_stop_rec = true;
                }
            }
            if (should_stop_rec)
            {
                close_recorder("");
            }

            if (Clock::now() - last_frame_time > NO_FRAME_TIMEOUT)
            {
                throw std::runtime_error("No frames were received from the Azure Kinect.");
            }
            continue;
        }

        const k4a::image depth_image = capture.get_depth_image();
        const k4a::image color_image = capture.get_color_image();
        if (!depth_image || !color_image)
        {
            continue;
        }

        const k4a::image aligned_color = transformation.color_image_to_depth_camera(depth_image, color_image);
        const k4a::image xyz_image = transformation.depth_image_to_point_cloud(depth_image, K4A_CALIBRATION_TYPE_DEPTH);
        ConvertPoints(xyz_image, aligned_color, points);

        {
            bool should_start_rec = false;
            bool should_stop_rec = false;
            std::string start_path;
            KinectRecordingOptions start_options{ true, false };
            {
                std::lock_guard<std::mutex> lock(recording_mutex_);
                if (recording_stop_requested_)
                {
                    recording_stop_requested_ = false;
                    should_stop_rec = true;
                }
                else if (recording_start_requested_)
                {
                    recording_start_requested_ = false;
                    should_start_rec = true;
                    start_path = recording_path_;
                    start_options = recording_options_;
                }
            }

            if (should_stop_rec)
            {
                close_recorder("");
            }
            else if (should_start_rec)
            {
                active_rec_options = start_options;

                RgbdRecorderConfig rec_config{};
                rec_config.output_path = start_path;
                rec_config.depth_width = depth_image.get_width_pixels();
                rec_config.depth_height = depth_image.get_height_pixels();
                if (active_rec_options.align_to_depth)
                {
                    rec_config.rgb_width = aligned_color.get_width_pixels();
                    rec_config.rgb_height = aligned_color.get_height_pixels();
                }
                else
                {
                    rec_config.rgb_width = color_image.get_width_pixels();
                    rec_config.rgb_height = color_image.get_height_pixels();
                }
                rec_config.fps = target_fps;

                active_rec_metadata.aligned = active_rec_options.align_to_depth;
                active_rec_metadata.undistorted = active_rec_options.undistort;
                active_rec_metadata.depth_intrinsics = active_rec_options.undistort
                    ? pinhole_depth_intrinsics
                    : raw_depth_intrinsics;
                if (active_rec_options.align_to_depth)
                {
                    active_rec_metadata.color_intrinsics = active_rec_metadata.depth_intrinsics;
                    active_rec_metadata.depth_to_color = RgbdCameraModel::MakeIdentityExtrinsics();
                }
                else
                {
                    active_rec_metadata.color_intrinsics = active_rec_options.undistort
                        ? pinhole_color_intrinsics
                        : raw_color_intrinsics;
                    active_rec_metadata.depth_to_color = depth_to_color_extrinsics;
                }

                if (active_rec_options.undistort)
                {
                    if (depth_undistort_map.empty())
                    {
                        depth_undistort_map = RgbdCameraModel::BuildUndistortMap(raw_depth_intrinsics);
                    }
                    if (!active_rec_options.align_to_depth && color_undistort_map.empty())
                    {
                        color_undistort_map = RgbdCameraModel::BuildUndistortMap(raw_color_intrinsics);
                    }
                }

                std::string open_error;
                if (recorder.Open(rec_config, open_error))
                {
                    TRI_LOG_INFO("Kinect", "Recording started: " + start_path);
                }
                else
                {
                    TRI_LOG_ERROR("Kinect", "Failed to start recording: " + open_error);
                    close_recorder(open_error);
                }
            }

            if (recorder.IsOpen())
            {
                const int64_t timestamp_us = depth_image.get_device_timestamp().count();
                const uint8_t* rgb_ptr = nullptr;
                int rgb_stride = 0;
                const uint16_t* depth_ptr = nullptr;
                int depth_stride = 0;

                const k4a::image& rgb_src = active_rec_options.align_to_depth ? aligned_color : color_image;
                if (active_rec_options.undistort)
                {
                    const int depth_w = depth_image.get_width_pixels();
                    const int depth_h = depth_image.get_height_pixels();
                    RgbdCameraModel::UndistortDepth16(
                        reinterpret_cast<const uint16_t*>(depth_image.get_buffer()),
                        depth_image.get_stride_bytes(),
                        depth_w,
                        depth_h,
                        depth_undistort_map,
                        undistorted_depth);
                    depth_ptr = undistorted_depth.data();
                    depth_stride = depth_w * static_cast<int>(sizeof(uint16_t));

                    const int rgb_w = rgb_src.get_width_pixels();
                    const int rgb_h = rgb_src.get_height_pixels();
                    const auto& rgb_map = active_rec_options.align_to_depth ? depth_undistort_map : color_undistort_map;
                    RgbdCameraModel::UndistortBgra32(
                        rgb_src.get_buffer(),
                        rgb_src.get_stride_bytes(),
                        rgb_w,
                        rgb_h,
                        rgb_map,
                        undistorted_bgra);
                    rgb_ptr = undistorted_bgra.data();
                    rgb_stride = rgb_w * 4;
                }
                else
                {
                    rgb_ptr = rgb_src.get_buffer();
                    rgb_stride = rgb_src.get_stride_bytes();
                    depth_ptr = reinterpret_cast<const uint16_t*>(depth_image.get_buffer());
                    depth_stride = depth_image.get_stride_bytes();
                }

                std::string write_error;
                if (recorder.WriteFrame(
                    rgb_ptr,
                    rgb_stride,
                    depth_ptr,
                    depth_stride,
                    timestamp_us,
                    active_rec_metadata,
                    write_error))
                {
                    recorded_frame_count_ = recorder.GetRecordedFrameCount();
                }
                else
                {
                    TRI_LOG_ERROR("Kinect", "Recording write failed: " + write_error);
                    close_recorder(write_error);
                }
            }
        }

        point_count_ = points.size();
        {
            // Only the latest frame is kept, so a slow consumer never adds latency
            std::lock_guard<std::mutex> lock(mutex_);
            std::swap(latest_points_, points);
            has_new_frame_ = true;
        }

        last_frame_time = Clock::now();
        if (status_ != KinectStatus::Streaming)
        {
            status_ = KinectStatus::Streaming;
            fps_start_time = last_frame_time;
            TRI_LOG_INFO("Kinect", "Streaming started.");
            continue;
        }

        ++fps_frame_count;
        const std::chrono::duration<float> elapsed = last_frame_time - fps_start_time;
        if (elapsed.count() >= 1.0f)
        {
            fps_ = static_cast<float>(fps_frame_count) / elapsed.count();
            fps_start_time = last_frame_time;
            fps_frame_count = 0;
        }
    }

    status_ = KinectStatus::Stopping;
    device.stop_cameras();
}

#else

void KinectCapture::Stream(KinectDepthMode)
{
    throw std::runtime_error("This build does not include Azure Kinect support.");
}

#endif
