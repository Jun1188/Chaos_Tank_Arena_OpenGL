#include "game/MapData.h"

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

const MapData& builtInMap()
{
    static const MapData map = [] {
        MapData m{};
        m.width = arena_map::mapWidth;
        m.depth = arena_map::mapDepth;
        m.player = arena_map::player;
        m.barricade = arena_map::barricade;
        m.walls.assign(arena_map::walls.begin(), arena_map::walls.end());
        m.ramps.assign(arena_map::ramps.begin(), arena_map::ramps.end());
        m.barrels.assign(arena_map::barrels.begin(), arena_map::barrels.end());
        m.laneMarks.assign(arena_map::laneMarks.begin(), arena_map::laneMarks.end());
        for (const auto& e : arena_map::enemies)
        {
            MapData::EnemyDef def{e.spawn, {}, e.type ? e.type : ""};
            for (std::size_t i = 0; i < e.patrolCount; ++i)
                def.patrol.push_back(arena_map::patrol[e.patrolStart + i]);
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
    if (!r.number(doc, "version", "map", 1.0f, 1.0f, version) || !r.number(doc, "width", "map", 16.0f, 256.0f, m.width)
        || !r.number(doc, "depth", "map", 16.0f, 256.0f, m.depth) || !r.number(doc, "cellSize", "map", 0.25f, 16.0f, cell))
        return false;
    r.halfWidth = m.width * 0.5f;
    r.halfDepth = m.depth * 0.5f;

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
                def.patrol.push_back(p);
            }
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
