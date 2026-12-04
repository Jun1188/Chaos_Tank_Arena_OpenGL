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
#include <chrono>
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

bool isValidUtf8(const std::string& text)
{
    std::size_t i = 0;
    while (i < text.size())
    {
        const unsigned char c = static_cast<unsigned char>(text[i]);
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
        if (extra > 0 && i + extra >= text.size())
            return false;
        for (std::size_t k = 1; k <= extra; ++k)
        {
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80)
                return false;
        }
        i += extra + 1;
    }
    return true;
}

std::string ensureUtf8(const std::string& text, unsigned codePage)
{
    if (text.empty() || isValidUtf8(text))
        return text;
    const UINT cp = codePage == 0 ? CP_ACP : codePage;
    const int wlen = MultiByteToWideChar(cp, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (wlen <= 0)
        return text;
    std::wstring wide(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(cp, 0, text.data(), static_cast<int>(text.size()), wide.data(), wlen);
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return text;
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, out.data(), len, nullptr, nullptr);
    return out;
}

namespace
{
// Older game builds (compiled without /utf-8) write Korean desc/log strings in CP949. Repair them in place
// so every label reaches ImGui as UTF-8.
void repairStrings(game::json::Value& v)
{
    switch (v.type)
    {
    case game::json::Value::Type::String:
        v.s = ensureUtf8(v.s);
        break;
    case game::json::Value::Type::Array:
        for (auto& item : v.arr)
            repairStrings(item);
        break;
    case game::json::Value::Type::Object:
        for (auto& [key, item] : v.obj)
        {
            key = ensureUtf8(key);
            repairStrings(item);
        }
        break;
    default:
        break;
    }
}

// Highest seq already present in a live/ file, so a restarted editor keeps counting upward and the game
// (which only applies larger seq values) does not ignore its first writes.
int existingSeq(const std::filesystem::path& path)
{
    std::string text;
    game::json::Value doc;
    if (!readTextFile(path, text) || !game::json::parse(text, doc) || !doc.isObject())
        return 0;
    const double seq = doc.num("seq", 0.0);
    return seq > 0.0 && seq < 2.0e9 ? static_cast<int>(seq) : 0;
}
} // namespace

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
    tuningSeq_ = existingSeq(tuningPath_);
    commandSeq_ = existingSeq(commandsPath_);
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
    repairStrings(parsed);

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
    fileAgeAtReceipt_ = std::max(0.0,
        std::chrono::duration<double>(std::filesystem::file_time_type::clock::now() - writeTime).count());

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

void LiveClient::setCurveSpline(const std::string& name, game::json::Value spec)
{
    curveSplines_[name] = std::move(spec);
    writeTuning();
}

void LiveClient::sendCommand(game::json::Value cmd)
{
    if (!cmd.isObject())
        return;

    if (cmd.str("op") == "reset_params")
    {
        tuningParams_.clear();
        curveSplines_.clear();
    }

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
    if (!curveSplines_.empty())
    {
        game::json::Value curves = game::json::Value::object();
        for (const auto& [k, v] : curveSplines_)
            curves[k] = v;
        root["curves"] = std::move(curves);
    }

    atomicWriteText(tuningPath_, game::json::dump(root, 2) + "\n");
}
