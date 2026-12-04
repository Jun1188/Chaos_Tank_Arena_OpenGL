#pragma once

#include <array>
#include <cstddef>

namespace game::arena_map
{
struct Point { float x, z; };
struct Goal { float x, z; };
struct Spawn { float x, z, degrees; };
struct Box { float x, z, width, depth, height; };
struct Ramp { float x, z, width, length, height; };
// Spline fields are optional in arena.json ("patrolSpline"); the defaults keep the raw waypoint loop.
struct Enemy
{
    Spawn spawn;
    std::size_t patrolStart, patrolCount;
    const char* type;
    bool splineEnabled{false};
    bool splineClosed{true};
    float splineTension{0.0f};
    int splineSamples{8};
};
}

#include "ArenaMap.generated.h"
