#pragma once

#include <array>
#include <cstddef>

namespace game::arena_map
{
struct Point { float x, z; };
struct Spawn { float x, z, degrees; };
struct Box { float x, z, width, depth, height; };
struct Ramp { float x, z, width, length, height; };
struct Enemy { Spawn spawn; std::size_t patrolStart, patrolCount; const char* type; };
}

#include "ArenaMap.generated.h"
