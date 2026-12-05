#pragma once
// Fine dust motes drifting down around the player. They move in world time (scaled by the dash slow
// and the trickshot slow), so slow motion reads as motes hanging in the air, and at dash speed the
// field streams past the camera. main.cpp draws them as one-frame particle billboards.
#include <glm/glm.hpp>

#include <array>
#include <cmath>
#include <random>

namespace game
{
class AmbientDust
{
public:
    struct Mote
    {
        glm::vec3 position{0.0f};
        float fallSpeed{1.0f};
        float phase{0.0f};
        float size{0.08f};
    };
    static constexpr int kCount = 320;
    static constexpr float kHalfWidth = 22.0f; // box around the player (m)
    static constexpr float kHeight = 12.0f;

    void update(float worldDt, const glm::vec3& center)
    {
        if (!seeded_)
            seed(center);
        time_ += worldDt;
        for (Mote& mote : motes_)
        {
            mote.position.y -= mote.fallSpeed * worldDt;
            mote.position.x += std::sin(time_ * 0.7f + mote.phase) * 0.35f * worldDt;
            mote.position.z += std::cos(time_ * 0.53f + mote.phase * 1.3f) * 0.35f * worldDt;
            // Wrap inside the box that follows the player so the field never runs out.
            wrap(mote.position.x, center.x, kHalfWidth);
            wrap(mote.position.z, center.z, kHalfWidth);
            const float floor = center.y - 1.5f;
            if (mote.position.y < floor)
                mote.position.y += kHeight;
            else if (mote.position.y > floor + kHeight)
                mote.position.y -= kHeight;
        }
    }

    const std::array<Mote, kCount>& motes() const { return motes_; }

private:
    static void wrap(float& value, float center, float half)
    {
        if (value < center - half)
            value += 2.0f * half;
        else if (value > center + half)
            value -= 2.0f * half;
    }

    void seed(const glm::vec3& center)
    {
        std::mt19937 rng{20261205u};
        std::uniform_real_distribution<float> side(-kHalfWidth, kHalfWidth);
        std::uniform_real_distribution<float> up(-1.5f, kHeight - 1.5f);
        std::uniform_real_distribution<float> fall(0.9f, 2.0f);
        std::uniform_real_distribution<float> phase(0.0f, 6.2831853f);
        std::uniform_real_distribution<float> size(0.05f, 0.11f);
        for (Mote& mote : motes_)
            mote = {center + glm::vec3{side(rng), up(rng), side(rng)}, fall(rng), phase(rng), size(rng)};
        seeded_ = true;
    }

    std::array<Mote, kCount> motes_{};
    float time_{0.0f};
    bool seeded_{false};
};
} // namespace game
