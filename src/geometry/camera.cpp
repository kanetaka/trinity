#include "geometry/camera.h"
#include <algorithm>
#include <cmath>

using namespace tri;

Camera::Camera(glm::dvec3 position, glm::dvec3 up, float yaw, float pitch)
    : front_(glm::dvec3(0.0, 1.0, 0.0)), target_(0.0, 0.0, 0.0), distance_(5.0),
      movement_speed_(2.5), mouse_sensitivity_(0.1), zoom_(45.0)
{
    position_ = position;
    world_up_ = up;
    yaw_ = yaw;
    pitch_ = pitch;

    double len = glm::length(position_ - target_);
    if (len > 0.001)
    {
        distance_ = len;
    }
    UpdateCameraVectors();
}

glm::mat4 Camera::GetViewMatrix() const
{
    return glm::lookAt(glm::vec3(0.0f), glm::vec3(front_), glm::vec3(up_));
}

glm::mat4 Camera::GetProjectionMatrix(float aspect) const
{
    // Note: GLM projection uses OpenGL clip space (-1 to 1 Z).
    // Vulkan clip space is 0 to 1 Z. We will fix this in the projection matrix
    // calculation.
    glm::mat4 proj = glm::perspective(glm::radians(static_cast<float>(zoom_)), aspect, 0.1f, 1000.0f);
    proj[1][1] *= -1; // Invert Y for Vulkan
    return proj;
}

void Camera::ProcessKeyboard(const Uint8* state, float delta_time)
{
    double velocity = movement_speed_ * (double)delta_time;
    glm::dvec3 move(0.0);
    if (state[SDL_SCANCODE_W])
        move += front_ * velocity;
    if (state[SDL_SCANCODE_S])
        move -= front_ * velocity;
    if (state[SDL_SCANCODE_A])
        move -= right_ * velocity;
    if (state[SDL_SCANCODE_D])
        move += right_ * velocity;
    if (state[SDL_SCANCODE_Q])
        move -= up_ * velocity;
    if (state[SDL_SCANCODE_E])
        move += up_ * velocity;

    position_ += move;
    target_ += move;
}

void Camera::ProcessMouseMovement(float xoffset, float yoffset, bool constrain_pitch)
{
    xoffset *= (float)mouse_sensitivity_;
    yoffset *= (float)mouse_sensitivity_;

    yaw_ += xoffset;
    pitch_ -= yoffset; // Screen Y points down

    if (constrain_pitch)
    {
        if (pitch_ > 89.0f)
            pitch_ = 89.0f;
        if (pitch_ < -89.0f)
            pitch_ = -89.0f;
    }

    UpdateCameraVectors();
}

void Camera::ProcessMouseScroll(float yoffset)
{
    // Dolly in/out along target direction
    double factor = std::pow(0.9, static_cast<double>(yoffset));
    distance_ *= factor;
    distance_ = std::max(distance_, 0.001);
    position_ = target_ - front_ * distance_;
}

void Camera::ProcessMousePanning(float xoffset, float yoffset)
{
    double factor = mouse_sensitivity_ * 0.005 * distance_;
    glm::dvec3 pan = (-right_ * static_cast<double>(xoffset) + up_ * static_cast<double>(yoffset)) * factor;
    target_ += pan;
    position_ += pan;
}

void Camera::SetTarget(const glm::dvec3& target)
{
    target_ = target;
    position_ = target_ - front_ * distance_;
}

void Camera::SetDistance(double distance)
{
    distance_ = std::max(distance, 0.001);
    position_ = target_ - front_ * distance_;
}

void Camera::SetPosition(const glm::dvec3& position)
{
    position_ = position;
    glm::dvec3 diff = target_ - position_;
    double len = glm::length(diff);
    if (len > 0.0001)
    {
        distance_ = len;
        front_ = diff / len;
        pitch_ = static_cast<float>(glm::degrees(std::asin(front_.z)));
        yaw_ = static_cast<float>(glm::degrees(std::atan2(front_.x, front_.y)));
        right_ = glm::normalize(glm::cross(front_, world_up_));
        up_ = glm::normalize(glm::cross(right_, front_));
    }
}

void Camera::SetYaw(float yaw)
{
    yaw_ = yaw;
    UpdateCameraVectors();
}

void Camera::SetPitch(float pitch)
{
    pitch_ = pitch;
    UpdateCameraVectors();
}

void Camera::FocusOn(const glm::dvec3& center, double radius, float fov_deg)
{
    target_ = center;
    if (radius <= 0.0001)
    {
        radius = 1.0;
    }

    double half_fov = glm::radians(fov_deg * 0.5);
    // Camera distance ensuring point cloud bounding sphere fits in FOV with margin
    distance_ = (radius / std::sin(half_fov)) * 1.25;

    // Pleasant viewing perspective: angled slightly from top-down
    yaw_ = 30.0f;
    pitch_ = -20.0f;

    UpdateCameraVectors();
}

void Camera::UpdateCameraVectors()
{
    glm::dvec3 front;
    front.x = sin(glm::radians(yaw_)) * cos(glm::radians(pitch_));
    front.y = cos(glm::radians(yaw_)) * cos(glm::radians(pitch_));
    front.z = sin(glm::radians(pitch_));
    front_ = glm::normalize(front);

    // Normalize the vectors, because their length gets closer to 0 the more you
    // look up or down
    right_ = glm::normalize(glm::cross(front_, world_up_));
    up_ = glm::normalize(glm::cross(right_, front_));

    // Orbit around target
    position_ = target_ - front_ * distance_;
}

