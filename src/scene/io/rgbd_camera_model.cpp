#include "scene/io/rgbd_camera_model.h"
#include <algorithm>
#include <cmath>
#include <limits>

using namespace tri;

namespace
{
    constexpr int UNPROJECT_MAX_ITERATIONS = 20;
    constexpr double UNPROJECT_TOLERANCE_SQ = 1e-16;
    constexpr double MIN_DENOMINATOR = 1e-12;
} // namespace

CameraExtrinsics RgbdCameraModel::MakeIdentityExtrinsics()
{
    CameraExtrinsics ext{};
    ext.rotation = { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };
    ext.translation_meters = { 0.0f, 0.0f, 0.0f };
    return ext;
}

CameraIntrinsics RgbdCameraModel::MakeUndistortedIntrinsics(const CameraIntrinsics& raw)
{
    CameraIntrinsics pinhole{};
    pinhole.width = raw.width;
    pinhole.height = raw.height;
    pinhole.model = CameraDistortionModel::Pinhole;
    pinhole.cx = raw.cx;
    pinhole.cy = raw.cy;
    pinhole.fx = raw.fx;
    pinhole.fy = raw.fy;
    return pinhole;
}

bool RgbdCameraModel::IntrinsicsEqual(const CameraIntrinsics& a, const CameraIntrinsics& b)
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

bool RgbdCameraModel::HasZeroDistortion(const CameraIntrinsics& intr)
{
    return intr.model == CameraDistortionModel::Pinhole ||
        (intr.k1 == 0.0f && intr.k2 == 0.0f && intr.k3 == 0.0f &&
         intr.k4 == 0.0f && intr.k5 == 0.0f && intr.k6 == 0.0f &&
         intr.p1 == 0.0f && intr.p2 == 0.0f &&
         intr.codx == 0.0f && intr.cody == 0.0f);
}

bool RgbdCameraModel::ProjectNormalized(
    double x,
    double y,
    const CameraIntrinsics& intr,
    double& out_u,
    double& out_v)
{
    if (intr.fx <= 0.0f || intr.fy <= 0.0f)
    {
        return false;
    }

    if (HasZeroDistortion(intr))
    {
        if (intr.metric_radius > 0.0f)
        {
            const double max_r2 = static_cast<double>(intr.metric_radius) * static_cast<double>(intr.metric_radius);
            if (x * x + y * y > max_r2)
            {
                return false;
            }
        }
        out_u = x * static_cast<double>(intr.fx) + static_cast<double>(intr.cx);
        out_v = y * static_cast<double>(intr.fy) + static_cast<double>(intr.cy);
        return std::isfinite(out_u) && std::isfinite(out_v);
    }

    const double xp = x - static_cast<double>(intr.codx);
    const double yp = y - static_cast<double>(intr.cody);
    const double xp2 = xp * xp;
    const double yp2 = yp * yp;
    const double xyp = xp * yp;
    const double rs = xp2 + yp2;

    if (intr.metric_radius > 0.0f)
    {
        const double max_r2 = static_cast<double>(intr.metric_radius) * static_cast<double>(intr.metric_radius);
        if (rs > max_r2)
        {
            return false;
        }
    }

    const double rs2 = rs * rs;
    const double rs3 = rs2 * rs;
    const double num = 1.0 + intr.k1 * rs + intr.k2 * rs2 + intr.k3 * rs3;
    const double den = 1.0 + intr.k4 * rs + intr.k5 * rs2 + intr.k6 * rs3;
    if (std::abs(den) < MIN_DENOMINATOR)
    {
        return false;
    }

    const double d = num / den;
    const double t = (intr.model == CameraDistortionModel::Rational6kt) ? 1.0 : 2.0;
    const double xp_d = xp * d + (rs + 2.0 * xp2) * intr.p2 + t * xyp * intr.p1;
    const double yp_d = yp * d + (rs + 2.0 * yp2) * intr.p1 + t * xyp * intr.p2;

    out_u = (xp_d + static_cast<double>(intr.codx)) * static_cast<double>(intr.fx) + static_cast<double>(intr.cx);
    out_v = (yp_d + static_cast<double>(intr.cody)) * static_cast<double>(intr.fy) + static_cast<double>(intr.cy);
    return std::isfinite(out_u) && std::isfinite(out_v);
}

glm::vec2 RgbdCameraModel::UnprojectPixel(double u, double v, const CameraIntrinsics& intr)
{
    const float nan_val = std::numeric_limits<float>::quiet_NaN();
    if (intr.fx <= 0.0f || intr.fy <= 0.0f)
    {
        return glm::vec2(nan_val, nan_val);
    }

    if (HasZeroDistortion(intr))
    {
        const double x = (u - static_cast<double>(intr.cx)) / static_cast<double>(intr.fx);
        const double y = (v - static_cast<double>(intr.cy)) / static_cast<double>(intr.fy);
        if (intr.metric_radius > 0.0f)
        {
            const double max_r2 = static_cast<double>(intr.metric_radius) * static_cast<double>(intr.metric_radius);
            if (x * x + y * y > max_r2)
            {
                return glm::vec2(nan_val, nan_val);
            }
        }
        return glm::vec2(static_cast<float>(x), static_cast<float>(y));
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
        if (std::abs(den) < MIN_DENOMINATOR)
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
        if (std::abs(det) < MIN_DENOMINATOR)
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

std::vector<glm::vec2> RgbdCameraModel::BuildUndistortMap(const CameraIntrinsics& raw)
{
    const float nan_val = std::numeric_limits<float>::quiet_NaN();
    std::vector<glm::vec2> map(
        static_cast<size_t>(raw.width) * static_cast<size_t>(raw.height),
        glm::vec2(nan_val, nan_val));

    if (raw.width <= 0 || raw.height <= 0 || raw.fx <= 0.0f || raw.fy <= 0.0f)
    {
        return map;
    }

    for (int y = 0; y < raw.height; ++y)
    {
        const double ny = (static_cast<double>(y) - static_cast<double>(raw.cy)) / static_cast<double>(raw.fy);
        const size_t row_offset = static_cast<size_t>(y) * static_cast<size_t>(raw.width);
        for (int x = 0; x < raw.width; ++x)
        {
            const double nx = (static_cast<double>(x) - static_cast<double>(raw.cx)) / static_cast<double>(raw.fx);
            double src_u = 0.0;
            double src_v = 0.0;
            if (ProjectNormalized(nx, ny, raw, src_u, src_v) &&
                src_u >= 0.0 && src_u <= static_cast<double>(raw.width - 1) &&
                src_v >= 0.0 && src_v <= static_cast<double>(raw.height - 1))
            {
                map[row_offset + static_cast<size_t>(x)] = glm::vec2(
                    static_cast<float>(src_u),
                    static_cast<float>(src_v));
            }
        }
    }

    return map;
}

void RgbdCameraModel::UndistortBgra32(
    const uint8_t* src,
    int src_stride,
    int width,
    int height,
    const std::vector<glm::vec2>& map,
    std::vector<uint8_t>& out_dst)
{
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    out_dst.assign(pixel_count * 4, 0);
    if (!src || map.size() != pixel_count)
    {
        return;
    }

    for (size_t i = 0; i < pixel_count; ++i)
    {
        const glm::vec2 uv = map[i];
        if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
        {
            continue;
        }

        const int x0 = static_cast<int>(std::floor(uv.x));
        const int y0 = static_cast<int>(std::floor(uv.y));
        const int x1 = (std::min)(x0 + 1, width - 1);
        const int y1 = (std::min)(y0 + 1, height - 1);
        const float fx = uv.x - static_cast<float>(x0);
        const float fy = uv.y - static_cast<float>(y0);

        const uint8_t* p00 = src + static_cast<size_t>(y0) * static_cast<size_t>(src_stride) + static_cast<size_t>(x0) * 4;
        const uint8_t* p10 = src + static_cast<size_t>(y0) * static_cast<size_t>(src_stride) + static_cast<size_t>(x1) * 4;
        const uint8_t* p01 = src + static_cast<size_t>(y1) * static_cast<size_t>(src_stride) + static_cast<size_t>(x0) * 4;
        const uint8_t* p11 = src + static_cast<size_t>(y1) * static_cast<size_t>(src_stride) + static_cast<size_t>(x1) * 4;

        const float w00 = (1.0f - fx) * (1.0f - fy);
        const float w10 = fx * (1.0f - fy);
        const float w01 = (1.0f - fx) * fy;
        const float w11 = fx * fy;

        uint8_t* dst = out_dst.data() + i * 4;
        for (int c = 0; c < 4; ++c)
        {
            const float val = w00 * p00[c] + w10 * p10[c] + w01 * p01[c] + w11 * p11[c];
            dst[c] = static_cast<uint8_t>(std::clamp(std::lround(val), 0L, 255L));
        }
    }
}

void RgbdCameraModel::UndistortDepth16(
    const uint16_t* src,
    int src_stride_bytes,
    int width,
    int height,
    const std::vector<glm::vec2>& map,
    std::vector<uint16_t>& out_dst)
{
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    out_dst.assign(pixel_count, 0);
    if (!src || map.size() != pixel_count)
    {
        return;
    }

    const auto* src_bytes = reinterpret_cast<const uint8_t*>(src);
    for (size_t i = 0; i < pixel_count; ++i)
    {
        const glm::vec2 uv = map[i];
        if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
        {
            continue;
        }

        const int sx = std::clamp(static_cast<int>(std::lround(uv.x)), 0, width - 1);
        const int sy = std::clamp(static_cast<int>(std::lround(uv.y)), 0, height - 1);
        const auto* row = reinterpret_cast<const uint16_t*>(src_bytes + static_cast<size_t>(sy) * static_cast<size_t>(src_stride_bytes));
        out_dst[i] = row[sx];
    }
}
