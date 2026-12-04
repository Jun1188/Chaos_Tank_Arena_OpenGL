#include "PerfWarnings.h"

#include "LiveClient.h"
#include "RepoRoot.h"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <deque>
#include <fstream>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>

namespace
{
constexpr double kDefaultLowFps = 45.0;
constexpr double kDefaultLowFpsSeconds = 1.0;
constexpr double kDefaultP95Ms = 25.0;
constexpr double kDefaultSpikeMs = 50.0;
constexpr int kDefaultPhysicsTicks = 4;
constexpr std::size_t kRecentWarningLimit = 8;

using game::json::Value;
using Reading = std::optional<double>;

enum class Limit
{
    Below,
    Above,
    AtOrAbove,
};

struct WarningRule
{
    const char* metric;
    const char* label;
    double threshold;
    Limit limit{Limit::Above};
    std::optional<double> since;
    double peak{0.0};
    bool active{false};
};

struct RecentWarning
{
    std::string text;
    bool entering;
};

std::array<WarningRule, 4> frameRules{{
    {"fps", "낮은 FPS", kDefaultLowFps, Limit::Below},
    {"p95_ms", "높은 프레임 p95", kDefaultP95Ms},
    {"max_ms", "프레임 스파이크", kDefaultSpikeMs},
    {"physics_ticks", "과다 물리 틱", kDefaultPhysicsTicks},
}};
WarningRule staleRule{"telemetry_age_s", "텔레메트리 미갱신", LiveClient::kDefaultTelemetryStaleSeconds, Limit::AtOrAbove};
double lowFpsSeconds = kDefaultLowFpsSeconds;
std::optional<double> monitorStarted;
std::optional<int> lastSampleSeq;
std::deque<RecentWarning> recentWarnings;
bool logWriteFailed = false;

Reading number(const Value* object, const char* key)
{
    const auto* field = object && object->isObject() ? object->find(key) : nullptr;
    if (field && field->isNumber() && std::isfinite(field->n))
        return field->n;
    return std::nullopt;
}

void appendContext(std::ostream& line, const LiveClient& client)
{
    if (!client.hasTelemetry())
    {
        line << " context=unavailable";
        return;
    }

    const auto& telemetry = client.telemetry();
    const auto* frame = telemetry.find("frame");
    line << " seq=" << client.telemetrySeq();
    for (const char* key : {"fps", "avg_ms", "p95_ms", "max_ms", "physics_ticks", "time_scale"})
    {
        if (const auto value = number(frame, key))
            line << ' ' << key << '=' << *value;
    }

    if (const auto* entities = telemetry.find("entities"); entities && entities->isArray())
        line << " entities=" << entities->arr.size();
    else if (const auto count = number(telemetry.find("counters"), "entities"))
        line << " entities=" << *count;
}

bool appendLog(const std::tm& local, const std::string& line)
{
    const auto root = findRepoRoot();
    if (root.empty())
        return false;

    const auto folder = root / "log";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error)
        return false;

    std::ostringstream name;
    name << "perf-warnings-" << std::put_time(&local, "%Y-%m-%d") << ".log";
    std::ofstream file(folder / name.str(), std::ios::binary | std::ios::app | std::ios::ate);
    if (!file)
        return false;
    if (file.tellp() == std::streampos(0))
        file << "\xEF\xBB\xBF";
    file << line << '\n';
    file.close();
    return !file.fail();
}

void recordWarning(const LiveClient& client, const WarningRule& rule, bool entering,
    Reading value, double duration, const char* reason)
{
    const std::time_t clockTime = std::time(nullptr);
    std::tm local{};
    const bool validTime = localtime_s(&local, &clockTime) == 0;
    const char* comparison = rule.limit == Limit::Below ? "<" : (rule.limit == Limit::Above ? ">" : ">=");

    std::ostringstream line;
    line.imbue(std::locale::classic());
    line << std::put_time(&local, "%Y-%m-%d %H:%M:%S")
         << (entering ? " ENTER" : " END")
         << " metric=" << rule.metric << " value=" << std::fixed << std::setprecision(2);
    if (value)
        line << *value;
    else
        line << "unavailable";
    line << " danger_if=" << comparison << rule.threshold << " duration_s=" << duration;
    if (!entering)
        line << " peak=" << rule.peak << " reason=" << reason;
    line << " snapshot";
    appendContext(line, client);
    logWriteFailed = !validTime || !appendLog(local, line.str());

    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::put_time(&local, "%H:%M:%S") << ' ' << rule.label
         << (entering ? " 시작" : " 종료") << " · " << std::fixed << std::setprecision(2);
    if (entering)
        text << *value;
    else
        text << "최악 " << rule.peak << " · " << duration << "초";
    recentWarnings.push_front({text.str(), entering});
    if (recentWarnings.size() > kRecentWarningLimit)
        recentWarnings.pop_back();
}

void observe(const LiveClient& client, WarningRule& rule, Reading value,
    double now, double holdSeconds = 0.0, const char* endReason = "recovered")
{
    const bool below = rule.limit == Limit::Below;
    const bool dangerous = value && (below ? *value < rule.threshold
        : (*value > rule.threshold || (rule.limit == Limit::AtOrAbove && *value == rule.threshold)));
    if (!dangerous)
    {
        if (rule.active)
            recordWarning(client, rule, false, value, now - *rule.since, endReason);
        rule.active = false;
        rule.since.reset();
        return;
    }

    if (!rule.since)
    {
        rule.since = now;
        rule.peak = *value;
    }
    rule.peak = below ? std::min(rule.peak, *value) : std::max(rule.peak, *value);
    if (!rule.active && now - *rule.since >= holdSeconds)
    {
        rule.active = true;
        recordWarning(client, rule, true, value, now - *rule.since, nullptr);
    }
}

void inputThreshold(const char* label, double& threshold, double minimum)
{
    double value = threshold;
    if (ImGui::InputDouble(label, &value, 0.0, 0.0, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue)
        && std::isfinite(value) && value >= minimum)
        threshold = value;
}
} // namespace

void updatePerfWarnings(const LiveClient& client)
{
    const double now = client.currentTime();
    if (!monitorStarted)
        monitorStarted = now;

    const double age = client.hasTelemetry() ? client.telemetryFileAge(now) : now - *monitorStarted;
    const bool stale = age >= staleRule.threshold;
    observe(client, staleRule, age, now, 0.0, "telemetry_resumed");

    if (stale)
    {
        for (auto& rule : frameRules)
            observe(client, rule, std::nullopt, now, 0.0, "telemetry_stale");
        lastSampleSeq.reset();
        return;
    }

    if (!client.hasTelemetry() || lastSampleSeq == client.telemetrySeq())
        return;

    lastSampleSeq = client.telemetrySeq();
    const auto* frame = client.telemetry().find("frame");
    for (auto& rule : frameRules)
    {
        const auto value = number(frame, rule.metric);
        observe(client, rule, value, now, rule.limit == Limit::Below ? lowFpsSeconds : 0.0,
            value ? "recovered" : "metric_unavailable");
    }
}

void drawPerfWarnings()
{
    const auto activeCount = std::count_if(frameRules.begin(), frameRules.end(),
        [](const WarningRule& rule) { return rule.active; }) + static_cast<int>(staleRule.active);
    if (activeCount != 0)
        ImGui::TextColored(ImVec4(1.0f, 0.43f, 0.29f, 1.0f), "활성 경고 %d개", static_cast<int>(activeCount));
    else
        ImGui::TextDisabled("활성 경고 없음");

    if (ImGui::CollapsingHeader("경고 기준"))
    {
        ImGui::TextDisabled("값을 입력한 뒤 Enter를 누르세요.");
        inputThreshold("최소 FPS", frameRules[0].threshold, 0.01);
        inputThreshold("낮은 FPS 지속 시간 (초)", lowFpsSeconds, 0.0);
        inputThreshold("프레임 p95 한도 (ms)", frameRules[1].threshold, 0.01);
        inputThreshold("최대 프레임 시간 한도 (ms)", frameRules[2].threshold, 0.01);
        int ticks = static_cast<int>(frameRules[3].threshold);
        if (ImGui::InputInt("프레임당 물리 틱 한도", &ticks, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue)
            && ticks >= 0)
            frameRules[3].threshold = ticks;
        inputThreshold("텔레메트리 미갱신 한도 (초)", staleRule.threshold, 0.01);
    }

    if (logWriteFailed)
        ImGui::TextColored(ImVec4(1.0f, 0.43f, 0.29f, 1.0f), "경고 로그 파일에 쓰지 못했습니다.");

    if (ImGui::CollapsingHeader("최근 경고", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (recentWarnings.empty())
            ImGui::TextDisabled("기록된 경고 없음");

        for (const auto& warning : recentWarnings)
        {
            const ImVec4 color = warning.entering ? ImVec4(1.0f, 0.64f, 0.30f, 1.0f) : ImVec4(0.43f, 0.87f, 0.61f, 1.0f);
            ImGui::TextColored(color, "%s", warning.text.c_str());
        }
    }
}
