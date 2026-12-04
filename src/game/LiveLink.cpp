// Game side of the live editor protocol: tuning.json in, commands.json in, telemetry.json out.
// The game project is compiled without /utf-8, so narrow literals would be stored in the ANSI code page
// (CP949 here) and reach the editor as broken Korean. Force UTF-8 literals for this file; strings coming
// from other translation units are converted by ensureUtf8() before they are written to telemetry.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma execution_character_set("utf-8")
#endif
#include "game/LiveLink.h"

#include "game/ArenaScene.h"
#include "game/EnemyBt.h"
#include "game/LiveTuning.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <system_error>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace game
{
namespace
{
constexpr double kPollInterval = 0.25;
constexpr std::size_t kFrameWindow = 240;

bool readFile(const std::filesystem::path& path, std::string& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool writeAtomic(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << text;
        if (!out)
            return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool isValidUtf8(const std::string& s)
{
    std::size_t i = 0;
    while (i < s.size())
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t extra = 0;
        if (c < 0x80)
            extra = 0;
        else if (c >= 0xC2 && c <= 0xDF)
            extra = 1;
        else if (c >= 0xE0 && c <= 0xEF)
            extra = 2;
        else if (c >= 0xF0 && c <= 0xF4)
            extra = 3;
        else
            return false;
        if (extra > 0 && i + extra >= s.size())
            return false;
        for (std::size_t k = 1; k <= extra; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80)
                return false;
        i += extra + 1;
    }
    return true;
}

// Converts ANSI code page text (literals from files compiled without /utf-8) to UTF-8. Valid UTF-8 is kept.
std::string ensureUtf8(const std::string& s)
{
    if (isValidUtf8(s))
        return s;
    const int wlen = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (wlen <= 0)
        return s;
    std::wstring w(static_cast<std::size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), w.data(), wlen);
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return s;
    std::string out(static_cast<std::size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, out.data(), len, nullptr, nullptr);
    return out;
}

// Posts WM_CLOSE to this process's visible top-level windows (the GLFW game window). GLFW turns it into
// glfwWindowShouldClose, so the main loop ends and shuts down normally.
BOOL CALLBACK closeOwnWindow(HWND hwnd, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr)
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    return TRUE;
}

// Curves whose progress the game can replace with an editor spline (see LiveTuning.h easeOr()).
EaseSpline* easeSplineFor(const std::string& name)
{
    LiveTuning& t = liveTuning();
    if (name == "flip.align")
        return &t.flip.alignEase;
    if (name == "flip.settle")
        return &t.flip.settleEase;
    return nullptr;
}

// spec: { "mode": "catmull" | "monotone", "points": [[u, y], ...] }. Anything else clears the spline.
void applySpline(EaseSpline& spline, const json::Value& spec)
{
    spline.clear();
    const json::Value* points = spec.isObject() ? spec.find("points") : nullptr;
    if (!points || !points->isArray() || points->arr.empty())
        return;
    std::vector<std::pair<float, float>> keys;
    for (const json::Value& p : points->arr)
    {
        if (!p.isArray() || p.arr.size() < 2 || !p.arr[0].isNumber() || !p.arr[1].isNumber())
            continue;
        const float x = static_cast<float>(p.arr[0].n);
        const float y = static_cast<float>(p.arr[1].n);
        if (!std::isfinite(x) || !std::isfinite(y) || x <= 0.0005f || x >= 0.9995f)
            continue; // endpoints are pinned below
        keys.emplace_back(x, std::clamp(y, -1.0f, 2.0f));
    }
    std::sort(keys.begin(), keys.end());
    spline.xs[0] = 0.0f;
    spline.ys[0] = 0.0f;
    int n = 1;
    for (const auto& [x, y] : keys)
    {
        if (n >= EaseSpline::kMaxPoints - 1)
            break;
        if (x - spline.xs[n - 1] < 0.001f)
            continue;
        spline.xs[n] = x;
        spline.ys[n] = y;
        ++n;
    }
    spline.xs[n] = 1.0f;
    spline.ys[n] = 1.0f;
    spline.count = n + 1;
    spline.monotone = spec.str("mode") == "monotone";
}

bool changed(const std::filesystem::path& path, std::filesystem::file_time_type& last)
{
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(path, ec);
    if (ec || t == last)
        return false;
    last = t;
    return true;
}

const char* modeName(EnemyAiMode mode)
{
    switch (mode)
    {
    case EnemyAiMode::Recovery: return "Recovery";
    case EnemyAiMode::HazardShot: return "HazardShot";
    case EnemyAiMode::RangedCombat: return "RangedCombat";
    case EnemyAiMode::Chase: return "Chase";
    case EnemyAiMode::Patrol: return "Patrol";
    }
    return "Unknown";
}

const char* modeNode(EnemyAiMode mode)
{
    switch (mode)
    {
    case EnemyAiMode::Recovery: return "recover";
    case EnemyAiMode::HazardShot: return "attack/hazard_shot";
    case EnemyAiMode::RangedCombat: return "attack/strafe_and_fire";
    case EnemyAiMode::Chase: return "attack/chase";
    case EnemyAiMode::Patrol: return "patrol";
    }
    return "";
}

json::Value tankEntry(const TankEntity& tank, const char* kind)
{
    json::Value e = json::Value::object();
    e["id"] = static_cast<double>(tank.id());
    e["kind"] = kind;
    const glm::vec3 p = tank.interpolatedPosition(1.0f);
    json::Value pos = json::Value::array();
    pos.push(p.x);
    pos.push(p.y);
    pos.push(p.z);
    e["pos"] = std::move(pos);
    e["hp"] = tank.hp();
    e["alive"] = tank.alive();
    const float upY = tank.evaluatePose().bodyOBB.axes[1].y;
    const char* state = !tank.alive() ? "dead"
        : upY <= liveTuning().flip.lockUpY ? "flipped"
        : tank.isAirborne() ? "air"
        : upY < 0.88f ? "recovering"
        : "ground";
    e["state"] = state;
    return e;
}

json::Value curve(const char* name, const char* kind, float duration, float rate, float maxRate)
{
    json::Value c = json::Value::object();
    c["name"] = name;
    c["kind"] = kind;
    c["duration"] = duration;
    c["rate"] = rate;
    c["max_rate"] = maxRate;
    const EaseSpline* spline = easeSplineFor(name);
    c["spline_supported"] = spline != nullptr;
    if (spline && spline->active())
    {
        json::Value spec = json::Value::object();
        spec["mode"] = spline->monotone ? "monotone" : "catmull";
        json::Value points = json::Value::array();
        for (int i = 0; i < spline->count; ++i)
        {
            json::Value p = json::Value::array();
            p.push(spline->xs[static_cast<std::size_t>(i)]);
            p.push(spline->ys[static_cast<std::size_t>(i)]);
            points.push(std::move(p));
        }
        spec["points"] = std::move(points);
        c["spline"] = std::move(spec);
    }
    return c;
}
} // namespace

LiveLink::LiveLink()
{
    LiveTuning& t = liveTuning();
    add("camera.radius", "Camera", t.camera.radius, 6.0f, 20.0f, "정지 시 궤도 반경");
    add("camera.radius_spread", "Camera", t.camera.radiusSpread, 0.0f, 4.0f, "최고 속도에서 추가 반경");
    add("camera.pivot_height", "Camera", t.camera.pivotHeight, 0.5f, 5.0f, "궤도 피벗 높이");
    add("camera.max_eye_height", "Camera", t.camera.maxEyeHeight, 3.0f, 12.0f, "기본 눈 최대 높이(외벽 8m)");
    add("camera.side_offset", "Camera", t.camera.sideOffset, -2.0f, 2.0f, "오른쪽 어깨 오프셋");
    add("camera.angle_follow_rate", "Camera", t.camera.angleFollowRate, 1.0f, 30.0f, "조준각 추종 k (1-exp(-k dt))");
    add("camera.yaw_rate_deg", "Camera", t.camera.yawRateDeg, 30.0f, 720.0f, "카메라 yaw 최대 각속도");
    add("camera.pitch_rate_deg", "Camera", t.camera.pitchRateDeg, 30.0f, 360.0f, "카메라 pitch 최대 각속도");
    add("camera.air_blend_rate", "Camera", t.camera.airBlendRate, 0.5f, 12.0f, "공중 높이 보간 k");
    add("camera.arm_return_rate", "Camera", t.camera.armReturnRate, 0.5f, 12.0f, "장애물 해소 후 암 복귀 k");
    add("camera.zoom_arm_return_rate", "Camera", t.camera.zoomArmReturnRate, 0.5f, 20.0f, "줌 중 암 복귀 k");
    add("flip.align.duration", "Flip", t.flip.alignDuration, 0.2f, 2.0f, "R 차체 정렬 시간(게임 초)");
    add("flip.settle.duration", "Flip", t.flip.settleDuration, 0.2f, 2.0f, "착지 자동 복원 시간");
    add("flip.max_spin", "Flip", t.flip.maxSpin, 2.0f, 26.0f, "회전 예산 rad/s");
    add("flip.lock_up_y", "Flip", t.flip.lockUpY, 0.0f, 0.9f, "구동 잠금 up.y 이하");
    add("flip.unlock_up_y", "Flip", t.flip.unlockUpY, 0.1f, 1.0f, "구동 해제 up.y 이상");
    add("flip.descent.rate", "Flip", t.flip.descentRate, 0.5f, 12.0f, "하강 중 세움 보정 k");
    add("flip.descent.damping", "Flip", t.flip.descentDamping, 0.0f, 12.0f, "하강 중 회전 감쇠");
    add("flip.descent.max_rate", "Flip", t.flip.descentMaxRate, 0.5f, 8.0f, "하강 보정 rad/s");
    add("motion.boost_in_rate", "Motion", t.motion.boostInRate, 1.0f, 20.0f, "부스트 진입 k");
    add("motion.boost_out_rate", "Motion", t.motion.boostOutRate, 1.0f, 20.0f, "부스트 해제 k");
    add("motion.pitch_rate", "Motion", t.motion.pitchRate, 1.0f, 20.0f, "지상 pitch 추종 k");
    add("motion.hull_follow_rate", "Motion", t.motion.hullFollowRate, 1.0f, 20.0f, "지상 차체 자세 추종 k");
    add("sim.time_scale", "Sim", t.sim.editorTimeScale, 0.05f, 2.0f, "에디터 시간 배율");
    frameMs_.assign(kFrameWindow, 0.0f);
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    enabled_ = !ec;

    // Ignore a commands.json left over from an earlier run (for example the quit_game that closed the
    // previous instance before the editor rebuilt it). Only commands with a larger seq are executed.
    std::string text;
    json::Value doc;
    if (enabled_ && readFile(dir_ / "commands.json", text) && json::parse(text, doc))
    {
        commandSeq_ = static_cast<long long>(doc.num("seq", -1.0));
        changed(dir_ / "commands.json", commandsTime_);
    }
}

void LiveLink::add(const char* name, const char* group, float& v, float lo, float hi, const char* desc)
{
    params_.push_back({name, group, &v, v, lo, hi, desc});
}

void LiveLink::recordFrame(float frameMs, int physicsTicks, float timeScale)
{
    frameMs_[frameHead_] = frameMs;
    frameHead_ = (frameHead_ + 1) % frameMs_.size();
    lastTicks_ = physicsTicks;
    lastScale_ = timeScale;
}

LiveFrameStats LiveLink::stats() const
{
    std::vector<float> v;
    v.reserve(frameMs_.size());
    for (float f : frameMs_)
        if (f > 0.0f)
            v.push_back(f);
    LiveFrameStats s{};
    s.physicsTicks = lastTicks_;
    s.timeScale = lastScale_;
    if (v.empty())
        return s;
    double sum = 0.0;
    for (float f : v)
        sum += f;
    s.avgMs = static_cast<float>(sum / v.size());
    s.fps = s.avgMs > 0.0f ? 1000.0f / s.avgMs : 0.0f;
    std::sort(v.begin(), v.end());
    s.p95Ms = v[std::min(v.size() - 1, static_cast<std::size_t>(v.size() * 0.95))];
    s.maxMs = v.back();
    return s;
}

bool LiveLink::poll(double now)
{
    if (!enabled_ || now < nextPoll_)
        return false;
    nextPoll_ = now + kPollInterval;
    if (changed(dir_ / "tuning.json", tuningTime_))
        readTuning();
    if (changed(dir_ / "commands.json", commandsTime_))
        readCommands();
    return true;
}

void LiveLink::readTuning()
{
    std::string text;
    json::Value doc;
    if (!readFile(dir_ / "tuning.json", text) || !json::parse(text, doc))
        return; // keep previous values; retried on the next change
    const long long seq = static_cast<long long>(doc.num("seq", 0));
    if (seq <= tuningSeq_)
        return;
    tuningSeq_ = seq;
    if (const json::Value* curves = doc.find("curves"); curves && curves->isObject())
        for (const auto& [name, spec] : curves->obj)
            if (EaseSpline* spline = easeSplineFor(name))
                applySpline(*spline, spec);
    const json::Value* params = doc.find("params");
    if (!params || !params->isObject())
        return;
    for (const auto& [name, value] : params->obj)
    {
        if (!value.isNumber())
            continue;
        auto it = std::find_if(params_.begin(), params_.end(), [&](const Param& p) { return p.name == name; });
        if (it == params_.end())
        {
            log("unknown param: " + name);
            continue;
        }
        *it->value = std::clamp(static_cast<float>(value.n), it->min, it->max);
    }
}

void LiveLink::readCommands()
{
    std::string text;
    json::Value doc;
    if (!readFile(dir_ / "commands.json", text) || !json::parse(text, doc))
        return;
    const long long seq = static_cast<long long>(doc.num("seq", 0));
    if (seq <= commandSeq_)
        return;
    commandSeq_ = seq;
    const json::Value* list = doc.find("commands");
    if (!list || !list->isArray())
        return;
    for (const json::Value& c : list->arr)
    {
        const std::string op = c.str("op");
        if (op == "reset_params")
            resetParams();
        else if (op == "quit_game")
        {
            log("quit_game: closing the game window");
            EnumWindows(closeOwnWindow, 0);
        }
        else
            pending_.push_back(c);
    }
}

std::vector<json::Value> LiveLink::takeCommands()
{
    std::vector<json::Value> out;
    out.swap(pending_);
    return out;
}

void LiveLink::resetParams()
{
    for (Param& p : params_)
        *p.value = p.def;
    liveTuning().flip.alignEase.clear();
    liveTuning().flip.settleEase.clear();
    log("params reset");
}

bool LiveLink::applySceneCommand(ArenaScene& scene, const json::Value& command)
{
    const std::string op = command.str("op");
    const auto readPos = [&command]() {
        glm::vec3 pos{0.0f};
        if (const json::Value* arr = command.find("pos"); arr && arr->isArray())
            for (std::size_t i = 0; i < 3 && i < arr->arr.size(); ++i)
                if (arr->arr[i].isNumber())
                    pos[static_cast<int>(i)] = static_cast<float>(arr->arr[i].n);
        return pos;
    };
    const auto readId = [&command]() {
        const double id = command.num("id", -1.0);
        return id < 0.0 ? kInvalidEntityId : static_cast<EntityId>(id);
    };

    std::string message;
    if (op == "select_entity")
        scene.editorSelect(readId(), message);
    else if (op == "move_entity")
        scene.editorMove(readId(), readPos(), message);
    else if (op == "remove_entity")
        scene.editorRemove(readId(), message);
    else if (op == "reload_map")
        scene.reloadMap(message);
    else if (op == "reload_bt")
        bt::reloadEnemyTree(message);
    else if (op == "spawn_entity")
    {
        EntityId id = kInvalidEntityId;
        scene.editorSpawn(command.str("kind"), readPos(), id, message);
    }
    else
        return false;
    log(message);
    return true;
}

void LiveLink::log(std::string line)
{
    if (logs_.size() >= 20)
        logs_.erase(logs_.begin());
    logs_.push_back(ensureUtf8(line));
}

void LiveLink::publish(double now, const ArenaScene& scene, const json::Value& render, const json::Value& gpuMs,
    const json::Value& counters)
{
    if (!enabled_)
        return;
    const LiveFrameStats s = stats();
    json::Value doc = json::Value::object();
    doc["protocol"] = 1;
    doc["game"] = "ChaosTankArena";
    doc["seq"] = static_cast<double>(++telemetrySeq_);
    doc["time_sec"] = now;

    json::Value frame = json::Value::object();
    frame["fps"] = s.fps;
    frame["avg_ms"] = s.avgMs;
    frame["p95_ms"] = s.p95Ms;
    frame["max_ms"] = s.maxMs;
    frame["physics_ticks"] = s.physicsTicks;
    frame["time_scale"] = s.timeScale;
    doc["frame"] = std::move(frame);
    doc["gpu_ms"] = gpuMs;
    doc["counters"] = counters;
    doc["render"] = render;

    json::Value defs = json::Value::array();
    for (const Param& p : params_)
    {
        json::Value d = json::Value::object();
        d["name"] = p.name;
        d["group"] = p.group;
        d["value"] = *p.value;
        d["default"] = p.def;
        d["min"] = p.min;
        d["max"] = p.max;
        d["desc"] = ensureUtf8(p.desc);
        defs.push(std::move(d));
    }
    doc["param_defs"] = std::move(defs);

    const LiveTuning& t = liveTuning();
    json::Value curves = json::Value::array();
    curves.push(curve("flip.align", "smoothstep", t.flip.alignDuration, 0.0f, t.flip.maxSpin));
    curves.push(curve("flip.settle", "smoothstep", t.flip.settleDuration, 0.0f, t.flip.maxSpin));
    curves.push(curve("camera.angle_follow", "exp_decay", 1.0f, t.camera.angleFollowRate, t.camera.yawRateDeg));
    curves.push(curve("camera.arm_return", "exp_decay", 2.0f, t.camera.armReturnRate, 0.0f));
    curves.push(curve("motion.boost_in", "exp_decay", 1.0f, t.motion.boostInRate, 0.0f));
    doc["curves"] = std::move(curves);

    json::Value entities = json::Value::array();
    json::Value ai = json::Value::array();
    entities.push(tankEntry(scene.player(), "player"));
    for (const EnemyEntity& enemy : scene.enemies())
    {
        entities.push(tankEntry(enemy.tank, "enemy"));
        json::Value a = json::Value::object();
        a["id"] = static_cast<double>(enemy.id);
        a["mode"] = modeName(enemy.lastMode);
        a["node"] = enemy.lastNodePath.empty() ? std::string(modeNode(enemy.lastMode)) : enemy.lastNodePath;
        ai.push(std::move(a));
    }
    for (const ArenaScene::EditorPropInfo& prop : scene.editorProps())
    {
        json::Value e = json::Value::object();
        e["id"] = static_cast<double>(prop.id);
        e["kind"] = prop.kind;
        json::Value pos = json::Value::array();
        pos.push(prop.pos.x);
        pos.push(prop.pos.y);
        pos.push(prop.pos.z);
        e["pos"] = std::move(pos);
        e["hp"] = prop.alive ? 1 : 0;
        e["alive"] = prop.alive;
        e["state"] = prop.state;
        entities.push(std::move(e));
    }
    doc["entities"] = std::move(entities);
    doc["selected"] = static_cast<double>(scene.editorSelectedId());
    doc["ai"] = std::move(ai);

    json::Value logs = json::Value::array();
    for (const std::string& l : logs_)
        logs.push(l);
    doc["log"] = std::move(logs);

    writeAtomic(dir_ / "telemetry.json", json::dump(doc, 1));
}
} // namespace game
