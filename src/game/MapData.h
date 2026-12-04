#pragma once
// Runtime arena layout. Starts from the map compiled into the build (ArenaMap.generated.h) and can be
// replaced at runtime from assets/maps/arena.json (live editor `reload_map`).
#include "game/ArenaMap.h"
#include "game/MiniJson.h"

#include <string>
#include <vector>

namespace game
{
struct MapData
{
    struct EnemyDef
    {
        arena_map::Spawn spawn{};
        std::vector<arena_map::Point> patrol;
        std::string type{};
    };

    float width{96.0f};
    float depth{96.0f};
    arena_map::Spawn player{};
    arena_map::Box barricade{};
    std::vector<arena_map::Box> walls;
    std::vector<arena_map::Ramp> ramps;
    std::vector<arena_map::Point> barrels;
    std::vector<arena_map::Point> laneMarks;
    std::vector<EnemyDef> enemies;
    std::string source{"built-in"};
};

// Map compiled into the executable.
const MapData& builtInMap();
// Same validation as tools/Generate-ArenaMap.ps1. On failure returns false and leaves `out` unchanged.
bool parseMap(const json::Value& doc, MapData& out, std::string& error);
// Reads assets/maps/arena.json (relative to the working directory, the repository root).
bool loadMapFile(MapData& out, std::string& message);
} // namespace game
