// 맵 편집 패널: assets/maps/arena.json XZ 평면도(-Z 상단), 줌/팬, 선택/드래그 이동, 속성 편집, 순찰 경로 스플라인, 텔레메트리 오버레이
#include "LiveClient.h"
#include "Panels.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr const char* kMapPathStr = "assets/maps/arena.json";
constexpr float kPi = 3.14159265f;

struct Selection
{
    std::string section;
    int index{-1}; // -1이면 단일 객체(player, barricade), 0 이상이면 배열 원소
    int waypoint{-1}; // enemies 선택 시 patrol 웨이포인트 인덱스(-1이면 적 본체)

    bool valid() const { return !section.empty(); }
    void clear()
    {
        section.clear();
        index = -1;
        waypoint = -1;
    }
    bool equals(std::string_view sec, int idx) const
    {
        return section == sec && index == idx;
    }
};

struct MapState
{
    bool initialized{false};
    bool hasDoc{false};
    bool dirty{false};
    bool viewFitted{false};
    game::json::Value doc{game::json::Value::object()};

    float panX{0.0f};
    float panZ{0.0f};
    float zoom{5.0f};
    bool isPanning{false};

    Selection selected;
    bool isDragging{false};
    float dragOffsetX{0.0f};
    float dragOffsetZ{0.0f};

    std::string statusMsg;
    bool statusError{false};
};

MapState gState;

game::json::Value* findMut(game::json::Value& obj, std::string_view key)
{
    if (!obj.isObject())
        return nullptr;
    for (auto& [k, v] : obj.obj)
    {
        if (k == key)
            return &v;
    }
    return nullptr;
}

double round2(double v)
{
    return std::round(v * 100.0) / 100.0;
}

game::json::Value* resolveSelection(game::json::Value& doc, const Selection& sel)
{
    if (!sel.valid() || !doc.isObject())
        return nullptr;
    game::json::Value* sec = findMut(doc, sel.section);
    if (!sec)
        return nullptr;
    if (sel.index < 0)
        return sec->isObject() ? sec : nullptr;
    if (!sec->isArray())
        return nullptr;
    const size_t idx = static_cast<size_t>(sel.index);
    if (idx >= sec->arr.size() || !sec->arr[idx].isObject())
        return nullptr;
    if (sel.waypoint < 0)
        return &sec->arr[idx];
    game::json::Value* patrol = findMut(sec->arr[idx], "patrol");
    if (!patrol || !patrol->isArray() || static_cast<size_t>(sel.waypoint) >= patrol->arr.size())
        return nullptr;
    game::json::Value& wp = patrol->arr[static_cast<size_t>(sel.waypoint)];
    return wp.isObject() ? &wp : nullptr;
}

// ---- Patrol path splines -------------------------------------------------------------------------------
// arena.json enemies[i].patrolSpline (optional): { "enabled", "closed", "tension", "samples" }.
// Mirrors game::samplePatrolSpline (src/game/MapData.cpp): cardinal spline, tangent (1 - tension) / 2.
struct PatrolSplineSettings
{
    bool enabled{false};
    bool closed{true};
    float tension{0.0f};
    int samples{8};
};

PatrolSplineSettings readPatrolSpline(const game::json::Value& enemy)
{
    PatrolSplineSettings s;
    if (const auto* spec = enemy.find("patrolSpline"); spec && spec->isObject())
    {
        s.enabled = spec->flag("enabled", s.enabled);
        s.closed = spec->flag("closed", s.closed);
        s.tension = std::clamp(static_cast<float>(spec->num("tension", s.tension)), 0.0f, 1.0f);
        s.samples = std::clamp(static_cast<int>(spec->num("samples", s.samples)), 2, 32);
    }
    return s;
}

void writePatrolSpline(game::json::Value& enemy, const PatrolSplineSettings& s)
{
    game::json::Value spec = game::json::Value::object();
    spec["enabled"] = s.enabled;
    spec["closed"] = s.closed;
    spec["tension"] = round2(static_cast<double>(s.tension));
    spec["samples"] = s.samples;
    enemy["patrolSpline"] = std::move(spec);
}

std::vector<ImVec2> readPatrolPoints(const game::json::Value& enemy)
{
    std::vector<ImVec2> pts;
    if (const auto* patrol = enemy.find("patrol"); patrol && patrol->isArray())
    {
        for (const auto& wp : patrol->arr)
        {
            if (wp.isObject())
                pts.emplace_back(static_cast<float>(wp.num("x", 0.0)), static_cast<float>(wp.num("z", 0.0)));
        }
    }
    return pts;
}

// Returns the forward curve in world XZ (ImVec2.x = x, ImVec2.y = z). Closed curves end before the first
// point; the caller closes the loop. The game additionally walks open curves back (ping-pong).
std::vector<ImVec2> samplePatrolCurve(const std::vector<ImVec2>& ctrl, const PatrolSplineSettings& s)
{
    const size_t n = ctrl.size();
    if (!s.enabled || n < 2)
        return ctrl;
    const float scale = (1.0f - s.tension) * 0.5f;
    const auto at = [&](std::ptrdiff_t i) -> ImVec2 {
        const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(n);
        if (s.closed)
            return ctrl[static_cast<size_t>(((i % count) + count) % count)];
        return ctrl[static_cast<size_t>(std::clamp<std::ptrdiff_t>(i, 0, count - 1))];
    };
    std::vector<ImVec2> out;
    const size_t segments = s.closed ? n : n - 1;
    for (size_t seg = 0; seg < segments; ++seg)
    {
        const std::ptrdiff_t i = static_cast<std::ptrdiff_t>(seg);
        const ImVec2 p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
        const ImVec2 m1((p2.x - p0.x) * scale, (p2.y - p0.y) * scale);
        const ImVec2 m2((p3.x - p1.x) * scale, (p3.y - p1.y) * scale);
        for (int k = 0; k < s.samples; ++k)
        {
            const float t = static_cast<float>(k) / static_cast<float>(s.samples);
            const float t2 = t * t, t3 = t2 * t;
            const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f, h10 = t3 - 2.0f * t2 + t;
            const float h01 = -2.0f * t3 + 3.0f * t2, h11 = t3 - t2;
            out.emplace_back(h00 * p1.x + h10 * m1.x + h01 * p2.x + h11 * m2.x,
                h00 * p1.y + h10 * m1.y + h01 * p2.y + h11 * m2.y);
        }
    }
    if (!s.closed)
        out.push_back(ctrl.back());
    return out;
}

void drawPolylineDashed(ImDrawList* dl, const std::vector<ImVec2>& pts, bool closed, ImU32 col, float thickness)
{
    const size_t n = pts.size();
    const size_t segs = closed ? n : (n > 0 ? n - 1 : 0);
    for (size_t i = 0; i < segs; ++i)
    {
        const ImVec2 a = pts[i];
        const ImVec2 b = pts[(i + 1) % n];
        const float len = std::hypot(b.x - a.x, b.y - a.y);
        const int dashes = std::max(1, static_cast<int>(len / 6.0f));
        for (int d = 0; d < dashes; d += 2)
        {
            const float t0 = static_cast<float>(d) / static_cast<float>(dashes);
            const float t1 = std::min(1.0f, static_cast<float>(d + 1) / static_cast<float>(dashes));
            dl->AddLine(ImVec2(a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0),
                ImVec2(a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1), col, thickness);
        }
    }
}

const char* sectionLabel(std::string_view sec)
{
    if (sec == "walls") return "벽";
    if (sec == "ramps") return "경사로";
    if (sec == "barrels") return "나무통";
    if (sec == "enemies") return "적";
    if (sec == "player") return "플레이어";
    if (sec == "barricade") return "바리케이드";
    if (sec == "laneMarks") return "바닥 표식";
    return "개체";
}

// Waypoint of the selected enemy under the cursor, or -1.
int pickWaypoint(const game::json::Value& doc, const Selection& sel, float wx, float wz, float zoom)
{
    if (sel.section != "enemies" || sel.index < 0)
        return -1;
    const auto* enemies = doc.find("enemies");
    if (!enemies || !enemies->isArray() || static_cast<size_t>(sel.index) >= enemies->arr.size())
        return -1;
    const std::vector<ImVec2> pts = readPatrolPoints(enemies->arr[static_cast<size_t>(sel.index)]);
    const float radius = 9.0f / std::max(zoom, 0.5f);
    int best = -1;
    float bestDist = radius;
    for (size_t i = 0; i < pts.size(); ++i)
    {
        const float d = std::hypot(wx - pts[i].x, wz - pts[i].y);
        if (d <= bestDist)
        {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Inserts a waypoint after the selected one (or appends) and selects it.
void addWaypoint(game::json::Value& doc, Selection& sel, float wx, float wz)
{
    game::json::Value* enemy = nullptr;
    if (game::json::Value* enemies = findMut(doc, "enemies"); enemies && enemies->isArray()
        && sel.section == "enemies" && sel.index >= 0 && static_cast<size_t>(sel.index) < enemies->arr.size())
        enemy = &enemies->arr[static_cast<size_t>(sel.index)];
    if (!enemy || !enemy->isObject())
        return;
    game::json::Value& patrol = (*enemy)["patrol"];
    if (!patrol.isArray())
        patrol = game::json::Value::array();
    game::json::Value wp = game::json::Value::object();
    wp["x"] = round2(static_cast<double>(wx));
    wp["z"] = round2(static_cast<double>(wz));
    size_t at = patrol.arr.size();
    if (sel.waypoint >= 0 && static_cast<size_t>(sel.waypoint) < patrol.arr.size())
        at = static_cast<size_t>(sel.waypoint) + 1;
    patrol.arr.insert(patrol.arr.begin() + static_cast<std::ptrdiff_t>(at), std::move(wp));
    sel.waypoint = static_cast<int>(at);
}

void loadMapFile()
{
    gState.initialized = true;
    gState.selected.clear();
    gState.isDragging = false;
    gState.isPanning = false;

    std::string text;
    if (!readTextFile(std::filesystem::path(kMapPathStr), text))
    {
        gState.hasDoc = false;
        gState.statusMsg = "파일 읽기 실패: assets/maps/arena.json";
        gState.statusError = true;
        return;
    }

    game::json::Value parsed;
    if (!game::json::parse(text, parsed) || !parsed.isObject())
    {
        gState.hasDoc = false;
        gState.statusMsg = "JSON 파싱 실패: assets/maps/arena.json";
        gState.statusError = true;
        return;
    }

    gState.doc = std::move(parsed);
    gState.hasDoc = true;
    gState.dirty = false;
    gState.viewFitted = false;
    gState.statusMsg = "로드 완료";
    gState.statusError = false;
}

bool writeMapFile()
{
    const std::string text = game::json::dump(gState.doc, 2) + "\n";
    if (!atomicWriteText(std::filesystem::path(kMapPathStr), text))
    {
        gState.statusMsg = "저장 실패: assets/maps/arena.json";
        gState.statusError = true;
        return false;
    }
    gState.dirty = false;
    gState.statusMsg = "저장 완료";
    gState.statusError = false;
    return true;
}

void saveMapFile(LiveClient& client)
{
    const std::string text = game::json::dump(gState.doc, 2) + "\n";
    if (!atomicWriteText(std::filesystem::path(kMapPathStr), text))
    {
        gState.statusMsg = "저장 실패: assets/maps/arena.json";
        gState.statusError = true;
        return;
    }

    gState.dirty = false;
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "reload_map";
    client.sendCommand(std::move(cmd));
    gState.statusMsg = "저장 완료 (reload_map 전송)";
    gState.statusError = false;
}

void drawRotatedRect(
    ImDrawList* dl,
    const ImVec2& origin,
    float panX,
    float panZ,
    float zoom,
    float cx,
    float cz,
    float w,
    float d,
    float rotDeg,
    ImU32 fillCol,
    ImU32 strokeCol,
    float thickness)
{
    const float hw = w * 0.5f;
    const float hd = d * 0.5f;
    const float rad = rotDeg * (kPi / 180.0f);
    const float cs = std::cos(rad);
    const float sn = std::sin(rad);

    const float lx[4] = {-hw, hw, hw, -hw};
    const float lz[4] = {-hd, -hd, hd, hd};
    ImVec2 pts[4];
    for (int i = 0; i < 4; ++i)
    {
        const float wx = cx + lx[i] * cs - lz[i] * sn;
        const float wz = cz + lx[i] * sn + lz[i] * cs;
        pts[i] = ImVec2(origin.x + (wx - panX) * zoom, origin.y + (wz - panZ) * zoom);
    }

    dl->AddConvexPolyFilled(pts, 4, fillCol);
    dl->AddPolyline(pts, 4, strokeCol, ImDrawFlags_Closed, thickness);
}

float distToRotatedRect(float px, float pz, float cx, float cz, float w, float d, float rotDeg)
{
    const float dx = px - cx;
    const float dz = pz - cz;
    const float rad = -rotDeg * (kPi / 180.0f);
    const float cs = std::cos(rad);
    const float sn = std::sin(rad);
    const float lx = dx * cs - dz * sn;
    const float lz = dx * sn + dz * cs;
    const float ex = std::max(0.0f, std::fabs(lx) - w * 0.5f);
    const float ez = std::max(0.0f, std::fabs(lz) - d * 0.5f);
    return std::sqrt(ex * ex + ez * ez);
}

float readRectRotation(const game::json::Value& item)
{
    if (const auto* r = item.find("rotation"); r && r->isNumber())
        return static_cast<float>(r->n);
    if (const auto* y = item.find("yaw"); y && y->isNumber())
        return static_cast<float>(y->n);
    return 0.0f;
}

void drawTriangle(
    ImDrawList* dl,
    const ImVec2& center,
    float yawDeg,
    float radiusPx,
    ImU32 fillCol,
    ImU32 strokeCol,
    float thickness)
{
    // yaw=0이면 위쪽(-Z), yaw=180이면 아래쪽(+Z)을 향한다.
    const float rad = yawDeg * (kPi / 180.0f);
    const float fx = -std::sin(rad);
    const float fy = -std::cos(rad);
    const float rx = -fy;
    const float ry = fx;

    // 시계 방향 정점 순서(p0: 전방, p1: 우후방, p2: 좌후방)로 AA 경계를 안정화한다.
    const ImVec2 p0(center.x + fx * radiusPx, center.y + fy * radiusPx);
    const ImVec2 p1(center.x - fx * (radiusPx * 0.78f) + rx * (radiusPx * 0.72f),
        center.y - fy * (radiusPx * 0.78f) + ry * (radiusPx * 0.72f));
    const ImVec2 p2(center.x - fx * (radiusPx * 0.78f) - rx * (radiusPx * 0.72f),
        center.y - fy * (radiusPx * 0.78f) - ry * (radiusPx * 0.72f));

    dl->AddTriangleFilled(p0, p1, p2, fillCol);
    dl->AddTriangle(p0, p1, p2, strokeCol, thickness);
}

Selection pickNearestObject(const game::json::Value& doc, float wx, float wz, float zoom)
{
    Selection best;
    float bestScore = 1e9f;
    const float minPickWorld = 10.0f / std::max(zoom, 0.5f);

    const auto considerPoint = [&](std::string_view sec, int idx, const game::json::Value& item, float radius) {
        const float x = static_cast<float>(item.num("x", 0.0));
        const float z = static_cast<float>(item.num("z", 0.0));
        const float d = std::hypot(wx - x, wz - z);
        if (d <= std::max(radius, minPickWorld) && d < bestScore)
        {
            bestScore = d;
            best.section = std::string(sec);
            best.index = idx;
        }
    };

    const auto considerRect = [&](std::string_view sec, int idx, const game::json::Value& item, const char* depthKey) {
        const float x = static_cast<float>(item.num("x", 0.0));
        const float z = static_cast<float>(item.num("z", 0.0));
        const float w = static_cast<float>(item.num("width", 2.0));
        const float dep = static_cast<float>(item.num(depthKey, item.num("depth", 2.0)));
        const float rot = readRectRotation(item);
        const float bd = distToRotatedRect(wx, wz, x, z, w, dep, rot);
        if (bd <= minPickWorld)
        {
            const float centerDist = std::hypot(wx - x, wz - z);
            // 점 개체와 겹칠 때 점 개체를 우선 선택하도록 미세 가중치를 둔다.
            const float score = bd + 0.25f + centerDist * 0.002f;
            if (score < bestScore)
            {
                bestScore = score;
                best.section = std::string(sec);
                best.index = idx;
            }
        }
    };

    if (const auto* player = doc.find("player"); player && player->isObject())
        considerPoint("player", -1, *player, 1.5f);

    if (const auto* enemies = doc.find("enemies"); enemies && enemies->isArray())
    {
        for (size_t i = 0; i < enemies->arr.size(); ++i)
        {
            if (enemies->arr[i].isObject())
                considerPoint("enemies", static_cast<int>(i), enemies->arr[i], 1.5f);
        }
    }

    if (const auto* barrels = doc.find("barrels"); barrels && barrels->isArray())
    {
        for (size_t i = 0; i < barrels->arr.size(); ++i)
        {
            if (barrels->arr[i].isObject())
                considerPoint("barrels", static_cast<int>(i), barrels->arr[i], 1.0f);
        }
    }

    if (const auto* marks = doc.find("laneMarks"); marks && marks->isArray())
    {
        for (size_t i = 0; i < marks->arr.size(); ++i)
        {
            if (marks->arr[i].isObject())
                considerPoint("laneMarks", static_cast<int>(i), marks->arr[i], 1.0f);
        }
    }

    if (const auto* bar = doc.find("barricade"); bar && bar->isObject())
        considerRect("barricade", -1, *bar, "depth");

    if (const auto* ramps = doc.find("ramps"); ramps && ramps->isArray())
    {
        for (size_t i = 0; i < ramps->arr.size(); ++i)
        {
            if (ramps->arr[i].isObject())
                considerRect("ramps", static_cast<int>(i), ramps->arr[i], "length");
        }
    }

    if (const auto* walls = doc.find("walls"); walls && walls->isArray())
    {
        for (size_t i = 0; i < walls->arr.size(); ++i)
        {
            if (walls->arr[i].isObject())
                considerRect("walls", static_cast<int>(i), walls->arr[i], "depth");
        }
    }

    return best;
}

void deleteSelected()
{
    if (!gState.selected.valid() || gState.selected.index < 0)
        return;
    if (gState.selected.waypoint >= 0)
    {
        if (game::json::Value* enemies = findMut(gState.doc, "enemies"); enemies && enemies->isArray()
            && static_cast<size_t>(gState.selected.index) < enemies->arr.size())
        {
            game::json::Value* patrol = findMut(enemies->arr[static_cast<size_t>(gState.selected.index)], "patrol");
            if (patrol && patrol->isArray() && static_cast<size_t>(gState.selected.waypoint) < patrol->arr.size())
            {
                patrol->arr.erase(patrol->arr.begin() + gState.selected.waypoint);
                gState.dirty = true;
            }
        }
        gState.selected.waypoint = -1;
        gState.isDragging = false;
        return;
    }
    game::json::Value* arr = findMut(gState.doc, gState.selected.section);
    if (!arr || !arr->isArray())
        return;
    const size_t idx = static_cast<size_t>(gState.selected.index);
    if (idx >= arr->arr.size())
        return;
    arr->arr.erase(arr->arr.begin() + static_cast<std::ptrdiff_t>(idx));
    gState.selected.clear();
    gState.isDragging = false;
    gState.dirty = true;
}
} // namespace

bool mapPanelSavePending()
{
    if (!gState.hasDoc || !gState.dirty)
        return true;
    return writeMapFile();
}

void drawMapPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(744.0f, 456.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(688.0f, 434.0f), ImGuiCond_FirstUseEver);

    const char* title = gState.dirty ? "맵 에디터 *###MapPanel" : "맵 에디터###MapPanel";
    if (!ImGui::Begin(title))
    {
        ImGui::End();
        return;
    }

    if (!gState.initialized)
        loadMapFile();

    // 상단 도구 모음
    if (ImGui::Button("저장"))
    {
        if (gState.hasDoc)
            saveMapFile(client);
    }
    ImGui::SameLine();
    if (ImGui::Button("다시 읽기"))
        loadMapFile();
    ImGui::SameLine();
    if (ImGui::Button("뷰 맞춤"))
        gState.viewFitted = false;

    if (gState.hasDoc)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        if (ImGui::Button("벽 추가"))
        {
            game::json::Value& walls = gState.doc["walls"];
            if (!walls.isArray())
                walls = game::json::Value::array();
            game::json::Value w = game::json::Value::object();
            w["x"] = round2(static_cast<double>(gState.panX));
            w["z"] = round2(static_cast<double>(gState.panZ));
            w["width"] = 5.0;
            w["depth"] = 1.5;
            w["height"] = 3.0;
            walls.push(std::move(w));
            gState.selected = Selection{"walls", static_cast<int>(walls.arr.size()) - 1};
            gState.dirty = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("나무통 추가"))
        {
            game::json::Value& barrels = gState.doc["barrels"];
            if (!barrels.isArray())
                barrels = game::json::Value::array();
            game::json::Value b = game::json::Value::object();
            b["x"] = round2(static_cast<double>(gState.panX));
            b["z"] = round2(static_cast<double>(gState.panZ));
            barrels.push(std::move(b));
            gState.selected = Selection{"barrels", static_cast<int>(barrels.arr.size()) - 1};
            gState.dirty = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("적 추가"))
        {
            game::json::Value& enemies = gState.doc["enemies"];
            if (!enemies.isArray())
                enemies = game::json::Value::array();
            game::json::Value e = game::json::Value::object();
            e["x"] = round2(static_cast<double>(gState.panX));
            e["z"] = round2(static_cast<double>(gState.panZ));
            e["yaw"] = 180.0;
            e["patrol"] = game::json::Value::array();
            enemies.push(std::move(e));
            gState.selected = Selection{"enemies", static_cast<int>(enemies.arr.size()) - 1};
            gState.dirty = true;
        }
        ImGui::SameLine();
        const bool canDelete = gState.selected.valid() && gState.selected.index >= 0;
        ImGui::BeginDisabled(!canDelete);
        if (ImGui::Button("선택 삭제"))
            deleteSelected();
        ImGui::EndDisabled();
    }

    if (gState.dirty)
    {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.28f, 1.0f), "*미저장");
    }

    ImGui::TextDisabled("게임이 reload_map을 지원하지 않으면 다음 빌드에 반영됩니다.");
    if (!gState.statusMsg.empty())
    {
        ImGui::SameLine();
        const ImVec4 col = gState.statusError
            ? ImVec4(0.95f, 0.40f, 0.38f, 1.0f)
            : ImVec4(0.58f, 0.85f, 0.76f, 1.0f);
        ImGui::TextColored(col, " | %s", gState.statusMsg.c_str());
    }

    if (!gState.hasDoc)
    {
        ImGui::End();
        return;
    }

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float inspectorW = std::clamp(avail.x * 0.32f, 180.0f, 240.0f);
    const float canvasChildW = std::max(160.0f, avail.x - inspectorW - ImGui::GetStyle().ItemSpacing.x);
    const float childH = std::max(160.0f, avail.y);

    // 좌측: XZ 평면도 캔버스
    ImGui::BeginChild("##map_canvas_child", ImVec2(canvasChildW, childH), 0,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        const float cw = std::max(64.0f, size.x);
        const float ch = std::max(64.0f, size.y);
        const ImVec2 p1(p0.x + cw, p0.y + ch);
        const ImVec2 origin(p0.x + cw * 0.5f, p0.y + ch * 0.5f);

        const float mapW = std::max(8.0f, static_cast<float>(gState.doc.num("width", 96.0)));
        const float mapD = std::max(8.0f, static_cast<float>(gState.doc.num("depth", 96.0)));
        const float cellSize = std::max(0.25f, static_cast<float>(gState.doc.num("cellSize", 1.0)));

        if (!gState.viewFitted)
        {
            gState.panX = 0.0f;
            gState.panZ = 0.0f;
            gState.zoom = std::clamp(std::min((cw - 32.0f) / mapW, (ch - 32.0f) / mapD), 0.5f, 40.0f);
            gState.viewFitted = true;
        }

        ImGui::InvisibleButton("##map_canvas_btn", ImVec2(cw, ch),
            ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool hovered = ImGui::IsItemHovered();
        const ImGuiIO& io = ImGui::GetIO();

        const auto toScreen = [&](float wx, float wz) -> ImVec2 {
            return ImVec2(origin.x + (wx - gState.panX) * gState.zoom,
                origin.y + (wz - gState.panZ) * gState.zoom);
        };
        const auto toWorld = [&](const ImVec2& sp) -> ImVec2 {
            return ImVec2(gState.panX + (sp.x - origin.x) / gState.zoom,
                gState.panZ + (sp.y - origin.y) / gState.zoom);
        };

        const ImVec2 mouseWorld = toWorld(io.MousePos);

        // 마우스 휠 줌(커서 기준)
        if (hovered && io.MouseWheel != 0.0f)
        {
            const float newZoom = std::clamp(gState.zoom * std::pow(1.15f, io.MouseWheel), 0.5f, 60.0f);
            gState.panX = mouseWorld.x - (io.MousePos.x - origin.x) / newZoom;
            gState.panZ = mouseWorld.y - (io.MousePos.y - origin.y) / newZoom;
            gState.zoom = newZoom;
        }

        // 우클릭 드래그 팬
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            gState.isPanning = true;
        if (gState.isPanning)
        {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Right))
            {
                gState.panX -= io.MouseDelta.x / gState.zoom;
                gState.panZ -= io.MouseDelta.y / gState.zoom;
            }
            else
            {
                gState.isPanning = false;
            }
        }

        // 좌클릭 선택 및 드래그 이동
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            // Waypoints of the selected enemy take priority; Ctrl+click on empty space adds one.
            const int wp = pickWaypoint(gState.doc, gState.selected, mouseWorld.x, mouseWorld.y, gState.zoom);
            if (wp >= 0)
                gState.selected.waypoint = wp;
            else if (io.KeyCtrl && gState.selected.section == "enemies" && gState.selected.index >= 0)
            {
                addWaypoint(gState.doc, gState.selected, mouseWorld.x, mouseWorld.y);
                gState.dirty = true;
            }
            else
                gState.selected = pickNearestObject(gState.doc, mouseWorld.x, mouseWorld.y, gState.zoom);
            if (game::json::Value* selObj = resolveSelection(gState.doc, gState.selected))
            {
                gState.isDragging = true;
                gState.dragOffsetX = static_cast<float>(selObj->num("x", 0.0)) - mouseWorld.x;
                gState.dragOffsetZ = static_cast<float>(selObj->num("z", 0.0)) - mouseWorld.y;
            }
            else
            {
                gState.isDragging = false;
            }
        }
        if (gState.isDragging)
        {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                if (game::json::Value* selObj = resolveSelection(gState.doc, gState.selected))
                {
                    if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)
                    {
                        (*selObj)["x"] = round2(static_cast<double>(mouseWorld.x + gState.dragOffsetX));
                        (*selObj)["z"] = round2(static_cast<double>(mouseWorld.y + gState.dragOffsetZ));
                        gState.dirty = true;
                    }
                }
            }
            else
            {
                gState.isDragging = false;
            }
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(p0, p1, true);
        dl->AddRectFilled(p0, p1, IM_COL32(12, 18, 26, 255));

        // floor 그리기 (floor 키가 있으면 우선 사용, 없으면 width/depth 기반 바닥)
        if (const auto* floorVal = gState.doc.find("floor"); floorVal && floorVal->isObject())
        {
            drawRotatedRect(dl, origin, gState.panX, gState.panZ, gState.zoom,
                static_cast<float>(floorVal->num("x", 0.0)),
                static_cast<float>(floorVal->num("z", 0.0)),
                static_cast<float>(floorVal->num("width", mapW)),
                static_cast<float>(floorVal->num("depth", mapD)),
                readRectRotation(*floorVal),
                IM_COL32(20, 34, 46, 255), IM_COL32(96, 122, 140, 255), 1.5f);
        }
        else if (floorVal && floorVal->isArray())
        {
            for (const auto& f : floorVal->arr)
            {
                if (!f.isObject())
                    continue;
                drawRotatedRect(dl, origin, gState.panX, gState.panZ, gState.zoom,
                    static_cast<float>(f.num("x", 0.0)),
                    static_cast<float>(f.num("z", 0.0)),
                    static_cast<float>(f.num("width", mapW)),
                    static_cast<float>(f.num("depth", mapD)),
                    readRectRotation(f),
                    IM_COL32(20, 34, 46, 255), IM_COL32(96, 122, 140, 255), 1.2f);
            }
        }
        else
        {
            drawRotatedRect(dl, origin, gState.panX, gState.panZ, gState.zoom,
                0.0f, 0.0f, mapW, mapD, 0.0f,
                IM_COL32(20, 34, 46, 255), IM_COL32(96, 122, 140, 255), 1.5f);
        }

        // 격자선
        const float gridStep = cellSize * std::max(1.0f, std::ceil(12.0f / (cellSize * gState.zoom)));
        const float halfW = mapW * 0.5f;
        const float halfD = mapD * 0.5f;
        for (float x = std::ceil(-halfW / gridStep) * gridStep; x <= halfW + 1e-3f; x += gridStep)
            dl->AddLine(toScreen(x, -halfD), toScreen(x, halfD), IM_COL32(36, 54, 68, 170), 1.0f);
        for (float z = std::ceil(-halfD / gridStep) * gridStep; z <= halfD + 1e-3f; z += gridStep)
            dl->AddLine(toScreen(-halfW, z), toScreen(halfW, z), IM_COL32(36, 54, 68, 170), 1.0f);

        // walls
        if (const auto* walls = gState.doc.find("walls"); walls && walls->isArray())
        {
            for (size_t i = 0; i < walls->arr.size(); ++i)
            {
                const auto& item = walls->arr[i];
                if (!item.isObject())
                    continue;
                const bool sel = gState.selected.equals("walls", static_cast<int>(i));
                drawRotatedRect(dl, origin, gState.panX, gState.panZ, gState.zoom,
                    static_cast<float>(item.num("x", 0.0)),
                    static_cast<float>(item.num("z", 0.0)),
                    static_cast<float>(item.num("width", 2.0)),
                    static_cast<float>(item.num("depth", 2.0)),
                    readRectRotation(item),
                    IM_COL32(126, 162, 180, 120),
                    sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(138, 178, 198, 255),
                    sel ? 2.4f : 1.2f);
            }
        }

        // ramps
        if (const auto* ramps = gState.doc.find("ramps"); ramps && ramps->isArray())
        {
            for (size_t i = 0; i < ramps->arr.size(); ++i)
            {
                const auto& item = ramps->arr[i];
                if (!item.isObject())
                    continue;
                const bool sel = gState.selected.equals("ramps", static_cast<int>(i));
                const float x = static_cast<float>(item.num("x", 0.0));
                const float z = static_cast<float>(item.num("z", 0.0));
                const float w = static_cast<float>(item.num("width", 4.0));
                const float len = static_cast<float>(item.num("length", item.num("depth", 6.0)));
                drawRotatedRect(dl, origin, gState.panX, gState.panZ, gState.zoom,
                    x, z, w, len, readRectRotation(item),
                    IM_COL32(239, 181, 106, 115),
                    sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(239, 181, 106, 255),
                    sel ? 2.4f : 1.3f);

                // -Z 상승 방향 화살표
                const ImVec2 bot = toScreen(x, z + len * 0.3f);
                const ImVec2 top = toScreen(x, z - len * 0.3f);
                dl->AddLine(bot, top, IM_COL32(255, 224, 170, 230), 1.4f);
                dl->AddLine(top, ImVec2(top.x - 4.0f, top.y + 5.0f), IM_COL32(255, 224, 170, 230), 1.4f);
                dl->AddLine(top, ImVec2(top.x + 4.0f, top.y + 5.0f), IM_COL32(255, 224, 170, 230), 1.4f);
            }
        }

        // barricade
        if (const auto* bar = gState.doc.find("barricade"); bar && bar->isObject())
        {
            const bool sel = gState.selected.equals("barricade", -1);
            drawRotatedRect(dl, origin, gState.panX, gState.panZ, gState.zoom,
                static_cast<float>(bar->num("x", 0.0)),
                static_cast<float>(bar->num("z", 0.0)),
                static_cast<float>(bar->num("width", 3.0)),
                static_cast<float>(bar->num("depth", 1.0)),
                readRectRotation(*bar),
                IM_COL32(180, 160, 214, 130),
                sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(180, 160, 214, 255),
                sel ? 2.4f : 1.3f);
        }

        // laneMarks
        if (const auto* marks = gState.doc.find("laneMarks"); marks && marks->isArray())
        {
            for (size_t i = 0; i < marks->arr.size(); ++i)
            {
                const auto& item = marks->arr[i];
                if (!item.isObject())
                    continue;
                const bool sel = gState.selected.equals("laneMarks", static_cast<int>(i));
                const ImVec2 c = toScreen(static_cast<float>(item.num("x", 0.0)),
                    static_cast<float>(item.num("z", 0.0)));
                const float r = std::max(3.5f, 0.65f * gState.zoom);
                dl->AddRectFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), IM_COL32(82, 183, 180, 175));
                dl->AddRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r),
                    sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(110, 214, 210, 255),
                    0.0f, ImDrawFlags_None, sel ? 2.0f : 1.0f);
            }
        }

        // barrels (원)
        if (const auto* barrels = gState.doc.find("barrels"); barrels && barrels->isArray())
        {
            for (size_t i = 0; i < barrels->arr.size(); ++i)
            {
                const auto& item = barrels->arr[i];
                if (!item.isObject())
                    continue;
                const bool sel = gState.selected.equals("barrels", static_cast<int>(i));
                const ImVec2 c = toScreen(static_cast<float>(item.num("x", 0.0)),
                    static_cast<float>(item.num("z", 0.0)));
                const float r = std::max(4.0f, 0.65f * gState.zoom);
                dl->AddCircleFilled(c, r, IM_COL32(229, 164, 101, 215));
                dl->AddCircle(c, r,
                    sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 200, 140, 255),
                    0, sel ? 2.2f : 1.2f);
            }
        }

        // enemies (삼각형) + 선택 적 순찰 경로
        if (const auto* enemies = gState.doc.find("enemies"); enemies && enemies->isArray())
        {
            for (size_t i = 0; i < enemies->arr.size(); ++i)
            {
                const auto& item = enemies->arr[i];
                if (!item.isObject())
                    continue;
                const bool sel = gState.selected.equals("enemies", static_cast<int>(i));
                const float ex = static_cast<float>(item.num("x", 0.0));
                const float ez = static_cast<float>(item.num("z", 0.0));
                const float yaw = static_cast<float>(item.num("yaw", 180.0));
                const ImVec2 c = toScreen(ex, ez);

                // Patrol path: spline curve (or raw waypoint loop) for every enemy, handles for the selected one.
                const std::vector<ImVec2> ctrl = readPatrolPoints(item);
                if (!ctrl.empty())
                {
                    const PatrolSplineSettings spline = readPatrolSpline(item);
                    const bool smooth = spline.enabled && ctrl.size() >= 2;
                    // Raw paths loop through the waypoints (game cycles the index); open splines ping-pong.
                    const bool closedLoop = smooth ? spline.closed : ctrl.size() >= 3;
                    std::vector<ImVec2> curve = samplePatrolCurve(ctrl, spline);
                    for (ImVec2& p : curve)
                        p = toScreen(p.x, p.y);
                    std::vector<ImVec2> ctrlScr;
                    for (const ImVec2& p : ctrl)
                        ctrlScr.push_back(toScreen(p.x, p.y));

                    const ImU32 pathCol = sel ? IM_COL32(255, 196, 120, 240) : IM_COL32(255, 170, 140, 110);
                    dl->AddLine(c, ctrlScr.front(), IM_COL32(255, 185, 158, sel ? 150 : 60), 1.0f);
                    if (smooth && sel)
                        drawPolylineDashed(dl, ctrlScr, closedLoop, IM_COL32(200, 200, 210, 120), 1.0f);
                    if (curve.size() >= 2)
                        dl->AddPolyline(curve.data(), static_cast<int>(curve.size()), pathCol,
                            closedLoop ? ImDrawFlags_Closed : ImDrawFlags_None, sel ? 2.2f : 1.3f);

                    if (sel)
                    {
                        for (size_t k = 0; k < ctrlScr.size(); ++k)
                        {
                            const bool wpSel = gState.selected.waypoint == static_cast<int>(k);
                            dl->AddCircleFilled(ctrlScr[k], wpSel ? 6.0f : 4.5f,
                                wpSel ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 196, 120, 255));
                            dl->AddCircle(ctrlScr[k], wpSel ? 6.0f : 4.5f, IM_COL32(40, 30, 20, 255), 0, 1.2f);
                            char num[8];
                            std::snprintf(num, sizeof(num), "%d", static_cast<int>(k) + 1);
                            dl->AddText(ImVec2(ctrlScr[k].x + 6.0f, ctrlScr[k].y - 16.0f), IM_COL32(255, 230, 200, 230), num);
                        }
                    }
                    else
                    {
                        for (const ImVec2& p : ctrlScr)
                            dl->AddCircleFilled(p, 2.5f, IM_COL32(255, 185, 158, 120));
                    }
                }

                const float r = std::max(6.0f, 1.35f * gState.zoom);
                drawTriangle(dl, c, yaw, r,
                    IM_COL32(237, 133, 128, 225),
                    sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 178, 174, 255),
                    sel ? 2.2f : 1.3f);
            }
        }

        // player 시작점
        if (const auto* player = gState.doc.find("player"); player && player->isObject())
        {
            const bool sel = gState.selected.equals("player", -1);
            const ImVec2 c = toScreen(static_cast<float>(player->num("x", 0.0)),
                static_cast<float>(player->num("z", 0.0)));
            const float yaw = static_cast<float>(player->num("yaw", 0.0));
            const float r = std::max(6.0f, 1.35f * gState.zoom);
            dl->AddCircleFilled(c, r, IM_COL32(126, 224, 211, 220));
            dl->AddCircle(c, r,
                sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(180, 250, 240, 255),
                0, sel ? 2.4f : 1.4f);

            const float rad = yaw * (kPi / 180.0f);
            const ImVec2 dirEnd(c.x - std::sin(rad) * (r * 1.5f), c.y - std::cos(rad) * (r * 1.5f));
            dl->AddLine(c, dirEnd, IM_COL32(235, 255, 250, 255), 2.0f);
        }

        if (const auto* goal = gState.doc.find("goal"); goal && goal->isObject())
        {
            const auto* x = goal->find("x");
            const auto* z = goal->find("z");
            if (x && x->isNumber() && z && z->isNumber())
            {
                const ImVec2 c = toScreen(static_cast<float>(x->n), static_cast<float>(z->n));
                const ImVec2 top(c.x, c.y - 14.0f);
                const ImU32 color = IM_COL32(255, 215, 106, 255);
                dl->AddLine(c, top, color, 2.0f);
                dl->AddTriangleFilled(top, ImVec2(c.x + 11.0f, c.y - 10.0f),
                    ImVec2(c.x, c.y - 6.0f), color);
            }
        }

        // telemetry.entities 반투명 점 오버레이
        if (client.hasTelemetry())
        {
            if (const auto* ents = client.telemetry().find("entities"); ents && ents->isArray())
            {
                for (const auto& e : ents->arr)
                {
                    if (!e.isObject())
                        continue;
                    const auto* pos = e.find("pos");
                    if (!pos || !pos->isArray() || pos->arr.size() < 3)
                        continue;
                    if (!pos->arr[0].isNumber() || !pos->arr[2].isNumber())
                        continue;

                    const float ex = static_cast<float>(pos->arr[0].n);
                    const float ez = static_cast<float>(pos->arr[2].n);
                    const bool alive = e.flag("alive", true);
                    const std::string kind = e.str("kind", "");

                    ImU32 col = IM_COL32(215, 232, 255, alive ? 140 : 60);
                    if (kind == "player")
                        col = IM_COL32(72, 245, 230, alive ? 165 : 70);
                    else if (kind == "enemy")
                        col = IM_COL32(255, 90, 90, alive ? 165 : 70);
                    else if (kind == "drum" || kind == "barrel")
                        col = IM_COL32(255, 195, 92, alive ? 155 : 65);

                    const ImVec2 sc = toScreen(ex, ez);
                    const float dotR = std::max(4.5f, 0.85f * gState.zoom);
                    dl->AddCircleFilled(sc, dotR, col);
                    dl->AddCircle(sc, dotR, IM_COL32(255, 255, 255, alive ? 160 : 70), 0, 1.0f);
                }
            }
        }

        // 방향 및 커서 좌표 오버레이
        dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 6.0f), IM_COL32(160, 190, 208, 220), "위: -Z  /  오른쪽: +X");
        char coordBuf[64];
        if (hovered)
            std::snprintf(coordBuf, sizeof(coordBuf), "X %.2f  Z %.2f  (줌 %.1f)", mouseWorld.x, mouseWorld.y, gState.zoom);
        else
            std::snprintf(coordBuf, sizeof(coordBuf), "줌 %.1f  |  우클릭: 팬  휠: 줌", gState.zoom);
        dl->AddText(ImVec2(p0.x + 8.0f, p1.y - 20.0f), IM_COL32(165, 188, 202, 220), coordBuf);

        dl->AddRect(p0, p1, IM_COL32(66, 86, 102, 255), 0.0f, ImDrawFlags_None, 1.0f);
        dl->PopClipRect();
    }
    ImGui::EndChild();

    // 우측: 선택 개체 속성 편집 영역
    ImGui::SameLine();
    ImGui::BeginChild("##map_inspector_child", ImVec2(inspectorW, childH), 0);
    {
        ImGui::SeparatorText("속성 편집");
        if (game::json::Value* selObj = resolveSelection(gState.doc, gState.selected))
        {
            if (gState.selected.waypoint >= 0)
                ImGui::Text("%s #%d · 웨이포인트 %d", sectionLabel(gState.selected.section), gState.selected.index + 1,
                    gState.selected.waypoint + 1);
            else if (gState.selected.index >= 0)
                ImGui::Text("%s #%d", sectionLabel(gState.selected.section), gState.selected.index + 1);
            else
                ImGui::Text("%s", sectionLabel(gState.selected.section));

            ImGui::Spacing();
            for (auto& [key, val] : selObj->obj)
            {
                if (!val.isNumber())
                    continue;
                float fv = static_cast<float>(val.n);
                ImGui::PushID(key.c_str());
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::TextDisabled("%s", key.c_str());
                if (ImGui::InputFloat("##num", &fv, 0.25f, 1.0f, "%.2f"))
                {
                    val.n = static_cast<double>(fv);
                    gState.dirty = true;
                }
                ImGui::PopID();
            }

            if (gState.selected.index >= 0)
            {
                ImGui::Spacing();
                if (ImGui::Button(gState.selected.waypoint >= 0 ? "웨이포인트 삭제" : "선택 삭제", ImVec2(-1.0f, 0.0f)))
                    deleteSelected();
            }

            // 순찰 경로(적): 웨이포인트 목록과 스플라인 설정
            if (gState.selected.section == "enemies" && gState.selected.index >= 0)
            {
                game::json::Value* enemies = findMut(gState.doc, "enemies");
                game::json::Value* enemy = (enemies && enemies->isArray()
                    && static_cast<size_t>(gState.selected.index) < enemies->arr.size())
                    ? &enemies->arr[static_cast<size_t>(gState.selected.index)] : nullptr;
                if (enemy && enemy->isObject())
                {
                    ImGui::SeparatorText("순찰 경로");
                    const std::vector<ImVec2> ctrl = readPatrolPoints(*enemy);
                    ImGui::TextDisabled("웨이포인트 %d개 · Ctrl+클릭: 추가", static_cast<int>(ctrl.size()));
                    if (ImGui::Button("웨이포인트 추가", ImVec2(-1.0f, 0.0f)))
                    {
                        // Next to the selected waypoint (or the last one / the enemy) so it is easy to drag.
                        ImVec2 base(static_cast<float>(enemy->num("x", 0.0)), static_cast<float>(enemy->num("z", 0.0)));
                        if (!ctrl.empty())
                        {
                            const int ref = gState.selected.waypoint >= 0 ? gState.selected.waypoint : static_cast<int>(ctrl.size()) - 1;
                            base = ctrl[static_cast<size_t>(std::clamp(ref, 0, static_cast<int>(ctrl.size()) - 1))];
                        }
                        addWaypoint(gState.doc, gState.selected, base.x + 3.0f, base.y);
                        gState.dirty = true;
                    }
                    for (size_t k = 0; k < ctrl.size(); ++k)
                    {
                        char label[64];
                        std::snprintf(label, sizeof(label), "%d: (%.1f, %.1f)", static_cast<int>(k) + 1, ctrl[k].x, ctrl[k].y);
                        if (ImGui::Selectable(label, gState.selected.waypoint == static_cast<int>(k)))
                            gState.selected.waypoint = static_cast<int>(k);
                    }

                    PatrolSplineSettings spline = readPatrolSpline(*enemy);
                    bool changed = false;
                    changed |= ImGui::Checkbox("스플라인 곡선", &spline.enabled);
                    ImGui::BeginDisabled(!spline.enabled);
                    changed |= ImGui::Checkbox("닫힌 루프", &spline.closed);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("켜면 마지막 웨이포인트에서 처음으로 돌아가고, 끄면 경로를 왕복합니다.");
                    ImGui::TextDisabled("장력 (0 = Catmull-Rom, 1 = 직선)");
                    ImGui::SetNextItemWidth(-1.0f);
                    changed |= ImGui::SliderFloat("##tension", &spline.tension, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::TextDisabled("구간당 샘플 수");
                    ImGui::SetNextItemWidth(-1.0f);
                    changed |= ImGui::SliderInt("##samples", &spline.samples, 2, 32, "%d", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::EndDisabled();
                    if (changed)
                    {
                        writePatrolSpline(*enemy, spline);
                        gState.dirty = true;
                    }
                    if (spline.enabled && ctrl.size() < 2)
                        ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.28f, 1.0f), "웨이포인트가 2개 이상이어야 곡선이 됩니다.");
                    ImGui::TextDisabled("저장 후 reload_map 또는 재컴파일로 반영");
                }
            }
        }
        else
        {
            ImGui::TextDisabled("평면도에서 개체를 좌클릭해 선택하세요.");
            ImGui::Spacing();
            ImGui::TextDisabled("맵 크기: %.0f x %.0f",
                gState.doc.num("width", 0.0), gState.doc.num("depth", 0.0));
            ImGui::TextDisabled("좌클릭 드래그: x/z 이동");
            ImGui::TextDisabled("적 선택 후 웨이포인트 드래그·Ctrl+클릭 추가");
            ImGui::TextDisabled("우클릭 드래그: 팬");
            ImGui::TextDisabled("마우스 휠: 줌");
        }
    }
    ImGui::EndChild();

    ImGui::End();
}
