#pragma once
// T key: opens the live editor (tools/editor, ChaosLiveEditor.exe) beside the game.
#include <filesystem>

namespace game
{
// Starts ChaosLiveEditor.exe with the repository root as working directory, unless its window is
// already open. Looks next to the game executable first, then build/x64/{Release,Debug}.
// Returns false (and logs how to build it) when the editor has not been built.
bool launchLiveEditor(const std::filesystem::path& repoRoot);
} // namespace game
