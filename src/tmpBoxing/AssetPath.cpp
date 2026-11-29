#include "tmpBoxing/AssetPath.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <filesystem>

namespace tmpBoxing
{
namespace
{
std::filesystem::path executableDirectory()
{
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return {};
    return std::filesystem::path{buf}.parent_path();
}
} // namespace

std::filesystem::path resolveRepoPath(std::string_view repoRelativePath)
{
    std::filesystem::path rel = std::filesystem::path{repoRelativePath}.lexically_normal();

    std::error_code ec{};
    if (std::filesystem::exists(rel, ec) && !ec)
        return rel.make_preferred();

    std::filesystem::path fromBuildDir = (std::filesystem::path{"../../.."} / rel).lexically_normal();
    ec.clear();
    if (std::filesystem::exists(fromBuildDir, ec) && !ec)
        return fromBuildDir.make_preferred();

    if (const std::filesystem::path exeDir = executableDirectory(); !exeDir.empty())
    {
        const std::filesystem::path besideExe = (exeDir / rel).lexically_normal();
        ec.clear();
        if (std::filesystem::exists(besideExe, ec) && !ec)
            return besideExe.make_preferred();

        const std::filesystem::path repoFromExe = (exeDir / "../../.." / rel).lexically_normal();
        ec.clear();
        if (std::filesystem::exists(repoFromExe, ec) && !ec)
            return repoFromExe.make_preferred();
    }

    return rel.make_preferred();
}

std::string resolveRepoPathString(std::string_view repoRelativePath)
{
    return resolveRepoPath(repoRelativePath).string();
}
} // namespace tmpBoxing
