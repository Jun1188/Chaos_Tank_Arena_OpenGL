#pragma once
// Fire-and-forget sound effects on XAudio2 (built into Windows 10+, no extra library).
// Clips live in assets/audio (CC0, see assets/audio/CREDITS.md) and share one format
// (22.05 kHz mono 16-bit), so one pool of source voices plays any of them.
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string_view>
#include <vector>

struct IXAudio2;
struct IXAudio2MasteringVoice;
struct IXAudio2SourceVoice;

namespace game
{
enum class SoundId : std::uint8_t
{
    CannonFire = 0,
    Explosion,
    ExplosionBig,
    MissileLaunch,
    ShellHit,
    RamCrash,
    WallThud,
    MegaCharge,
    DashWhoosh,
    Count,
};

// Queued by ArenaScene during fixed ticks, played by main.cpp once per frame.
struct SoundCue
{
    SoundId id{SoundId::CannonFire};
    glm::vec3 position{0.0f};
    float volume{1.0f};
    float pitch{1.0f};
};

class SoundBank
{
public:
    SoundBank() = default;
    ~SoundBank();
    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;

    // resolve maps a repo-relative path ("assets/audio/x.wav") to a file. Returns false if audio is
    // unavailable; play() then does nothing, so the game still runs without sound.
    bool init(const std::function<std::filesystem::path(std::string_view)>& resolve);
    void shutdown();
    // Volume falls off with distance from the listener (the player).
    void play(const SoundCue& cue, const glm::vec3& listener);
    void setMasterVolume(float volume);

private:
    struct Clip
    {
        std::vector<std::uint8_t> pcm{};
    };
    static constexpr std::size_t kVoices = 24;

    IXAudio2* engine_{nullptr};
    IXAudio2MasteringVoice* master_{nullptr};
    std::array<IXAudio2SourceVoice*, kVoices> voices_{};
    std::size_t nextSteal_{0};
    std::array<Clip, static_cast<std::size_t>(SoundId::Count)> clips_{};
    bool comInitialized_{false};
};
} // namespace game
