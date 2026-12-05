#include "game/SoundBank.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <xaudio2.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <print>

#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "ole32.lib")

namespace game
{
namespace
{
constexpr std::uint32_t kSampleRate = 22050;
constexpr const char* kClipFiles[] = {
    "assets/audio/cannon_fire.wav",
    "assets/audio/explosion.wav",
    "assets/audio/explosion_big.wav",
    "assets/audio/missile_launch.wav",
    "assets/audio/shell_hit.wav",
    "assets/audio/ram_crash.wav",
    "assets/audio/wall_thud.wav",
    "assets/audio/mega_charge.wav",
    "assets/audio/dash_whoosh.wav",
    "assets/audio/mega_fire.wav",
    "assets/audio/accel_rev.wav",
};
static_assert(std::size(kClipFiles) == static_cast<std::size_t>(SoundId::Count));
constexpr const char* kEngineFile = "assets/audio/engine_loop.wav";
constexpr const char* kMusicFile = "assets/audio/bgm.wav";

struct PcmFormat
{
    std::uint16_t channels{0};
    std::uint32_t rate{0};
};

// Minimal RIFF reader for 16-bit PCM.
bool loadWav(const std::filesystem::path& path, std::vector<std::uint8_t>& pcm, PcmFormat& format)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return false;
    bool formatOk = false;
    std::size_t at = 12;
    while (at + 8 <= bytes.size())
    {
        std::uint32_t size = 0;
        std::memcpy(&size, bytes.data() + at + 4, 4);
        const char* body = bytes.data() + at + 8;
        if (at + 8 + size > bytes.size())
            break;
        if (std::memcmp(bytes.data() + at, "fmt ", 4) == 0 && size >= 16)
        {
            std::uint16_t tag = 0, bits = 0;
            std::memcpy(&tag, body, 2);
            std::memcpy(&format.channels, body + 2, 2);
            std::memcpy(&format.rate, body + 4, 4);
            std::memcpy(&bits, body + 14, 2);
            formatOk = tag == 1 && bits == 16 && (format.channels == 1 || format.channels == 2) && format.rate > 0;
        }
        else if (std::memcmp(bytes.data() + at, "data", 4) == 0)
        {
            pcm.assign(body, body + size);
        }
        at += 8 + size + (size & 1u);
    }
    return formatOk && !pcm.empty();
}

WAVEFORMATEX pcmFormat(std::uint16_t channels, std::uint32_t rate)
{
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = channels;
    format.nSamplesPerSec = rate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = static_cast<WORD>(channels * 2);
    format.nAvgBytesPerSec = rate * channels * 2;
    return format;
}

bool startLoop(IXAudio2SourceVoice* voice, const std::vector<std::uint8_t>& pcm)
{
    XAUDIO2_BUFFER buffer{};
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.AudioBytes = static_cast<UINT32>(pcm.size());
    buffer.pAudioData = pcm.data();
    buffer.LoopCount = XAUDIO2_LOOP_INFINITE;
    return SUCCEEDED(voice->SubmitSourceBuffer(&buffer)) && SUCCEEDED(voice->Start());
}
} // namespace

SoundBank::~SoundBank()
{
    shutdown();
}

bool SoundBank::init(const std::function<std::filesystem::path(std::string_view)>& resolve)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    comInitialized_ = SUCCEEDED(com);
    if (FAILED(XAudio2Create(&engine_, 0, XAUDIO2_DEFAULT_PROCESSOR)) ||
        FAILED(engine_->CreateMasteringVoice(&master_)))
    {
        std::println("[audio] XAudio2 unavailable: sound disabled");
        shutdown();
        return false;
    }

    const WAVEFORMATEX clipFormat = pcmFormat(1, kSampleRate);
    for (IXAudio2SourceVoice*& voice : voices_)
        if (FAILED(engine_->CreateSourceVoice(&voice, &clipFormat, 0, 4.0f)))
            voice = nullptr;

    std::size_t loaded = 0;
    for (std::size_t i = 0; i < clips_.size(); ++i)
    {
        PcmFormat format{};
        if (loadWav(resolve(kClipFiles[i]), clips_[i].pcm, format) && format.channels == 1 && format.rate == kSampleRate)
        {
            ++loaded;
        }
        else
        {
            clips_[i].pcm.clear();
            std::println("[audio] missing or unsupported clip: {}", kClipFiles[i]);
        }
    }

    // Engine loop: same clip format, pitch follows speed (frequency ratio up to 4 allowed above).
    PcmFormat engineFormat{};
    if (loadWav(resolve(kEngineFile), engineClip_.pcm, engineFormat) && engineFormat.channels == 1 && engineFormat.rate == kSampleRate
        && SUCCEEDED(engine_->CreateSourceVoice(&engineVoice_, &clipFormat, 0, 4.0f)))
    {
        engineVoice_->SetVolume(0.0f);
        if (!startLoop(engineVoice_, engineClip_.pcm))
            std::println("[audio] engine loop failed to start");
    }
    else
    {
        std::println("[audio] missing or unsupported engine loop: {}", kEngineFile);
    }

    // Music: its own voice in the file's own format.
    PcmFormat musicFormat{};
    if (loadWav(resolve(kMusicFile), musicClip_.pcm, musicFormat))
    {
        const WAVEFORMATEX format = pcmFormat(musicFormat.channels, musicFormat.rate);
        if (SUCCEEDED(engine_->CreateSourceVoice(&musicVoice_, &format)))
        {
            musicVoice_->SetVolume(musicVolume_);
            if (!startLoop(musicVoice_, musicClip_.pcm))
                std::println("[audio] music failed to start");
        }
    }
    else
    {
        std::println("[audio] missing or unsupported music: {}", kMusicFile);
    }

    master_->SetVolume(0.7f);
    std::println("[audio] XAudio2 ready | clips {}/{} | voices {} | engine {} | music {}", loaded, clips_.size(), kVoices,
        engineVoice_ ? "on" : "off", musicVoice_ ? "on" : "off");
    return true;
}

void SoundBank::shutdown()
{
    for (IXAudio2SourceVoice*& voice : voices_)
    {
        if (voice)
            voice->DestroyVoice();
        voice = nullptr;
    }
    if (engineVoice_)
        engineVoice_->DestroyVoice();
    engineVoice_ = nullptr;
    if (musicVoice_)
        musicVoice_->DestroyVoice();
    musicVoice_ = nullptr;
    if (master_)
        master_->DestroyVoice();
    master_ = nullptr;
    if (engine_)
        engine_->Release();
    engine_ = nullptr;
    if (comInitialized_)
        CoUninitialize();
    comInitialized_ = false;
}

void SoundBank::setMasterVolume(float volume)
{
    if (master_)
        master_->SetVolume(std::clamp(volume, 0.0f, 1.0f));
}

void SoundBank::setMusicVolume(float volume)
{
    musicVolume_ = std::clamp(volume, 0.0f, 1.0f);
    if (musicVoice_)
        musicVoice_->SetVolume(musicVolume_);
}

void SoundBank::setTimeScale(float scale)
{
    // Sound follows 80% of the slow so a 0.18x trickshot still reads (~0.34x) instead of a buzz.
    const float target = std::clamp(1.0f - 0.8f * (1.0f - std::clamp(scale, 0.0f, 1.0f)), 0.25f, 1.0f);
    if (!engine_ || std::abs(target - timeScale_) < 0.002f)
        return;
    timeScale_ = target;
    for (std::size_t i = 0; i < kVoices; ++i)
    {
        if (!voices_[i])
            continue;
        XAUDIO2_VOICE_STATE state{};
        voices_[i]->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued > 0)
            voices_[i]->SetFrequencyRatio(std::clamp(voicePitch_[i] * timeScale_, 0.25f, 4.0f));
    }
    if (musicVoice_)
    {
        const float slow = 1.0f - timeScale_;
        musicVoice_->SetFrequencyRatio(1.0f - 0.25f * slow);
        musicVoice_->SetVolume(musicVolume_ * (1.0f - 0.35f * slow));
    }
}

void SoundBank::updateEngine(float speedRatio, float throttle, bool active, float dt)
{
    if (!engineVoice_)
        return;
    const float speed = std::clamp(speedRatio, 0.0f, 1.0f);
    const float gas = std::clamp(throttle, 0.0f, 1.0f);
    // Idle rumble at 0.7x pitch, up to ~1.9x at top dash speed; throttle adds a little extra rev.
    const float pitchTarget = 0.7f + 1.05f * speed + 0.15f * gas;
    const float volumeTarget = active ? (0.10f + 0.22f * gas + 0.18f * speed) : 0.0f;
    const float k = 1.0f - std::exp(-8.0f * std::max(dt, 0.0f));
    enginePitch_ += (pitchTarget - enginePitch_) * k;
    engineVolume_ += (volumeTarget - engineVolume_) * k;
    engineVoice_->SetFrequencyRatio(std::clamp(enginePitch_ * timeScale_, 0.25f, 4.0f));
    engineVoice_->SetVolume(engineVolume_);
}

void SoundBank::play(const SoundCue& cue, const glm::vec3& listener)
{
    if (!engine_)
        return;
    const Clip& clip = clips_[static_cast<std::size_t>(cue.id)];
    if (clip.pcm.empty())
        return;

    // Inverse-square style falloff with a floor so far blasts are still faintly heard.
    const float distance = glm::distance(cue.position, listener);
    const float falloff = std::max(0.06f, 1.0f / (1.0f + (distance / 18.0f) * (distance / 18.0f)));
    const float volume = std::clamp(cue.volume * falloff, 0.0f, 2.0f);
    if (volume < 0.02f)
        return;

    // Free voice first; otherwise steal the oldest in round-robin order.
    IXAudio2SourceVoice* chosen = nullptr;
    std::size_t chosenIndex = 0;
    for (std::size_t i = 0; i < kVoices; ++i)
    {
        if (!voices_[i])
            continue;
        XAUDIO2_VOICE_STATE state{};
        voices_[i]->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued == 0)
        {
            chosen = voices_[i];
            chosenIndex = i;
            break;
        }
    }
    if (!chosen)
    {
        for (std::size_t tries = 0; tries < kVoices && !chosen; ++tries)
        {
            chosen = voices_[nextSteal_];
            chosenIndex = nextSteal_;
            nextSteal_ = (nextSteal_ + 1) % kVoices;
        }
        if (!chosen)
            return;
        chosen->Stop();
        chosen->FlushSourceBuffers();
    }

    XAUDIO2_BUFFER buffer{};
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.AudioBytes = static_cast<UINT32>(clip.pcm.size());
    buffer.pAudioData = clip.pcm.data();
    chosen->SetVolume(volume);
    voicePitch_[chosenIndex] = cue.pitch;
    chosen->SetFrequencyRatio(std::clamp(cue.pitch * timeScale_, 0.25f, 4.0f));
    if (SUCCEEDED(chosen->SubmitSourceBuffer(&buffer)))
        chosen->Start();
}
} // namespace game
