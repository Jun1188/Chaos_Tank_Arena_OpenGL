#include "game/DebugToolLauncher.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <array>
#include <print>
#include <string>

namespace game
{
bool launchLiveEditor(const std::filesystem::path& repoRoot)
{
    namespace fs = std::filesystem;
    // The editor's GLFW window title (tools/editor/src/main.cpp).
    if (FindWindowW(nullptr, L"Chaos Live Editor") != nullptr)
    {
        std::println("[debug] live editor already open");
        return true;
    }

    std::array<wchar_t, MAX_PATH> modulePath{};
    const DWORD length = GetModuleFileNameW(nullptr, modulePath.data(), static_cast<DWORD>(modulePath.size()));
    const fs::path exeDir = length > 0 ? fs::path(std::wstring(modulePath.data(), length)).parent_path() : fs::path{};
    const fs::path candidates[] = {
        exeDir / L"ChaosLiveEditor.exe",
        repoRoot / L"build" / L"x64" / L"Release" / L"ChaosLiveEditor.exe",
        repoRoot / L"build" / L"x64" / L"Debug" / L"ChaosLiveEditor.exe",
    };
    std::error_code ec;
    for (const fs::path& exe : candidates)
    {
        if (exe.empty() || !fs::exists(exe, ec))
            continue;
        std::wstring commandLine = L"\"" + exe.wstring() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        const std::wstring workDir = repoRoot.empty() ? exeDir.wstring() : repoRoot.wstring();
        if (CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, workDir.c_str(), &startup, &process))
        {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            std::println("[debug] live editor started: {}", exe.string());
            return true;
        }
        std::println("[debug] live editor failed to start (error {}): {}", GetLastError(), exe.string());
        return false;
    }
    std::println("[debug] ChaosLiveEditor.exe not found: build ChaosTankEditor in ChaosTankTools.slnx first");
    return false;
}
} // namespace game
