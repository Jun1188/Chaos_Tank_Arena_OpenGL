#pragma once
// Single call site for the drum (barrel) explosion effect.
// Emits one FXKind::DrumExplosion; the look (particles, light, shake) is decided by render
// (see docs/proposals/drum-explosion-fx.md). Callers do not change.
#include "shared/RenderBridge.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace game::fx
{
inline void appendDrumExplosionFx(std::vector<shared::FXEvent>& out, const glm::vec3& center, float groundY,
    std::uint32_t drumId)
{
    // groundY is kept for callers; the render preset places its ground ring itself.
    (void)groundY;
    out.push_back({shared::FXKind::DrumExplosion, center, {0.0f, 1.0f, 0.0f}, 1.0f, drumId});
}
} // namespace game::fx
