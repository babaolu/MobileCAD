#pragma once

#include <algorithm>
#include <cmath>

#include "utils/math/Mat4.h"
#include "utils/math/Vec3.h"

namespace rendering
{

class Camera
{
   public:
    // Far enough out to show a 100 m scene in the narrow part of the screen a half-open sheet
    // leaves
    static constexpr float kMinDistance = 0.01f;  // a 1 cm part fills the view from here
    static constexpr float kMaxDistance = 1500.0f;

    utils::math::Vec3f m_target{0.0f, 0.0f, 0.0f};
    float m_yaw{0.785398f};    // 45 deg in radians
    float m_pitch{0.523599f};  // 30 deg in radians
    float m_distance{4.0f};
    float m_fovY{0.785398f};  // 45 deg in radians
    float m_zFar{5000.0f};    // depth is reversed, so a far plane this far costs no precision

    Camera() = default;

    // Moves in with the camera, so that small parts aren't cut off
    float nearPlane() const noexcept { return std::min(0.1f, m_distance * 0.05f); }

    utils::math::Vec3f getEyePosition() const noexcept
    {
        float cosPitch = std::cos(m_pitch);
        float sinPitch = std::sin(m_pitch);
        float cosYaw = std::cos(m_yaw);
        float sinYaw = std::sin(m_yaw);

        float x = m_target.x + m_distance * cosPitch * sinYaw;
        float y = m_target.y + m_distance * sinPitch;
        float z = m_target.z + m_distance * cosPitch * cosYaw;
        return utils::math::Vec3f(x, y, z);
    }

    void orbit(float deltaX, float deltaY) noexcept
    {
        m_yaw -= deltaX * 0.005f;
        m_pitch += deltaY * 0.005f;
        m_pitch = std::clamp(m_pitch, -1.48f, 1.48f);
    }

    void zoom(float scaleFactor) noexcept
    {
        m_distance *= scaleFactor;
        m_distance = std::clamp(m_distance, kMinDistance, kMaxDistance);
    }

    // Where an empty scene is looked at, with the default m_distance
    static utils::math::Vec3f defaultTarget() noexcept { return {0.0f, 0.5f, 0.0f}; }

    // These set the direction only; CADApp::requestView() then fits the parts
    void setViewIso() noexcept
    {
        m_yaw = 0.785398f;    // 45 deg
        m_pitch = 0.523599f;  // 30 deg
    }

    void setViewTop() noexcept
    {
        m_yaw = 0.0f;
        m_pitch = 1.48f;
    }

    void setViewFront() noexcept
    {
        m_yaw = 0.0f;
        m_pitch = 0.0f;
    }

    void setViewRight() noexcept
    {
        m_yaw = 1.570796f;
        m_pitch = 0.0f;
    }

    void pan(float deltaX, float deltaY, float viewportHeight) noexcept
    {
        if (viewportHeight <= 0.0f)
            return;

        utils::math::Vec3f eye = getEyePosition();
        utils::math::Vec3f forward = (m_target - eye).normalized();
        utils::math::Vec3f worldUp(0.0f, 1.0f, 0.0f);
        utils::math::Vec3f right = forward.cross(worldUp).normalized();
        utils::math::Vec3f up = right.cross(forward).normalized();

        float factor = m_distance / viewportHeight;
        utils::math::Vec3f shift = (right * (-deltaX) + up * deltaY) * factor;
        m_target += shift;
    }

    utils::math::Mat4f getViewMatrix() const noexcept
    {
        utils::math::Vec3f eye = getEyePosition();
        utils::math::Vec3f up(0.0f, 1.0f, 0.0f);
        return utils::math::Mat4f::lookAt(eye, m_target, up);
    }

    utils::math::Mat4f getViewProjectionMatrix(float aspect) const noexcept
    {
        auto proj = utils::math::Mat4f::perspective(m_fovY, aspect, nearPlane(), m_zFar);
        auto view = getViewMatrix();
        return proj * view;
    }

    // World to screen as the user sees it, for picking and for overlays. The picture is drawn with
    // getViewProjectionMatrix() in a viewport moved down by `shiftY` viewport heights (the shader
    // derives lighting from clip coordinates, so the GPU matrix must stay unshifted); this matrix
    // contains the same move. The shift is an argument because Camera is saved to files.
    utils::math::Mat4f getScreenMatrix(float aspect, float shiftY) const noexcept
    {
        // clip y += 2 * shiftY * w
        return utils::math::Mat4f::translation(0.0f, 2.0f * shiftY, 0.0f) *
               getViewProjectionMatrix(aspect);
    }
};

}  // namespace rendering
