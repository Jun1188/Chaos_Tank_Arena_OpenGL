#pragma once
// Sound on XAudio2 (built into Windows 10+, no extra library).
// - One-shot effects: clips in assets/audio share one format (22.05 kHz mono 16-bit), so one pool of
//   source voices plays any of them.
// - Engine: one looping voice whose pitch and volume follow the player's speed and throttle.
// - Music: one looping voice for assets/audio/bgm.wav (any 16-bit PCM rate, mono or stereo).
// Sources and licenses: assets/audio/CREDITS.md.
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
    MegaFire,
    AccelRev,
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
    // unavailable; every call then does nothing, so the game still runs without sound.
    bool init(const std::function<std::filesystem::path(std::string_view)>& resolve);
    void shutdown();
    // Volume falls off with distance from the listener (the player).
    void play(const SoundCue& cue, const glm::vec3& listener);
    void setMasterVolume(float volume);
    // Called every frame. speedRatio 0..1 raises the engine pitch, throttle 0..1 its loudness;
    // active=false (title, death) fades the engine out.
    void updateEngine(float speedRatio, float throttle, bool active, float dt);
    void setMusicVolume(float volume);
    // Game time scale (trickshot slow): effects and the engine play slower and deeper, the music
    // dips a little. 1 = normal.
    void setTimeScale(float scale);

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
    Clip engineClip_{};
    Clip musicClip_{};
    IXAudio2SourceVoice* engineVoice_{nullptr};
    IXAudio2SourceVoice* musicVoice_{nullptr};
    float enginePitch_{0.7f};
    float engineVolume_{0.0f};
    float musicVolume_{0.32f};
    float timeScale_{1.0f};
    std::array<float, kVoices> voicePitch_{}; // pitch each one-shot voice was started with
    bool comInitialized_{false};
};
} // namespace game
