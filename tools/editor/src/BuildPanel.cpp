// 아레나 재컴파일 패널: 편집 저장 -> quit_game -> 게임 종료 대기 -> MSBuild(백그라운드 스레드) -> 성공 시 게임 재실행
#include "LiveClient.h"
#include "Panels.h"
#include "RepoRoot.h"

#include "imgui.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
namespace fs = std::filesystem;

constexpr const wchar_t* kGameExeName = L"ChaosTankArena.exe";
constexpr const wchar_t* kGameProject = L"ChaosTankArena.vcxproj";
constexpr DWORD kExitTimeoutMs = 20000;
constexpr DWORD kUnlockTimeoutMs = 10000;
constexpr const char* kConfigs[] = {"Debug", "Release"};

enum class Phase : int
{
    Idle,
    WaitingForExit,
    LocatingMsBuild,
    Building,
    Launching,
    Succeeded,
    Failed,
    Cancelled,
};

enum class Level : int
{
    Info,
    Warning,
    Error,
    Step,
};

struct LogLine
{
    std::string text;
    Level level{Level::Info};
};

struct BuildJob
{
    std::mutex mutex;
    std::vector<LogLine> lines;
    std::string summary;
    int errors{0};
    int warnings{0};
    HANDLE child{nullptr}; // running MSBuild process, terminated on cancel (guarded by mutex)
    std::atomic<int> phase{static_cast<int>(Phase::Idle)};
    std::atomic<bool> cancel{false};
    std::thread worker;
};

struct UiState
{
#ifdef _DEBUG
    int configIndex{0};
#else
    int configIndex{1};
#endif
    bool errorsOnly{false};
    bool autoScroll{true};
    size_t lastLineCount{0};
};

BuildJob gJob;
UiState gUi;

Phase phase()
{
    return static_cast<Phase>(gJob.phase.load());
}

void setPhase(Phase p)
{
    gJob.phase.store(static_cast<int>(p));
}

bool isRunning()
{
    const Phase p = phase();
    return p == Phase::WaitingForExit || p == Phase::LocatingMsBuild || p == Phase::Building || p == Phase::Launching;
}

const char* phaseLabel(Phase p)
{
    switch (p)
    {
    case Phase::Idle: return "대기";
    case Phase::WaitingForExit: return "게임 종료 대기 중";
    case Phase::LocatingMsBuild: return "MSBuild 찾는 중";
    case Phase::Building: return "빌드 중";
    case Phase::Launching: return "게임 실행 중";
    case Phase::Succeeded: return "완료(게임 재실행)";
    case Phase::Failed: return "실패";
    case Phase::Cancelled: return "취소됨";
    }
    return "";
}

ImVec4 phaseColor(Phase p)
{
    switch (p)
    {
    case Phase::Succeeded: return ImVec4(0.36f, 0.88f, 0.48f, 1.0f);
    case Phase::Failed: return ImVec4(0.95f, 0.40f, 0.38f, 1.0f);
    case Phase::Cancelled: return ImVec4(0.85f, 0.75f, 0.45f, 1.0f);
    case Phase::Idle: return ImVec4(0.70f, 0.76f, 0.82f, 1.0f);
    default: return ImVec4(0.98f, 0.80f, 0.32f, 1.0f);
    }
}

std::string toUtf8(const fs::path& path)
{
    const std::u8string u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

std::wstring lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

Level classify(const std::string& line)
{
    std::string l = line;
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (l.find(": error ") != std::string::npos || l.find(": fatal error ") != std::string::npos
        || l.find("error msb") != std::string::npos || l.find(" error lnk") != std::string::npos)
        return Level::Error;
    if (l.find(": warning ") != std::string::npos)
        return Level::Warning;
    return Level::Info;
}

void appendLog(std::string text, Level level)
{
    std::lock_guard<std::mutex> lock(gJob.mutex);
    if (level == Level::Error)
        ++gJob.errors;
    else if (level == Level::Warning)
        ++gJob.warnings;
    gJob.lines.push_back({std::move(text), level});
}

void setSummary(std::string text)
{
    std::lock_guard<std::mutex> lock(gJob.mutex);
    gJob.summary = std::move(text);
}

fs::path exeDirectory()
{
    std::wstring buf(MAX_PATH, L'\0');
    for (;;)
    {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0)
            return {};
        if (n < buf.size())
        {
            buf.resize(n);
            break;
        }
        buf.resize(buf.size() * 2);
    }
    return fs::path(buf).parent_path();
}

} // namespace

// The editor normally runs with the repository root as working directory (LocalDebuggerWorkingDirectory).
// When started from build/x64/<config>/ directly, walk up from the executable instead.
fs::path findRepoRoot()
{
    std::error_code ec;
    std::vector<fs::path> starts;
    starts.push_back(fs::current_path(ec));
    starts.push_back(exeDirectory());
    for (fs::path dir : starts)
    {
        for (int depth = 0; depth < 6 && !dir.empty(); ++depth)
        {
            if (fs::exists(dir / kGameProject, ec))
                return dir.lexically_normal();
            const fs::path parent = dir.parent_path();
            if (parent == dir)
                break;
            dir = parent;
        }
    }
    return {};
}

namespace
{
// Running ChaosTankArena.exe instances built from this repository (image path under <root>/build).
std::vector<HANDLE> findGameProcesses(const fs::path& root)
{
    std::vector<HANDLE> result;
    const std::wstring buildPrefix = lower((root / L"build").make_preferred().wstring());
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return result;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry))
    {
        if (_wcsicmp(entry.szExeFile, kGameExeName) != 0)
            continue;
        HANDLE proc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!proc)
            continue;
        std::wstring image(1024, L'\0');
        DWORD size = static_cast<DWORD>(image.size());
        bool ours = false;
        if (QueryFullProcessImageNameW(proc, 0, image.data(), &size))
        {
            image.resize(size);
            ours = lower(fs::path(image).lexically_normal().make_preferred().wstring()).rfind(buildPrefix, 0) == 0;
        }
        if (ours)
            result.push_back(proc);
        else
            CloseHandle(proc);
    }
    CloseHandle(snap);
    return result;
}

// Runs a console program with stdout/stderr redirected and reports each output line. Uses PeekNamedPipe
// polling so that MSBuild worker nodes holding an inherited pipe handle cannot block the reader.
bool runCaptured(const std::wstring& commandLine, const fs::path& cwd, unsigned codePage, bool trackForCancel,
    const std::function<void(const std::string&)>& onLine, DWORD& exitCode)
{
    exitCode = static_cast<DWORD>(-1);
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0))
        return false;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE nulIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nulIn != INVALID_HANDLE_VALUE ? nulIn : nullptr;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = commandLine; // CreateProcessW may modify the buffer
    const std::wstring dir = cwd.wstring();
    const BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
        dir.empty() ? nullptr : dir.c_str(), &si, &pi);
    CloseHandle(writePipe);
    if (nulIn != INVALID_HANDLE_VALUE)
        CloseHandle(nulIn);
    if (!created)
    {
        CloseHandle(readPipe);
        return false;
    }
    CloseHandle(pi.hThread);
    if (trackForCancel)
    {
        std::lock_guard<std::mutex> lock(gJob.mutex);
        gJob.child = pi.hProcess;
        if (gJob.cancel.load())
            TerminateProcess(pi.hProcess, 1);
    }

    std::string pending;
    const auto flushLines = [&](bool all) {
        size_t start = 0;
        for (size_t nl = pending.find('\n'); nl != std::string::npos; nl = pending.find('\n', start))
        {
            std::string line = pending.substr(start, nl - start);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            onLine(ensureUtf8(line, codePage));
            start = nl + 1;
        }
        pending.erase(0, start);
        if (all && !pending.empty())
        {
            onLine(ensureUtf8(pending, codePage));
            pending.clear();
        }
    };

    char buf[4096];
    for (;;)
    {
        DWORD avail = 0;
        if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr))
            break; // all writers closed
        if (avail > 0)
        {
            DWORD got = 0;
            if (!ReadFile(readPipe, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) || got == 0)
                break;
            pending.append(buf, got);
            flushLines(false);
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0)
        {
            if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0)
                break;
        }
    }
    flushLines(true);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exitCode);
    if (trackForCancel)
    {
        std::lock_guard<std::mutex> lock(gJob.mutex);
        gJob.child = nullptr;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(readPipe);
    return true;
}

std::wstring quote(const std::wstring& s)
{
    return L"\"" + s + L"\"";
}

// MSBuild via vswhere ("Visual Studio Installer"); falls back to an msbuild.exe on PATH.
fs::path locateMsBuild()
{
    std::error_code ec;
    std::wstring programFilesX86 = L"C:\\Program Files (x86)";
    if (const wchar_t* env = _wgetenv(L"ProgramFiles(x86)"); env && *env)
        programFilesX86 = env;
    const fs::path vswhere = fs::path(programFilesX86) / L"Microsoft Visual Studio" / L"Installer" / L"vswhere.exe";
    if (fs::exists(vswhere, ec))
    {
        std::vector<std::string> found;
        DWORD exitCode = 0;
        const std::wstring cmd = quote(vswhere.wstring())
            + L" -latest -prerelease -products * -requires Microsoft.Component.MSBuild"
              L" -find MSBuild\\**\\Bin\\MSBuild.exe -utf8";
        runCaptured(cmd, {}, CP_UTF8, false, [&](const std::string& line) {
            if (!line.empty())
                found.push_back(line);
        }, exitCode);
        for (const std::string& line : found)
        {
            const fs::path p(std::u8string(line.begin(), line.end()));
            if (fs::exists(p, ec))
                return p;
        }
    }
    wchar_t buf[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"MSBuild.exe", nullptr, MAX_PATH, buf, nullptr) > 0)
        return fs::path(buf);
    return {};
}

// The linker cannot overwrite the exe while Windows still holds it after the process ended.
bool waitForUnlocked(const fs::path& exe)
{
    std::error_code ec;
    if (!fs::exists(exe, ec))
        return true;
    const ULONGLONG deadline = GetTickCount64() + kUnlockTimeoutMs;
    while (!gJob.cancel.load())
    {
        HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            CloseHandle(h);
            return true;
        }
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED)
            return true; // nothing we can wait for; let the linker report it
        if (GetTickCount64() > deadline)
            return false;
        Sleep(200);
    }
    return false;
}

struct JobConfig
{
    fs::path root;
    std::string configuration;
    std::vector<HANDLE> gameProcesses; // owned by the worker
};

void runJob(JobConfig job)
{
    const auto closeAll = [&job]() {
        for (HANDLE h : job.gameProcesses)
            CloseHandle(h);
        job.gameProcesses.clear();
    };
    const auto cancelled = [&]() {
        if (!gJob.cancel.load())
            return false;
        closeAll();
        appendLog("사용자가 취소했습니다.", Level::Step);
        setSummary("취소됨");
        setPhase(Phase::Cancelled);
        return true;
    };

    // 1) Wait for the running game to close its window and exit.
    setPhase(Phase::WaitingForExit);
    if (!job.gameProcesses.empty())
        appendLog("게임 종료 대기 중 (quit_game 전송됨)...", Level::Step);
    const ULONGLONG deadline = GetTickCount64() + kExitTimeoutMs;
    for (HANDLE h : job.gameProcesses)
    {
        while (WaitForSingleObject(h, 100) == WAIT_TIMEOUT)
        {
            if (cancelled())
                return;
            if (GetTickCount64() > deadline)
            {
                closeAll();
                appendLog("게임이 20초 안에 종료되지 않았습니다. quit_game을 지원하지 않는 이전 빌드일 수 있습니다. "
                          "게임 창을 직접 닫은 뒤 다시 시도하세요.", Level::Error);
                setSummary("게임 종료 대기 시간 초과");
                setPhase(Phase::Failed);
                return;
            }
        }
    }
    closeAll();

    const fs::path exe = job.root / L"build" / L"x64" / fs::path(job.configuration) / kGameExeName;
    if (!waitForUnlocked(exe))
    {
        if (cancelled())
            return;
        appendLog("실행 파일이 아직 잠겨 있습니다: " + toUtf8(exe), Level::Error);
        setSummary("실행 파일 잠김");
        setPhase(Phase::Failed);
        return;
    }
    if (cancelled())
        return;

    // 2) Locate MSBuild.
    setPhase(Phase::LocatingMsBuild);
    const fs::path msbuild = locateMsBuild();
    if (msbuild.empty())
    {
        appendLog("MSBuild.exe를 찾지 못했습니다. Visual Studio(C++ 데스크톱 개발)와 vswhere.exe 설치를 확인하세요.",
            Level::Error);
        setSummary("MSBuild 없음");
        setPhase(Phase::Failed);
        return;
    }
    appendLog("MSBuild: " + toUtf8(msbuild), Level::Step);
    if (cancelled())
        return;

    // 3) Build. Generate-ArenaMap.ps1 runs as a custom build step and re-embeds assets/maps/arena.json.
    setPhase(Phase::Building);
    const fs::path project = job.root / kGameProject;
    const std::wstring config(job.configuration.begin(), job.configuration.end());
    const std::wstring cmd = quote(msbuild.wstring()) + L" " + quote(project.wstring())
        + L" -nologo -m -nodeReuse:false -v:minimal -p:Configuration=" + config + L" -p:Platform=x64";
    appendLog("빌드 시작: ChaosTankArena " + job.configuration + "|x64", Level::Step);
    DWORD exitCode = 0;
    const auto started = std::chrono::steady_clock::now();
    if (!runCaptured(cmd, job.root, CP_OEMCP, true, [](const std::string& line) { appendLog(line, classify(line)); },
            exitCode))
    {
        appendLog("MSBuild를 실행하지 못했습니다.", Level::Error);
        setSummary("MSBuild 실행 실패");
        setPhase(Phase::Failed);
        return;
    }
    if (cancelled())
        return;
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (exitCode != 0)
    {
        int errors = 0;
        {
            std::lock_guard<std::mutex> lock(gJob.mutex);
            errors = gJob.errors;
        }
        appendLog("빌드 실패 (종료 코드 " + std::to_string(static_cast<long>(exitCode)) + "). 게임을 다시 실행하지 않습니다.",
            Level::Error);
        setSummary("빌드 실패: 오류 " + std::to_string(errors) + "개");
        setPhase(Phase::Failed);
        return;
    }
    char buf[96];
    std::snprintf(buf, sizeof(buf), "빌드 성공 (%.1f초)", seconds);
    appendLog(buf, Level::Step);

    // 4) Relaunch with the repository root as working directory (assets/, live/ are relative to it).
    setPhase(Phase::Launching);
    std::wstring launchCmd = quote(exe.wstring());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const std::wstring dir = job.root.wstring();
    if (!CreateProcessW(exe.c_str(), launchCmd.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr,
            dir.c_str(), &si, &pi))
    {
        appendLog("게임 실행 실패: " + toUtf8(exe) + " (오류 " + std::to_string(GetLastError()) + ")", Level::Error);
        setSummary("빌드 성공, 실행 실패");
        setPhase(Phase::Failed);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    appendLog("게임을 다시 실행했습니다: " + toUtf8(exe), Level::Step);
    setSummary(buf);
    setPhase(Phase::Succeeded);
}

void requestCancel()
{
    gJob.cancel.store(true);
    std::lock_guard<std::mutex> lock(gJob.mutex);
    if (gJob.child)
        TerminateProcess(gJob.child, 1);
}

void copyLogToClipboard()
{
    std::string all;
    {
        std::lock_guard<std::mutex> lock(gJob.mutex);
        for (const LogLine& l : gJob.lines)
        {
            all += l.text;
            all += '\n';
        }
    }
    ImGui::SetClipboardText(all.c_str());
}
} // namespace

void requestArenaRecompile(LiveClient& client)
{
    if (isRunning())
        return;
    if (gJob.worker.joinable())
        gJob.worker.join();
    {
        std::lock_guard<std::mutex> lock(gJob.mutex);
        gJob.lines.clear();
        gJob.summary.clear();
        gJob.errors = 0;
        gJob.warnings = 0;
        gJob.child = nullptr;
    }
    gJob.cancel.store(false);
    gUi.lastLineCount = 0;
    ImGui::SetWindowFocus("아레나 빌드###BuildPanel");

    const fs::path root = findRepoRoot();
    if (root.empty())
    {
        appendLog("저장소 루트(ChaosTankArena.vcxproj)를 찾지 못했습니다. 에디터 작업 디렉터리를 저장소 루트로 두세요.",
            Level::Error);
        setSummary("저장소 루트 없음");
        setPhase(Phase::Failed);
        return;
    }
    appendLog("저장소: " + toUtf8(root), Level::Step);

    // Save pending editor edits first; the rebuild embeds assets/maps/arena.json into the executable.
    if (!mapPanelSavePending() || !btPanelSavePending())
    {
        appendLog("편집 내용 저장에 실패해 재컴파일을 중단했습니다.", Level::Error);
        setSummary("저장 실패");
        setPhase(Phase::Failed);
        return;
    }
    appendLog("편집 내용 저장 완료 (맵·BT)", Level::Step);

    JobConfig job;
    job.root = root;
    job.configuration = kConfigs[std::clamp(gUi.configIndex, 0, 1)];
    job.gameProcesses = findGameProcesses(root);
    if (!job.gameProcesses.empty() || client.isConnected(client.currentTime()))
    {
        game::json::Value cmd = game::json::Value::object();
        cmd["op"] = "quit_game";
        client.sendCommand(std::move(cmd));
        appendLog("quit_game 전송 (실행 중인 게임 " + std::to_string(job.gameProcesses.size()) + "개)", Level::Step);
    }

    setPhase(Phase::WaitingForExit);
    gJob.worker = std::thread(runJob, std::move(job));
}

void shutdownBuildPanel()
{
    if (isRunning())
        requestCancel();
    if (gJob.worker.joinable())
        gJob.worker.join();
}

void drawRecompileMenuItem(LiveClient& client)
{
    const bool running = isRunning();
    ImGui::BeginDisabled(running);
    if (ImGui::SmallButton("아레나 재컴파일"))
        requestArenaRecompile(client);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("맵·BT 편집을 저장하고 게임을 종료한 뒤 %s|x64로 다시 빌드해 실행합니다.",
            kConfigs[std::clamp(gUi.configIndex, 0, 1)]);
    const Phase p = phase();
    if (p != Phase::Idle)
        ImGui::TextColored(phaseColor(p), "[%s]", phaseLabel(p));
}

void drawBuildPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(40.0f, 520.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(680.0f, 340.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("아레나 빌드###BuildPanel"))
    {
        ImGui::End();
        return;
    }

    const bool running = isRunning();
    ImGui::BeginDisabled(running);
    ImGui::SetNextItemWidth(110.0f);
    ImGui::Combo("구성", &gUi.configIndex, kConfigs, 2);
    ImGui::SameLine();
    if (ImGui::Button("아레나 재컴파일"))
        requestArenaRecompile(client);
    ImGui::EndDisabled();
    if (running)
    {
        ImGui::SameLine();
        if (ImGui::Button("취소"))
            requestCancel();
    }
    ImGui::SameLine();
    if (ImGui::Button("로그 복사"))
        copyLogToClipboard();
    ImGui::SameLine();
    ImGui::Checkbox("오류만", &gUi.errorsOnly);
    ImGui::SameLine();
    ImGui::Checkbox("자동 스크롤", &gUi.autoScroll);

    const Phase p = phase();
    std::string summary;
    int errors = 0;
    int warnings = 0;
    {
        std::lock_guard<std::mutex> lock(gJob.mutex);
        summary = gJob.summary;
        errors = gJob.errors;
        warnings = gJob.warnings;
    }
    ImGui::TextColored(phaseColor(p), "상태: %s", phaseLabel(p));
    ImGui::SameLine();
    ImGui::TextDisabled("| 오류 %d · 경고 %d", errors, warnings);
    if (!summary.empty())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("| %s", summary.c_str());
    }
    ImGui::TextDisabled("순서: 맵·BT 저장 → quit_game → 게임 종료 대기 → MSBuild → 성공 시 build/x64/<구성>/ChaosTankArena.exe 실행");

    ImGui::BeginChild("##build_log", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    {
        std::lock_guard<std::mutex> lock(gJob.mutex);
        const size_t count = gJob.lines.size();
        for (const LogLine& line : gJob.lines)
        {
            if (gUi.errorsOnly && line.level != Level::Error)
                continue;
            ImVec4 col(0.80f, 0.84f, 0.88f, 1.0f);
            if (line.level == Level::Error)
                col = ImVec4(0.98f, 0.45f, 0.42f, 1.0f);
            else if (line.level == Level::Warning)
                col = ImVec4(0.96f, 0.78f, 0.38f, 1.0f);
            else if (line.level == Level::Step)
                col = ImVec4(0.50f, 0.86f, 0.96f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::TextUnformatted(line.text.c_str());
            ImGui::PopStyleColor();
        }
        if (gUi.autoScroll && count != gUi.lastLineCount)
            ImGui::SetScrollHereY(1.0f);
        gUi.lastLineCount = count;
    }
    ImGui::EndChild();
    ImGui::End();
}
