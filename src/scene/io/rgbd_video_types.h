#pragma once
#include <array>
#include <string>

namespace tri
{
    enum class CameraDistortionModel
    {
        Pinhole,
        BrownConrady,
        Rational6kt
    };

    // Camera intrinsics and lens distortion parameters matching Azure Kinect calibration.
    struct CameraIntrinsics
    {
        int width;
        int height;
        CameraDistortionModel model;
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

    // Rigid transform from depth camera coordinates to color camera coordinates:
    // p_color = rotation * p_depth + translation_meters (rotation is 3x3 row-major).
    struct CameraExtrinsics
    {
        std::array<float, 9> rotation;
        std::array<float, 3> translation_meters;
    };

    struct RgbdFrameMetadata
    {
        bool aligned;
        bool undistorted;
        CameraIntrinsics depth_intrinsics;
        CameraIntrinsics color_intrinsics;
        CameraExtrinsics depth_to_color;
    };

    struct RgbdRecorderConfig
    {
        std::string output_path;
        int rgb_width;
        int rgb_height;
        int depth_width;
        int depth_height;
        int fps;
    };

    struct KinectRecordingOptions
    {
        bool align_to_depth;
        bool undistort;
    };
} // namespace tri
