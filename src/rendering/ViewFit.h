#pragma once

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

#include "rendering/Camera.h"

namespace rendering
{

// A part of the picture as slopes from the view axis: a point `depth` in front of the eye, `a` to
// the right and `b` up is inside when left <= a / depth <= right and bottom <= b / depth <= top
struct ViewWindow
{
    float left{0.0f};
    float right{0.0f};
    float bottom{0.0f};
    float top{0.0f};
};

// The camera with the yaw and pitch of `direction` that shows every point inside `window` from as
// near as possible. Nothing without points or with an empty window.
inline std::optional<Camera> fitCamera(const Camera& direction,
                                       const std::vector<utils::math::Vec3f>& points,
                                       const ViewWindow& window)
{
    if (points.empty() || window.right <= window.left || window.top <= window.bottom)
        return std::nullopt;

    const auto view = direction.getViewMatrix();
    const utils::math::Vec3f right{view(0, 0), view(0, 1), view(0, 2)};
    const utils::math::Vec3f up{view(1, 0), view(1, 1), view(1, 2)};
    const utils::math::Vec3f forward{-view(2, 0), -view(2, 1), -view(2, 2)};

    // With the eye at (ex, ey, ez) along those axes, the point (a, b, c) is inside when
    //   a - right * (c - ez) <= ex <= a - left * (c - ez), and the same for ey with bottom and top
    constexpr float kInf = std::numeric_limits<float>::max();
    float exMin = -kInf, exMax = kInf, eyMin = -kInf, eyMax = kInf;
    float nearest = kInf, farthest = -kInf;
    for (const auto& p : points)
    {
        const float a = p.dot(right);
        const float b = p.dot(up);
        const float c = p.dot(forward);
        exMin = std::max(exMin, a - window.right * c);
        exMax = std::min(exMax, a - window.left * c);
        eyMin = std::max(eyMin, b - window.top * c);
        eyMax = std::min(eyMax, b - window.bottom * c);
        nearest = std::min(nearest, c);
        farthest = std::max(farthest, c);
    }
    const float middle = (nearest + farthest) * 0.5f;
    float ez = std::min((exMax - exMin) / (window.right - window.left),
                        (eyMax - eyMin) / (window.top - window.bottom));
    // The nearest point stays 2 near planes away: 0.2 m, or a tenth of the distance if that is less
    const float clear = std::max(nearest - 0.2f, middle - (middle - nearest) / 0.9f);
    ez = std::min({ez, clear, middle - Camera::kMinDistance});
    ez = std::max(ez, middle - Camera::kMaxDistance);
    const float ex = ((exMin + window.right * ez) + (exMax + window.left * ez)) * 0.5f;
    const float ey = ((eyMin + window.top * ez) + (eyMax + window.bottom * ez)) * 0.5f;

    Camera fitted = direction;
    fitted.m_distance = middle - ez;  // orbiting turns the view around the middle of the parts
    fitted.m_target = right * ex + up * ey + forward * middle;
    return fitted;
}

}  // namespace rendering
