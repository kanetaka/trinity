#include "scene/io/kinect_capture.h"
#include "core/logger.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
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
    depth_mode_ = mode;
    fps_ = 0.0f;
    point_count_ = 0;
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

std::string KinectCapture::GetErrorMessage() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return error_message_;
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

    k4a::transformation transformation(device.get_calibration(config.depth_mode, config.color_resolution));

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
