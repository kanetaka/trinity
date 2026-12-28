#pragma once
#include <string>

namespace tri
{
    enum class CameraDistortionModel
    {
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

    struct RgbdRecorderConfig
    {
        std::string output_path;
        int width;
        int height;
        int fps;
    };
} // namespace tri
