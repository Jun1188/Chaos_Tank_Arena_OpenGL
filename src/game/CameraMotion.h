#pragma once

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace game
{
template<class Value>
struct CameraSplineSample
{
    float weight{};
    Value value{};
};

// Time curves control progress. Path curves only know their endpoints, control data and weight.
template<class Path, class Value = glm::vec3>
class CameraSpline
{
public:
    using TimeCurve = float (*)(float);
    using PathCurve = Value (*)(const Path&, float);

    constexpr CameraSpline(TimeCurve time, PathCurve path) : time_(time), path_(path) {}

    CameraSplineSample<Value> sample(const Path& controlPoints, float normalizedTime) const
    {
        const float weight = std::clamp(time_(std::clamp(normalizedTime, 0.0f, 1.0f)), 0.0f, 1.0f);
        return {weight, path_(controlPoints, weight)};
    }

private:
    TimeCurve time_;
    PathCurve path_;
};

inline float linearCameraTime(float t) { return t; }

inline float easeCameraTime(float t)
{
    return t * t * t * (t * (6.0f * t - 15.0f) + 10.0f);
}

struct CubicCameraPath { glm::vec3 start, startControl, endControl, end; };
inline glm::vec3 cubicCameraPath(const CubicCameraPath& path, float t)
{
    const float s = 1.0f - t;
    return path.start * (s * s * s) + path.startControl * (3.0f * s * s * t)
        + path.endControl * (3.0f * s * t * t) + path.end * (t * t * t);
}

// `horizon` is the catch-up time; `maxLag` hard-limits how far the anchor may trail the goal so a
// knocked-back player can never outrun the camera rig and slip out of frame.
inline void stepFollowSpline(glm::vec3& eye, glm::vec3& velocity, const glm::vec3& goal, float dt,
    float horizon = 0.38f, float maxLag = 3.5f)
{
    if (dt <= 0.0f)
        return;
    constexpr CameraSpline<CubicCameraPath> curve{linearCameraTime, cubicCameraPath};
    const CubicCameraPath path{eye, eye + velocity * (horizon / 3.0f), goal, goal};
    const auto sample = curve.sample(path, dt / horizon);
    const float t = sample.weight;
    const float s = 1.0f - t;
    velocity = (3.0f / horizon) * ((path.startControl - path.start) * (s * s)
        + (path.endControl - path.startControl) * (2.0f * s * t)
        + (path.end - path.endControl) * (t * t));
    eye = sample.value;
    const glm::vec3 error = goal - eye;
    const float distance = glm::length(error);
    if (distance > maxLag)
    {
        const glm::vec3 toward = error / distance;
        eye += toward * (distance - maxLag);
        velocity -= toward * std::min(0.0f, glm::dot(velocity, toward));
    }
}

// Exact critically damped step when the target is fixed over the frame.
inline void stepCameraSpring(float& value, float& velocity, float target, float frequency, float dt)
{
    const float offset = value - target;
    const float pull = velocity + frequency * offset;
    const float decay = std::exp(-frequency * dt);
    value = target + (offset + pull * dt) * decay;
    velocity = (velocity - frequency * pull * dt) * decay;
}

struct OrbitCameraPath { glm::vec3 pivot, followEye, zoomEye; };
inline glm::vec3 orbitCameraPath(const OrbitCameraPath& path, float t)
{
    if (t <= 0.0f)
        return path.followEye;
    if (t >= 1.0f)
        return path.zoomEye;

    const glm::vec3 from = path.followEye - path.pivot;
    const glm::vec3 to = path.zoomEye - path.pivot;
    const float fromRadius = glm::length(glm::vec2{from.x, from.z});
    const float toRadius = glm::length(glm::vec2{to.x, to.z});
    const float endAngle = std::atan2(-to.z, to.x);
    const float startAngle = fromRadius > 1e-4f ? std::atan2(-from.z, from.x) : endAngle;
    const glm::vec3 up{0.0f, 1.0f, 0.0f};
    const glm::quat fromOrbit = glm::angleAxis(startAngle, up);
    const glm::quat toOrbit = toRadius > 1e-4f ? glm::angleAxis(endAngle, up) : fromOrbit;
    const glm::quat orbit = glm::normalize(glm::slerp(fromOrbit, toOrbit, t));
    const float radius = glm::mix(fromRadius, toRadius, t);

    // A shallow cubic lift keeps the transition outside the hull silhouette.
    const float lift = std::clamp(glm::distance(path.followEye, path.zoomEye) * 0.12f, 0.0f, 1.15f);
    const float oneMinus = 1.0f - t;
    const float y = from.y * oneMinus * oneMinus * oneMinus
        + 3.0f * (glm::mix(from.y, to.y, 1.0f / 3.0f) + lift) * oneMinus * oneMinus * t
        + 3.0f * (glm::mix(from.y, to.y, 2.0f / 3.0f) + lift) * oneMinus * t * t
        + to.y * t * t * t;
    return path.pivot + orbit * glm::vec3{radius, y, 0.0f};
}

struct OrientationCameraPath { glm::quat start, end; };
inline glm::quat orientationCameraPath(const OrientationCameraPath& path, float t)
{
    return glm::normalize(glm::slerp(path.start, path.end, t));
}

struct CameraPose
{
    glm::vec3 pivot{};
    glm::vec3 position{};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};

    glm::vec3 forward() const { return rotation * glm::vec3{0.0f, 0.0f, -1.0f}; }
    glm::vec3 up() const { return rotation * glm::vec3{0.0f, 1.0f, 0.0f}; }
};

inline glm::quat cameraOrientation(const glm::vec3& eye, const glm::vec3& look)
{
    return glm::quatLookAtRH(glm::normalize(look - eye), glm::vec3{0.0f, 1.0f, 0.0f});
}

// Rotates `lookDir` the least amount needed so `subject` stays within the given yaw/pitch offsets
// from the screen center. Used to keep the player (and a locked enemy) framed whatever the mouse,
// knockback or follow lag does. Angles are radians; yaw follows atan2(-x, -z) like the aim yaw.
inline glm::vec3 keepSubjectInFrame(const glm::vec3& eye, const glm::vec3& lookDir, const glm::vec3& subject,
    float maxYawOffset, float maxPitchOffset)
{
    const glm::vec3 toSubject = subject - eye;
    const float subjectDistance = glm::length(toSubject);
    const float lookLength = glm::length(lookDir);
    if (subjectDistance < 0.5f || lookLength < 1e-4f)
        return lookDir;
    const glm::vec3 look = lookDir / lookLength;
    const glm::vec3 seen = toSubject / subjectDistance;
    constexpr float kPi = 3.14159265358979323846f;
    const auto wrap = [](float a) { return std::remainder(a, 2.0f * kPi); };
    const float lookYaw = std::atan2(-look.x, -look.z);
    const float lookPitch = std::asin(std::clamp(look.y, -1.0f, 1.0f));
    const float seenYaw = std::atan2(-seen.x, -seen.z);
    const float seenPitch = std::asin(std::clamp(seen.y, -1.0f, 1.0f));
    const float yaw = seenYaw + std::clamp(wrap(lookYaw - seenYaw), -maxYawOffset, maxYawOffset);
    const float pitch = std::clamp(lookPitch, seenPitch - maxPitchOffset, seenPitch + maxPitchOffset);
    return glm::vec3{-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}

struct CameraShake
{
    float time{};
    float strength{};
    float fovKick{};

    void advance(float dt)
    {
        time += dt;
        stepCameraSpring(strength, strengthVelocity_, strengthEnvelope_, 42.0f, dt);
        stepCameraSpring(fovKick, lensVelocity_, lensEnvelope_, 39.0f, dt);
        strengthEnvelope_ *= std::exp(-17.0f * dt);
        lensEnvelope_ *= std::exp(-21.0f * dt);
    }

    void impulse(float amount, float lensKick)
    {
        strengthEnvelope_ = std::min(1.0f, strengthEnvelope_ + amount);
        lensEnvelope_ = std::max(lensEnvelope_, lensKick);
    }

    glm::vec2 sample() const
    {
        // Low, incommensurate frequencies give a weighty roll instead of a high-frequency buzz.
        return strength * glm::vec2{std::sin(19.0f * time) * 0.7f + std::sin(31.0f * time + 1.3f) * 0.3f,
            std::sin(23.0f * time + 0.72f) * 0.7f + std::sin(37.0f * time + 2.1f) * 0.3f};
    }

private:
    float strengthEnvelope_{};
    float lensEnvelope_{};
    float strengthVelocity_{};
    float lensVelocity_{};
};
} // namespace game
