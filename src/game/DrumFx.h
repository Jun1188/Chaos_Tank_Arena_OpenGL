#pragma once
// Single call site for the drum (barrel) explosion effect.
//
// TEMPORARY: render has no dedicated drum preset yet, so this composes existing shared FX kinds
// for visual checks only. When render adds FXKind::DrumExplosion (docs/proposals/drum-explosion-fx.md),
// replace the body of appendDrumExplosionFx with the single line marked RENDER-API below and delete
// the temporary block. Callers do not change.
#include "shared/RenderBridge.h"

#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace game::fx
{
inline void appendDrumExplosionFx(std::vector<shared::FXEvent>& out, const glm::vec3& center, float groundY,
    std::uint32_t drumId)
{
    // RENDER-API: out.push_back({shared::FXKind::DrumExplosion, center, {0.0f, 1.0f, 0.0f}, 1.0f, drumId});

    // ---- temporary composite (remove when RENDER-API exists) ----
    // One light-emitting core blast, a low dust ring and radial sparks (sparks spawn no light,
    // so chain reactions stay inside the 16-slot dynamic light pool).
    out.push_back({shared::FXKind::Explosion, center + glm::vec3{0.0f, 0.35f, 0.0f}, {0.0f, 1.0f, 0.0f}, 2.2f, drumId});
    out.push_back({shared::FXKind::Landing, glm::vec3{center.x, groundY + 0.05f, center.z}, {0.0f, 1.0f, 0.0f}, 1.8f, drumId});
    constexpr int kSparks = 5;
    for (int i = 0; i < kSparks; ++i)
    {
        const float a = 6.2831853f * (static_cast<float>(i) + 0.37f * static_cast<float>(drumId % 7u)) / kSparks;
        const glm::vec3 dir = glm::normalize(glm::vec3{std::cos(a), 0.9f, std::sin(a)});
        out.push_back({shared::FXKind::Impact, center + dir * 0.45f, dir, 1.3f, drumId});
    }
    // ---- end temporary composite ----
}
} // namespace game::fx
