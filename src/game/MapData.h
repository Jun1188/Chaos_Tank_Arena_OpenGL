#pragma once
// Runtime arena layout. Starts from the map compiled into the build (ArenaMap.generated.h) and can be
// replaced at runtime from assets/maps/arena.json (live editor `reload_map`).
#include "game/ArenaMap.h"
#include "game/MiniJson.h"

#include <glm/vec2.hpp>

#include <optional>
#include <string>
#include <vector>

namespace game
{
struct MapData
{
    // Optional smoothing of a patrol path (arena.json enemies[].patrolSpline).
    struct PatrolSpline
    {
        bool enabled{false};
        bool closed{true};   // true: loop back to the first waypoint, false: ping-pong along the path
        float tension{0.0f}; // 0 = Catmull-Rom, 1 = straight segments
        int samples{8};      // points per segment
    };

    struct EnemyDef
    {
        arena_map::Spawn spawn{};
        std::vector<arena_map::Point> patrol; // path the enemy follows (sampled spline when patrolSpline.enabled)
        std::string type{};
        std::vector<arena_map::Point> patrolControl; // waypoints as authored in arena.json
        PatrolSpline patrolSpline{};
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
    std::optional<glm::vec2> goal; // XZ flag position.
};

// Samples a cardinal (Catmull-Rom) spline through `control`. Closed paths wrap; open paths are returned
// forward then backward so cycling the list ping-pongs. Points are clamped to the arena bounds.
// tools/editor/src/MapPanel.cpp draws the same curve (keep the two in sync).
std::vector<arena_map::Point> samplePatrolSpline(const std::vector<arena_map::Point>& control,
    const MapData::PatrolSpline& spline, float halfWidth, float halfDepth);

// Map compiled into the executable.
const MapData& builtInMap();
// Same validation as tools/Generate-ArenaMap.ps1. On failure returns false and leaves `out` unchanged.
bool parseMap(const json::Value& doc, MapData& out, std::string& error);
// Reads assets/maps/arena.json (relative to the working directory, the repository root).
bool loadMapFile(MapData& out, std::string& message);
} // namespace game
