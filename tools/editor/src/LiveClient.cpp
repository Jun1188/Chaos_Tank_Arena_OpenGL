// Live Editor 파일 기반 통신 클라이언트 구현 및 Windows 원자적 파일 쓰기 유틸리티
#include "LiveClient.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <fstream>
#include <sstream>

bool atomicWriteText(const std::filesystem::path& path, const std::string& utf8Text)
{
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec)
            return false;
    }

    std::filesystem::path tmpPath = path;
    tmpPath += ".tmp";

    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;
        out.write(utf8Text.data(), static_cast<std::streamsize>(utf8Text.size()));
        out.flush();
        if (!out.good())
            return false;
    }

    const std::wstring srcW = tmpPath.wstring();
    const std::wstring dstW = path.wstring();
    if (!MoveFileExW(srcW.c_str(), dstW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
}

bool readTextFile(const std::filesystem::path& path, std::string& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad())
        return false;
    out = ss.str();
    return true;
}

LiveClient::LiveClient()
{
    std::error_code ec;
    std::filesystem::create_directories(liveDir_, ec);
}

void LiveClient::poll(double now)
{
    lastNow_ = now;
    if (lastPollTime_ >= 0.0 && (now - lastPollTime_) < 0.25)
        return;
    lastPollTime_ = now;

    std::error_code ec;
    const auto writeTime = std::filesystem::last_write_time(telemetryPath_, ec);
    if (ec)
        return;
    if (hasWriteTime_ && writeTime == lastWriteTime_)
        return;

    std::string text;
    if (!readTextFile(telemetryPath_, text))
        return;

    game::json::Value parsed;
    if (!game::json::parse(text, parsed) || !parsed.isObject())
        return; // 파싱 실패 시 이전 값 유지

    const int seq = static_cast<int>(parsed.num("seq", -1.0));
    // 정상 동작에서는 seq가 증가할 때만 반영하되, 게임 재시작으로 연결이 끊겼던 경우 seq 초기화를 허용한다.
    const bool reconnectedAfterRestart = hasTelemetry_ && (now - lastTelemetryRecvTime_) > 2.0 && seq >= 0 && seq != lastTelemetrySeq_;
    if (hasTelemetry_ && seq <= lastTelemetrySeq_ && !reconnectedAfterRestart)
    {
        lastWriteTime_ = writeTime;
        hasWriteTime_ = true;
        return;
    }

    telemetry_ = std::move(parsed);
    lastTelemetrySeq_ = seq;
    lastWriteTime_ = writeTime;
    hasWriteTime_ = true;
    hasTelemetry_ = true;
    lastTelemetryRecvTime_ = now;

    if (const auto* frame = telemetry_.find("frame"); frame && frame->isObject())
    {
        const float fps = static_cast<float>(frame->num("fps", 0.0));
        const float avgMs = static_cast<float>(frame->num("avg_ms", 0.0));
        pushHistory(fps, avgMs);
    }
}

double LiveClient::lastTelemetryAge(double now) const
{
    if (!hasTelemetry_)
        return 1e9;
    return std::max(0.0, now - lastTelemetryRecvTime_);
}

void LiveClient::setParam(const std::string& name, double value)
{
    tuningParams_[name] = value;
    writeTuning();
}

void LiveClient::sendCommand(game::json::Value cmd)
{
    if (!cmd.isObject())
        return;

    if (cmd.str("op") == "reset_params")
        tuningParams_.clear();

    ++commandSeq_;
    game::json::Value root = game::json::Value::object();
    root["protocol"] = 1;
    root["seq"] = commandSeq_;
    game::json::Value commands = game::json::Value::array();
    commands.push(std::move(cmd));
    root["commands"] = std::move(commands);

    atomicWriteText(commandsPath_, game::json::dump(root, 2) + "\n");
}

void LiveClient::pushHistory(float fps, float avgMs)
{
    fpsHistory_[static_cast<size_t>(historyHead_)] = fps;
    frameMsHistory_[static_cast<size_t>(historyHead_)] = avgMs;
    historyHead_ = (historyHead_ + 1) % kHistorySize;
    if (historyCount_ < kHistorySize)
        ++historyCount_;
}

void LiveClient::writeTuning()
{
    ++tuningSeq_;
    game::json::Value root = game::json::Value::object();
    root["protocol"] = 1;
    root["seq"] = tuningSeq_;
    game::json::Value params = game::json::Value::object();
    for (const auto& [k, v] : tuningParams_)
        params[k] = v;
    root["params"] = std::move(params);

    atomicWriteText(tuningPath_, game::json::dump(root, 2) + "\n");
}
