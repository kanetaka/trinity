#pragma once
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>
#include "scene/io/rgbd_video_types.h"

namespace tri
{
    struct RgbdCameraModel
    {
        static CameraExtrinsics MakeIdentityExtrinsics();
        static CameraIntrinsics MakeUndistortedIntrinsics(const CameraIntrinsics& raw);
        static bool IntrinsicsEqual(const CameraIntrinsics& a, const CameraIntrinsics& b);
        static bool HasZeroDistortion(const CameraIntrinsics& intr);

        // Projects normalized camera coordinates (x = X/Z, y = Y/Z) to pixel coordinates (u, v).
        // Returns false if outside the valid metric radius or numerically invalid.
        static bool ProjectNormalized(
            double x,
            double y,
            const CameraIntrinsics& intr,
            double& out_u,
            double& out_v);

        // Unprojects pixel coordinates (u, v) to normalized camera ray (X/Z, Y/Z).
        // Returns NaN components if outside the valid metric radius or non-convergent.
        static glm::vec2 UnprojectPixel(double u, double v, const CameraIntrinsics& intr);

        // Builds a per-pixel remapping table from an undistorted pinhole image to the raw distorted image.
        // Entries outside the source image or valid metric radius are set to NaN.
        static std::vector<glm::vec2> BuildUndistortMap(const CameraIntrinsics& raw);

        // Remaps BGRA32 image using bilinear interpolation. Invalid pixels are set to transparent black.
        static void UndistortBgra32(
            const uint8_t* src,
            int src_stride,
            int width,
            int height,
            const std::vector<glm::vec2>& map,
            std::vector<uint8_t>& out_dst);

        // Remaps 16-bit depth image using nearest-neighbor sampling to avoid flying pixels across edges.
        static void UndistortDepth16(
            const uint16_t* src,
            int src_stride_bytes,
            int width,
            int height,
            const std::vector<glm::vec2>& map,
            std::vector<uint16_t>& out_dst);
    };
} // namespace tri
