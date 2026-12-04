// 곡선 편집기 패널: telemetry.curves 선택·조정, 시간 보간 스플라인 편집, ImDrawList 기반 진행률·기울기(점선) 미리보기
#include "LiveClient.h"
#include "Panels.h"

#include "imgui.h"

// Same EaseSpline evaluation as the game (header only, no game dependencies).
#if __has_include("game/LiveTuning.h")
#include "game/LiveTuning.h"
#else
#include "../../../src/game/LiveTuning.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
constexpr const char* kCurveKinds[] = {
    "linear",
    "smoothstep",
    "smootherstep",
    "exp_decay",
    "cubic_out",
    "spring",
};
constexpr int kCurveKindCount = static_cast<int>(sizeof(kCurveKinds) / sizeof(kCurveKinds[0]));

constexpr const char* kSplineModes[] = {"catmull", "monotone"};
constexpr const char* kSplineModeLabels[] = {"Catmull-Rom", "단조(오버슈트 없음)"};

struct CurveParams
{
    int kind{1};
    float duration{0.85f};
    float rate{0.0f};
    float maxRate{6.0f};
    double lastEditTime{-10.0};

    // Time-easing spline: keys (u, y), sorted by u, first pinned to (0, 0) and last to (1, 1).
    bool splineSupported{false};
    bool splineOn{false};
    int splineMode{0};
    std::vector<ImVec2> keys;
    double splineEditTime{-10.0};
    bool splinePendingSend{false};
    double splineLastSend{-10.0};
};

struct CurvesState
{
    std::string selectedName;
    std::unordered_map<std::string, CurveParams> curves;
    int lastSyncedSeq{-1};
    int dragKey{-1};
};

CurvesState gState;

int kindIndexFromString(const std::string& kind)
{
    for (int i = 0; i < kCurveKindCount; ++i)
    {
        if (kind == kCurveKinds[i])
            return i;
    }
    return 0;
}

float evalCurve(int kind, float t, float duration, float rate)
{
    const float dur = std::max(duration, 0.001f);
    const float u = std::clamp(t / dur, 0.0f, 1.0f);
    switch (kind)
    {
    case 0: // linear
        return u;
    case 1: // smoothstep
        return u * u * (3.0f - 2.0f * u);
    case 2: // smootherstep
        return u * u * u * (u * (6.0f * u - 15.0f) + 10.0f);
    case 3: // exp_decay: 1 - exp(-k * t)
    {
        const float k = rate > 0.001f ? rate : (5.0f / dur);
        return 1.0f - std::exp(-k * std::max(0.0f, t));
    }
    case 4: // cubic_out
    {
        const float inv = 1.0f - u;
        return 1.0f - inv * inv * inv;
    }
    case 5: // spring (critically damped: 1 - (1 + w*t) * exp(-w*t))
    {
        const float w = rate > 0.001f ? rate : (8.0f / dur);
        const float wt = w * std::max(0.0f, t);
        return 1.0f - (1.0f + wt) * std::exp(-wt);
    }
    default:
        return u;
    }
}

game::EaseSpline toEaseSpline(const CurveParams& cp)
{
    game::EaseSpline s;
    const int n = std::min(static_cast<int>(cp.keys.size()), game::EaseSpline::kMaxPoints);
    for (int i = 0; i < n; ++i)
    {
        s.xs[static_cast<size_t>(i)] = cp.keys[static_cast<size_t>(i)].x;
        s.ys[static_cast<size_t>(i)] = cp.keys[static_cast<size_t>(i)].y;
    }
    s.count = n >= 2 ? n : 0;
    s.monotone = cp.splineMode == 1;
    return s;
}

bool splineActive(const CurveParams& cp)
{
    return cp.splineSupported && cp.splineOn && cp.keys.size() >= 2;
}

// Seeds the spline from the current built-in curve so enabling it does not change the motion.
void seedKeysFromCurve(CurveParams& cp)
{
    cp.keys.clear();
    cp.keys.emplace_back(0.0f, 0.0f);
    for (float u : {0.25f, 0.5f, 0.75f})
        cp.keys.emplace_back(u, evalCurve(cp.kind, u * cp.duration, cp.duration, cp.rate));
    cp.keys.emplace_back(1.0f, 1.0f);
}

game::json::Value splineSpec(const CurveParams& cp)
{
    game::json::Value spec = game::json::Value::object();
    spec["mode"] = kSplineModes[std::clamp(cp.splineMode, 0, 1)];
    game::json::Value points = game::json::Value::array();
    if (cp.splineOn)
    {
        for (const ImVec2& k : cp.keys)
        {
            game::json::Value pt = game::json::Value::array();
            pt.push(std::round(static_cast<double>(k.x) * 10000.0) / 10000.0);
            pt.push(std::round(static_cast<double>(k.y) * 10000.0) / 10000.0);
            points.push(std::move(pt));
        }
    }
    spec["points"] = std::move(points); // empty: game falls back to the built-in curve
    return spec;
}

void sendSpline(LiveClient& client, const std::string& name, CurveParams& cp, double now)
{
    client.setCurveSpline(name, splineSpec(cp));
    cp.splinePendingSend = false;
    cp.splineLastSend = now;
}

void markSplineEdited(CurveParams& cp, double now)
{
    cp.splineEditTime = now;
    cp.splinePendingSend = true;
}

void drawDashedPolyline(ImDrawList* dl, const std::vector<ImVec2>& pts, ImU32 col, float thickness, float dashLen, float gapLen)
{
    if (pts.size() < 2)
        return;
    const float cycle = dashLen + gapLen;
    float accum = 0.0f;
    for (size_t i = 1; i < pts.size(); ++i)
    {
        const ImVec2 a = pts[i - 1];
        const ImVec2 b = pts[i];
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float segLen = std::sqrt(dx * dx + dy * dy);
        if (segLen < 1e-4f)
            continue;

        float d = 0.0f;
        while (d < segLen)
        {
            const float phase = std::fmod(accum, cycle);
            const bool drawing = (phase < dashLen);
            const float remainInPhase = drawing ? (dashLen - phase) : (cycle - phase);
            const float step = std::min(remainInPhase, segLen - d);
            if (drawing)
            {
                const float t0 = d / segLen;
                const float t1 = (d + step) / segLen;
                dl->AddLine(
                    ImVec2(a.x + dx * t0, a.y + dy * t0),
                    ImVec2(a.x + dx * t1, a.y + dy * t1),
                    col, thickness);
            }
            d += step;
            accum += step;
        }
    }
}
} // namespace

void drawCurvesPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(376.0f, 496.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360.0f, 394.0f), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("곡선 편집기"))
    {
        ImGui::End();
        return;
    }

    const double now = client.currentTime();
    std::vector<std::string> names;

    if (client.hasTelemetry())
    {
        const bool seqChanged = (client.telemetrySeq() != gState.lastSyncedSeq);
        if (seqChanged)
            gState.lastSyncedSeq = client.telemetrySeq();

        if (const auto* arr = client.telemetry().find("curves"); arr && arr->isArray())
        {
            for (const auto& item : arr->arr)
            {
                if (!item.isObject())
                    continue;
                const std::string name = item.str("name");
                if (name.empty())
                    continue;
                names.push_back(name);

                auto it = gState.curves.find(name);
                const bool recentlyEdited = (it != gState.curves.end() && (now - it->second.lastEditTime) < 0.6);
                if (it == gState.curves.end() || (seqChanged && !recentlyEdited))
                {
                    CurveParams cp = it != gState.curves.end() ? it->second : CurveParams{};
                    cp.kind = kindIndexFromString(item.str("kind", "smoothstep"));
                    cp.duration = std::max(0.01f, static_cast<float>(item.num("duration", 0.85)));
                    cp.rate = static_cast<float>(item.num("rate", 0.0));
                    cp.maxRate = static_cast<float>(item.num("max_rate", 6.0));
                    gState.curves[name] = cp;
                }

                // Spline state mirrors telemetry unless the user is editing it (or a send is pending).
                CurveParams& cur = gState.curves[name];
                cur.splineSupported = item.flag("spline_supported", false);
                const bool splineBusy = cur.splinePendingSend || (now - cur.splineEditTime) < 1.0
                    || (gState.dragKey >= 0 && name == gState.selectedName);
                if (seqChanged && !splineBusy)
                {
                    const auto* spec = item.find("spline");
                    const auto* pts = spec && spec->isObject() ? spec->find("points") : nullptr;
                    if (pts && pts->isArray() && pts->arr.size() >= 2)
                    {
                        cur.splineOn = true;
                        cur.splineMode = spec->str("mode") == "monotone" ? 1 : 0;
                        cur.keys.clear();
                        for (const auto& p : pts->arr)
                        {
                            if (p.isArray() && p.arr.size() >= 2 && p.arr[0].isNumber() && p.arr[1].isNumber())
                                cur.keys.emplace_back(static_cast<float>(p.arr[0].n), static_cast<float>(p.arr[1].n));
                        }
                    }
                    else
                    {
                        cur.splineOn = false;
                    }
                }
            }
        }
    }

    if (names.empty())
    {
        ImGui::TextDisabled("텔레메트리에 곡선(curves) 정의가 없습니다.");
        ImGui::End();
        return;
    }

    if (std::find(names.begin(), names.end(), gState.selectedName) == names.end())
        gState.selectedName = names.front();

    if (ImGui::BeginCombo("곡선 선택", gState.selectedName.c_str()))
    {
        for (const std::string& n : names)
        {
            const bool selected = (n == gState.selectedName);
            if (ImGui::Selectable(n.c_str(), selected))
                gState.selectedName = n;
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    CurveParams& cp = gState.curves[gState.selectedName];

    if (ImGui::Combo("종류 (kind)", &cp.kind, kCurveKinds, kCurveKindCount))
    {
        cp.lastEditTime = now;
        client.setParam(gState.selectedName + ".kind", static_cast<double>(cp.kind));
    }
    if (ImGui::SliderFloat("지속시간 (duration)", &cp.duration, 0.05f, 5.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp))
    {
        cp.lastEditTime = now;
        client.setParam(gState.selectedName + ".duration", static_cast<double>(cp.duration));
    }
    if (ImGui::SliderFloat("속도 계수 (rate)", &cp.rate, 0.0f, 25.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp))
    {
        cp.lastEditTime = now;
        client.setParam(gState.selectedName + ".rate", static_cast<double>(cp.rate));
    }
    if (ImGui::SliderFloat("최대 변화율 (max_rate)", &cp.maxRate, 0.0f, 30.0f, "%.2f /s", ImGuiSliderFlags_AlwaysClamp))
    {
        cp.lastEditTime = now;
        client.setParam(gState.selectedName + ".max_rate", static_cast<double>(cp.maxRate));
    }

    // 시간 보간 스플라인
    ImGui::SeparatorText("스플라인 (시간 보간)");
    if (!cp.splineSupported)
    {
        ImGui::TextDisabled("이 곡선은 게임이 스플라인을 지원하지 않습니다(rate 기반 필터).");
    }
    else
    {
        if (ImGui::Checkbox("스플라인 사용", &cp.splineOn))
        {
            if (cp.splineOn && cp.keys.size() < 2)
                seedKeysFromCurve(cp);
            markSplineEdited(cp, now);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(170.0f);
        if (ImGui::Combo("##spline_mode", &cp.splineMode, kSplineModeLabels, 2))
            markSplineEdited(cp, now);
        ImGui::BeginDisabled(!cp.splineOn);
        if (ImGui::SmallButton("현재 곡선으로 초기화"))
        {
            seedKeysFromCurve(cp);
            markSplineEdited(cp, now);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("직선"))
        {
            cp.keys = {ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f)};
            markSplineEdited(cp, now);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("점 %d/%d", static_cast<int>(cp.keys.size()), game::EaseSpline::kMaxPoints);
        ImGui::EndDisabled();
        if (cp.splineOn)
            ImGui::TextDisabled("드래그: 점 이동 · 더블클릭: 점 추가 · 우클릭: 점 삭제 (끝점 고정)");
    }
    const bool useSpline = splineActive(cp);

    // 곡선 및 기울기(변화율) 그래프 렌더링
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float canvasW = std::max(180.0f, avail.x);
    const float canvasH = std::max(140.0f, avail.y - 44.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + canvasW, p0.y + canvasH);
    ImGui::InvisibleButton("##curve_canvas", ImVec2(canvasW, canvasH));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(18, 25, 34, 255), 4.0f);
    dl->AddRect(p0, p1, IM_COL32(72, 92, 110, 255), 4.0f, 1.0f);

    const float padL = 28.0f;
    const float padR = 10.0f;
    const float padT = 12.0f;
    const float padB = 20.0f;
    const ImVec2 gMin(p0.x + padL, p0.y + padT);
    const ImVec2 gMax(p1.x - padR, p1.y - padB);
    const float gW = std::max(10.0f, gMax.x - gMin.x);
    const float gH = std::max(10.0f, gMax.y - gMin.y);

    // Spline overshoot needs head room above 1 and below 0.
    const float yLo = useSpline ? -0.25f : 0.0f;
    const float yHi = useSpline ? 1.25f : 1.0f;
    const auto valueToY = [&](float v) { return gMax.y - std::clamp((v - yLo) / (yHi - yLo), 0.0f, 1.0f) * gH; };
    const auto keyToScreen = [&](const ImVec2& k) { return ImVec2(gMin.x + k.x * gW, valueToY(k.y)); };

    // 0.25 간격 격자선
    for (int k = 0; k <= 4; ++k)
    {
        const float f = static_cast<float>(k) * 0.25f;
        const float gx = gMin.x + f * gW;
        const float gy = valueToY(f);
        dl->AddLine(ImVec2(gx, gMin.y), ImVec2(gx, gMax.y), IM_COL32(45, 58, 72, 255));
        dl->AddLine(ImVec2(gMin.x, gy), ImVec2(gMax.x, gy), IM_COL32(45, 58, 72, 255));
    }

    // Spline key editing on the canvas (u = t / duration on the x axis).
    if (useSpline)
    {
        const ImGuiIO& io = ImGui::GetIO();
        const bool hovered = ImGui::IsItemHovered();
        int hoverKey = -1;
        float bestDist = 9.0f;
        for (size_t i = 0; i < cp.keys.size(); ++i)
        {
            const ImVec2 sp = keyToScreen(cp.keys[i]);
            const float d = std::hypot(sp.x - io.MousePos.x, sp.y - io.MousePos.y);
            if (d < bestDist)
            {
                bestDist = d;
                hoverKey = static_cast<int>(i);
            }
        }
        const float mouseU = std::clamp((io.MousePos.x - gMin.x) / gW, 0.0f, 1.0f);
        const float mouseV = std::clamp(yLo + (gMax.y - io.MousePos.y) / gH * (yHi - yLo), -1.0f, 2.0f);
        const int last = static_cast<int>(cp.keys.size()) - 1;
        const bool interiorHover = hoverKey > 0 && hoverKey < last;

        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && interiorHover)
            gState.dragKey = hoverKey;
        if (gState.dragKey > 0 && gState.dragKey < last)
        {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                ImVec2& k = cp.keys[static_cast<size_t>(gState.dragKey)];
                const float lo = cp.keys[static_cast<size_t>(gState.dragKey - 1)].x + 0.01f;
                const float hi = cp.keys[static_cast<size_t>(gState.dragKey + 1)].x - 0.01f;
                if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)
                {
                    k.x = std::clamp(mouseU, lo, std::max(lo, hi));
                    k.y = mouseV;
                    markSplineEdited(cp, now);
                }
            }
            else
            {
                gState.dragKey = -1;
            }
        }
        else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            gState.dragKey = -1;
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hoverKey < 0
            && static_cast<int>(cp.keys.size()) < game::EaseSpline::kMaxPoints && mouseU > 0.01f && mouseU < 0.99f)
        {
            auto pos = std::upper_bound(cp.keys.begin(), cp.keys.end(), mouseU,
                [](float u, const ImVec2& k) { return u < k.x; });
            const bool tooClose = (pos != cp.keys.end() && pos->x - mouseU < 0.01f)
                || (pos != cp.keys.begin() && mouseU - (pos - 1)->x < 0.01f);
            if (!tooClose)
            {
                cp.keys.insert(pos, ImVec2(mouseU, mouseV));
                markSplineEdited(cp, now);
            }
        }
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && interiorHover)
        {
            cp.keys.erase(cp.keys.begin() + hoverKey);
            gState.dragKey = -1;
            markSplineEdited(cp, now);
        }
        if (hovered && hoverKey >= 0)
        {
            const ImVec2& k = cp.keys[static_cast<size_t>(hoverKey)];
            ImGui::SetTooltip("u %.3f  (t %.3fs)\ny %.3f", k.x, k.x * cp.duration, k.y);
        }
    }

    // Throttled send while dragging, immediate send otherwise.
    if (cp.splinePendingSend && cp.splineSupported
        && (gState.dragKey < 0 || (now - cp.splineLastSend) > 0.12))
        sendSpline(client, gState.selectedName, cp, now);

    const game::EaseSpline spline = toEaseSpline(cp); // after this frame's key edits
    constexpr int kSamples = 128;
    std::vector<float> ys(kSamples + 1);
    std::vector<float> slopes(kSamples + 1);
    const float dur = std::max(cp.duration, 0.01f);
    const float dt = dur / static_cast<float>(kSamples);

    for (int i = 0; i <= kSamples; ++i)
    {
        const float t = static_cast<float>(i) * dt;
        ys[static_cast<size_t>(i)] = useSpline ? spline.evaluate(t / dur) : evalCurve(cp.kind, t, dur, cp.rate);
    }

    float peakSlope = 0.0f;
    float lateSlope = 0.0f;
    for (int i = 0; i <= kSamples; ++i)
    {
        float dy = 0.0f;
        if (i == 0)
            dy = (ys[1] - ys[0]) / dt;
        else if (i == kSamples)
            dy = (ys[kSamples] - ys[kSamples - 1]) / dt;
        else
            dy = (ys[static_cast<size_t>(i + 1)] - ys[static_cast<size_t>(i - 1)]) / (2.0f * dt);

        const float absSlope = std::fabs(dy);
        slopes[static_cast<size_t>(i)] = absSlope;
        peakSlope = std::max(peakSlope, absSlope);
        if (i >= (kSamples * 4) / 5)
            lateSlope = std::max(lateSlope, absSlope);
    }

    const float slopeScale = std::max({peakSlope, cp.maxRate > 0.0f ? cp.maxRate : 0.0f, 1.0f});

    // max_rate 기준선 표시
    if (cp.maxRate > 0.0f)
    {
        const float normMaxRate = std::clamp(cp.maxRate / slopeScale, 0.0f, 1.0f);
        const float refY = gMax.y - normMaxRate * gH;
        dl->AddLine(ImVec2(gMin.x, refY), ImVec2(gMax.x, refY), IM_COL32(235, 95, 95, 160), 1.0f);
    }

    std::vector<ImVec2> valuePts;
    std::vector<ImVec2> slopePts;
    valuePts.reserve(kSamples + 1);
    slopePts.reserve(kSamples + 1);

    std::vector<ImVec2> builtinPts;
    for (int i = 0; i <= kSamples; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(kSamples);
        const float x = gMin.x + u * gW;
        const float yVal = valueToY(ys[static_cast<size_t>(i)]);
        if (useSpline)
            builtinPts.emplace_back(x, valueToY(evalCurve(cp.kind, u * dur, dur, cp.rate)));
        const float ySlp = gMax.y - std::clamp(slopes[static_cast<size_t>(i)] / slopeScale, 0.0f, 1.0f) * gH;
        valuePts.emplace_back(x, yVal);
        slopePts.emplace_back(x, ySlp);
    }

    // 스플라인 사용 시 기본 곡선(흐린 선)과 비교
    if (useSpline && builtinPts.size() > 1)
        dl->AddPolyline(builtinPts.data(), static_cast<int>(builtinPts.size()), IM_COL32(120, 140, 160, 120), 1.2f, ImDrawFlags_None);

    // 진행률 곡선(실선)과 기울기 곡선(점선)
    dl->AddPolyline(valuePts.data(), static_cast<int>(valuePts.size()), IM_COL32(110, 224, 212, 255), 2.2f, ImDrawFlags_None);
    drawDashedPolyline(dl, slopePts, IM_COL32(246, 184, 92, 235), 1.6f, 6.0f, 4.0f);

    // 스플라인 제어점(끝점은 고정, 사각형)
    if (useSpline)
    {
        for (size_t i = 0; i < cp.keys.size(); ++i)
        {
            const ImVec2 sp = keyToScreen(cp.keys[i]);
            const bool pinned = (i == 0 || i + 1 == cp.keys.size());
            const bool active = static_cast<int>(i) == gState.dragKey;
            const ImU32 fill = active ? IM_COL32(255, 255, 255, 255) : IM_COL32(110, 224, 212, 255);
            if (pinned)
                dl->AddRectFilled(ImVec2(sp.x - 3.5f, sp.y - 3.5f), ImVec2(sp.x + 3.5f, sp.y + 3.5f), IM_COL32(150, 170, 185, 255));
            else
            {
                dl->AddCircleFilled(sp, 5.0f, fill);
                dl->AddCircle(sp, 5.0f, IM_COL32(18, 25, 34, 255), 0, 1.5f);
            }
        }
    }

    // 축 라벨
    dl->AddText(ImVec2(p0.x + 4.0f, valueToY(1.0f) - 6.0f), IM_COL32(165, 185, 200, 255), "1.0");
    dl->AddText(ImVec2(p0.x + 4.0f, valueToY(0.0f) - 10.0f), IM_COL32(165, 185, 200, 255), "0.0");
    dl->AddText(ImVec2(gMin.x, gMax.y + 3.0f), IM_COL32(165, 185, 200, 255), "0s");
    char durBuf[32];
    std::snprintf(durBuf, sizeof(durBuf), "%.2fs", dur);
    dl->AddText(ImVec2(gMax.x - 32.0f, gMax.y + 3.0f), IM_COL32(165, 185, 200, 255), durBuf);

    ImGui::TextColored(ImVec4(0.43f, 0.88f, 0.83f, 1.0f), useSpline ? "실선: 스플라인 진행률" : "실선: 진행률");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.96f, 0.72f, 0.36f, 1.0f), "점선: 기울기(최대 %.2f/s)", peakSlope);

    const bool overLimit = (cp.maxRate > 0.0f && peakSlope > cp.maxRate);
    ImGui::TextColored(overLimit ? ImVec4(0.95f, 0.38f, 0.38f, 1.0f) : ImVec4(0.75f, 0.82f, 0.88f, 1.0f),
        "후반(80~100%%) 최대 기울기: %.2f/s%s", lateSlope, overLimit ? "  [max_rate 초과]" : "");

    ImGui::End();
}
