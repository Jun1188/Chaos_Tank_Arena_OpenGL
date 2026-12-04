// Live Editor 파일 기반 통신 클라이언트(live/telemetry.json, tuning.json, commands.json) 선언
#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <string>

#if __has_include("game/MiniJson.h")
#include "game/MiniJson.h"
#else
#include "../../../src/game/MiniJson.h"
#endif

// UTF-8 텍스트를 .tmp 파일에 쓴 뒤 MoveFileExW(REPLACE_EXISTING)로 원자 교체한다.
bool atomicWriteText(const std::filesystem::path& path, const std::string& utf8Text);

// 파일을 예외 없이 읽어 out에 채운다. 실패 시 false를 반환한다.
bool readTextFile(const std::filesystem::path& path, std::string& out);

// Returns true when `text` is well-formed UTF-8.
bool isValidUtf8(const std::string& text);
// Keeps valid UTF-8 as is; otherwise decodes `text` with `codePage` (0 = CP_ACP, e.g. CP949) and re-encodes
// it as UTF-8. Used for telemetry written by game builds without /utf-8 and for MSBuild console output.
std::string ensureUtf8(const std::string& text, unsigned codePage = 0);

class LiveClient
{
public:
    static constexpr int kHistorySize = 600;
    static constexpr double kDefaultTelemetryStaleSeconds = 1.5;

    LiveClient();

    void poll(double now);

    const game::json::Value& telemetry() const { return telemetry_; }
    bool hasTelemetry() const { return hasTelemetry_; }
    int telemetrySeq() const { return lastTelemetrySeq_; }
    double lastTelemetryAge(double now) const;
    double telemetryFileAge(double now) const { return lastTelemetryAge(now) + fileAgeAtReceipt_; }
    bool isConnected(double now) const { return hasTelemetry_ && lastTelemetryAge(now) < kDefaultTelemetryStaleSeconds; }
    double currentTime() const { return lastNow_; }

    void setParam(const std::string& name, double value);
    // Sends a time-easing spline for curve `name` in tuning.json "curves" (docs/editor/LIVE_PROTOCOL.md).
    // Pass a spec with an empty "points" array to clear it (the game falls back to its built-in curve).
    void setCurveSpline(const std::string& name, game::json::Value spec);
    void sendCommand(game::json::Value cmd);

    const float* fpsHistory() const { return fpsHistory_.data(); }
    const float* frameMsHistory() const { return frameMsHistory_.data(); }
    int historyCount() const { return historyCount_; }
    int historyOffset() const { return historyCount_ < kHistorySize ? 0 : historyHead_; }

private:
    void pushHistory(float fps, float avgMs);
    void writeTuning();

    std::filesystem::path liveDir_{"live"};
    std::filesystem::path telemetryPath_{"live/telemetry.json"};
    std::filesystem::path tuningPath_{"live/tuning.json"};
    std::filesystem::path commandsPath_{"live/commands.json"};

    game::json::Value telemetry_{game::json::Value::object()};
    bool hasTelemetry_{false};
    bool hasWriteTime_{false};
    std::filesystem::file_time_type lastWriteTime_{};
    int lastTelemetrySeq_{-1};
    double lastPollTime_{-1.0};
    double lastTelemetryRecvTime_{0.0};
    double fileAgeAtReceipt_{0.0};
    double lastNow_{0.0};

    int tuningSeq_{0};
    std::map<std::string, double> tuningParams_;
    std::map<std::string, game::json::Value> curveSplines_;
    int commandSeq_{0};

    std::array<float, kHistorySize> fpsHistory_{};
    std::array<float, kHistorySize> frameMsHistory_{};
    int historyCount_{0};
    int historyHead_{0};
};
