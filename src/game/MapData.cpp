#include "game/MapData.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace game
{
namespace
{
constexpr const char* kMapPath = "assets/maps/arena.json";

struct Reader
{
    std::string& error;
    float halfWidth{0.0f};
    float halfDepth{0.0f};

    bool number(const json::Value& obj, const char* key, const std::string& label, float lo, float hi, float& out)
    {
        const json::Value* v = obj.find(key);
        if (!v || !v->isNumber() || !std::isfinite(v->n) || v->n < lo || v->n > hi)
        {
            error = std::format("{}.{} must be a number between {} and {}", label, key, lo, hi);
            return false;
        }
        out = static_cast<float>(v->n);
        return true;
    }
    bool point(const json::Value& obj, const std::string& label, float padX, float padZ, arena_map::Point& out)
    {
        return number(obj, "x", label, -halfWidth + padX, halfWidth - padX, out.x)
            && number(obj, "z", label, -halfDepth + padZ, halfDepth - padZ, out.z);
    }
    bool box(const json::Value& obj, const std::string& label, const char* depthKey, float& x, float& z,
        float& w, float& d, float& h)
    {
        if (!number(obj, "width", label, 0.25f, halfWidth * 2.0f, w)
            || !number(obj, depthKey, label, 0.25f, halfDepth * 2.0f, d)
            || !number(obj, "height", label, 0.1f, 24.0f, h))
            return false;
        arena_map::Point p{};
        if (!point(obj, label, w * 0.5f, d * 0.5f, p))
            return false;
        x = p.x;
        z = p.z;
        return true;
    }
    bool spawn(const json::Value& obj, const std::string& label, arena_map::Spawn& out)
    {
        arena_map::Point p{};
        if (!point(obj, label, 1.6f, 1.6f, p) || !number(obj, "yaw", label, -360.0f, 360.0f, out.degrees))
            return false;
        out.x = p.x;
        out.z = p.z;
        return true;
    }
};

// enemies[i].patrolSpline: { "enabled": bool, "closed": bool, "tension": 0..1, "samples": 2..32 }, all optional.
bool readPatrolSpline(const json::Value& enemy, const std::string& label, MapData::PatrolSpline& out, std::string& error)
{
    const json::Value* spec = enemy.find("patrolSpline");
    if (!spec || spec->isNull())
        return true;
    if (!spec->isObject())
    {
        error = std::format("{}.patrolSpline must be an object", label);
        return false;
    }
    for (const char* key : {"enabled", "closed"})
        if (const json::Value* v = spec->find(key); v && !v->isBool())
        {
            error = std::format("{}.patrolSpline.{} must be true or false", label, key);
            return false;
        }
    out.enabled = spec->flag("enabled", out.enabled);
    out.closed = spec->flag("closed", out.closed);
    if (const json::Value* v = spec->find("tension"))
    {
        if (!v->isNumber() || !std::isfinite(v->n) || v->n < 0.0 || v->n > 1.0)
        {
            error = std::format("{}.patrolSpline.tension must be a number between 0 and 1", label);
            return false;
        }
        out.tension = static_cast<float>(v->n);
    }
    if (const json::Value* v = spec->find("samples"))
    {
        if (!v->isNumber() || v->n < 2.0 || v->n > 32.0 || v->n != std::floor(v->n))
        {
            error = std::format("{}.patrolSpline.samples must be an integer between 2 and 32", label);
            return false;
        }
        out.samples = static_cast<int>(v->n);
    }
    return true;
}

const json::Value* array(const json::Value& doc, const char* key, std::string& error, bool required = true)
{
    const json::Value* v = doc.find(key);
    if (v && v->isArray())
        return v;
    if (required || v)
        error = std::format("'{}' must be an array", key);
    return nullptr;
}
} // namespace

std::vector<arena_map::Point> samplePatrolSpline(const std::vector<arena_map::Point>& control,
    const MapData::PatrolSpline& spline, float halfWidth, float halfDepth)
{
    const std::size_t n = control.size();
    if (!spline.enabled || n < 2)
        return control;
    const int samples = std::clamp(spline.samples, 2, 32);
    const float scale = (1.0f - std::clamp(spline.tension, 0.0f, 1.0f)) * 0.5f;
    const auto at = [&](std::ptrdiff_t i) -> arena_map::Point {
        const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(n);
        if (spline.closed)
            return control[static_cast<std::size_t>(((i % count) + count) % count)];
        return control[static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(i, 0, count - 1))];
    };
    std::vector<arena_map::Point> out;
    const std::size_t segments = spline.closed ? n : n - 1;
    for (std::size_t s = 0; s < segments; ++s)
    {
        const std::ptrdiff_t i = static_cast<std::ptrdiff_t>(s);
        const arena_map::Point p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
        const float m1x = (p2.x - p0.x) * scale, m1z = (p2.z - p0.z) * scale;
        const float m2x = (p3.x - p1.x) * scale, m2z = (p3.z - p1.z) * scale;
        for (int k = 0; k < samples; ++k)
        {
            const float t = static_cast<float>(k) / static_cast<float>(samples);
            const float t2 = t * t, t3 = t2 * t;
            const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f, h10 = t3 - 2.0f * t2 + t;
            const float h01 = -2.0f * t3 + 3.0f * t2, h11 = t3 - t2;
            out.push_back({h00 * p1.x + h10 * m1x + h01 * p2.x + h11 * m2x,
                h00 * p1.z + h10 * m1z + h01 * p2.z + h11 * m2z});
        }
    }
    if (!spline.closed)
    {
        out.push_back(control.back());
        // Walk back without repeating the end points so the cyclic patrol index ping-pongs.
        for (std::size_t k = out.size() - 2; k >= 1; --k)
            out.push_back(out[k]);
    }
    for (arena_map::Point& p : out)
    {
        p.x = std::clamp(p.x, -halfWidth, halfWidth);
        p.z = std::clamp(p.z, -halfDepth, halfDepth);
    }
    return out;
}

const MapData& builtInMap()
{
    static const MapData map = [] {
        MapData m{};
        m.width = arena_map::mapWidth;
        m.depth = arena_map::mapDepth;
        m.player = arena_map::player;
        if (arena_map::kHasGoal)
            m.goal = glm::vec2{arena_map::goal.x, arena_map::goal.z};
        m.barricade = arena_map::barricade;
        m.walls.assign(arena_map::walls.begin(), arena_map::walls.end());
        m.ramps.assign(arena_map::ramps.begin(), arena_map::ramps.end());
        m.barrels.assign(arena_map::barrels.begin(), arena_map::barrels.end());
        m.laneMarks.assign(arena_map::laneMarks.begin(), arena_map::laneMarks.end());
        for (const auto& e : arena_map::enemies)
        {
            MapData::EnemyDef def{e.spawn, {}, e.type ? e.type : ""};
            for (std::size_t i = 0; i < e.patrolCount; ++i)
                def.patrolControl.push_back(arena_map::patrol[e.patrolStart + i]);
            def.patrolSpline = {e.splineEnabled, e.splineClosed, e.splineTension, e.splineSamples};
            def.patrol = samplePatrolSpline(def.patrolControl, def.patrolSpline, m.width * 0.5f, m.depth * 0.5f);
            m.enemies.push_back(std::move(def));
        }
        return m;
    }();
    return map;
}

bool parseMap(const json::Value& doc, MapData& out, std::string& error)
{
    MapData m{};
    Reader r{error};
    float version = 0.0f, cell = 0.0f;
    if (!doc.isObject())
    {
        error = "map root must be an object";
        return false;
    }
    if (!r.number(doc, "version", "map", 1.0f, 1.0f, version) || !r.number(doc, "width", "map", 16.0f, 320.0f, m.width)
        || !r.number(doc, "depth", "map", 16.0f, 320.0f, m.depth) || !r.number(doc, "cellSize", "map", 0.25f, 16.0f, cell))
        return false;
    r.halfWidth = m.width * 0.5f;
    r.halfDepth = m.depth * 0.5f;

    if (const json::Value* goal = doc.find("goal"))
    {
        if (!goal->isObject())
        {
            error = "goal must be an object";
            return false;
        }
        arena_map::Point point{};
        if (!r.point(*goal, "goal", 0.0f, 0.0f, point))
            return false;
        m.goal = glm::vec2{point.x, point.z};
    }

    const json::Value* player = doc.find("player");
    const json::Value* cover = doc.find("barricade");
    if (!player || !cover)
    {
        error = "map needs 'player' and 'barricade'";
        return false;
    }
    if (!r.spawn(*player, "player", m.player))
        return false;
    auto& b = m.barricade;
    if (!r.box(*cover, "barricade", "depth", b.x, b.z, b.width, b.depth, b.height))
        return false;

    const json::Value* walls = array(doc, "walls", error);
    const json::Value* ramps = array(doc, "ramps", error);
    const json::Value* barrels = array(doc, "barrels", error);
    const json::Value* enemies = array(doc, "enemies", error);
    if (!walls || !ramps || !barrels || !enemies)
        return false;
    for (std::size_t i = 0; i < walls->arr.size(); ++i)
    {
        arena_map::Box wbox{};
        if (!r.box(walls->arr[i], std::format("walls[{}]", i), "depth", wbox.x, wbox.z, wbox.width, wbox.depth, wbox.height))
            return false;
        m.walls.push_back(wbox);
    }
    for (std::size_t i = 0; i < ramps->arr.size(); ++i)
    {
        arena_map::Ramp ramp{};
        if (!r.box(ramps->arr[i], std::format("ramps[{}]", i), "length", ramp.x, ramp.z, ramp.width, ramp.length, ramp.height))
            return false;
        m.ramps.push_back(ramp);
    }
    for (std::size_t i = 0; i < barrels->arr.size(); ++i)
    {
        arena_map::Point p{};
        if (!r.point(barrels->arr[i], std::format("barrels[{}]", i), 0.62f, 0.62f, p))
            return false;
        m.barrels.push_back(p);
    }
    if (const json::Value* marks = doc.find("laneMarks"))
    {
        if (!marks->isArray())
        {
            error = "'laneMarks' must be an array";
            return false;
        }
        for (std::size_t i = 0; i < marks->arr.size(); ++i)
        {
            arena_map::Point p{};
            if (!r.point(marks->arr[i], std::format("laneMarks[{}]", i), 0.0f, 0.0f, p))
                return false;
            m.laneMarks.push_back(p);
        }
    }
    for (std::size_t i = 0; i < enemies->arr.size(); ++i)
    {
        const json::Value& e = enemies->arr[i];
        MapData::EnemyDef def{};
        if (!r.spawn(e, std::format("enemies[{}]", i), def.spawn))
            return false;
        if (const json::Value* typeVal = e.find("type"))
        {
            if (!typeVal->isString())
            {
                error = std::format("enemies[{}].type must be a string", i);
                return false;
            }
            if (!typeVal->s.empty() && typeVal->s != "red" && typeVal->s != "heavy" && typeVal->s != "hover")
            {
                error = std::format("enemies[{}].type must be 'red', 'heavy', or 'hover'", i);
                return false;
            }
            def.type = typeVal->s;
        }
        if (const json::Value* patrol = e.find("patrol"); patrol && patrol->isArray())
            for (std::size_t k = 0; k < patrol->arr.size(); ++k)
            {
                arena_map::Point p{};
                if (!r.point(patrol->arr[k], std::format("enemies[{}].patrol[{}]", i, k), 0.0f, 0.0f, p))
                    return false;
                def.patrolControl.push_back(p);
            }
        if (!readPatrolSpline(e, std::format("enemies[{}]", i), def.patrolSpline, error))
            return false;
        def.patrol = samplePatrolSpline(def.patrolControl, def.patrolSpline, r.halfWidth, r.halfDepth);
        m.enemies.push_back(std::move(def));
    }
    if (m.enemies.empty())
    {
        error = "the map must contain at least one enemy";
        return false;
    }
    out = std::move(m);
    return true;
}

bool loadMapFile(MapData& out, std::string& message)
{
    std::ifstream in(std::filesystem::path(kMapPath), std::ios::binary);
    if (!in)
    {
        message = std::format("reload_map: {} not found", kMapPath);
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    json::Value doc;
    if (!json::parse(ss.str(), doc))
    {
        message = "reload_map: JSON parse error";
        return false;
    }
    MapData parsed{};
    std::string error;
    if (!parseMap(doc, parsed, error))
    {
        message = "reload_map: " + error;
        return false;
    }
    parsed.source = kMapPath;
    out = std::move(parsed);
    message = std::format("reload_map: loaded {} ({} walls, {} ramps, {} barrels, {} enemies)", kMapPath,
        out.walls.size(), out.ramps.size(), out.barrels.size(), out.enemies.size());
    return true;
}
} // namespace game
