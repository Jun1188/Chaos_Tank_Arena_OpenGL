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
};
static_assert(std::size(kClipFiles) == static_cast<std::size_t>(SoundId::Count));

// Minimal RIFF reader: accepts only the shared 22.05 kHz mono 16-bit PCM format.
bool loadWav(const std::filesystem::path& path, std::vector<std::uint8_t>& pcm)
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
            std::uint16_t tag = 0, channels = 0, bits = 0;
            std::uint32_t rate = 0;
            std::memcpy(&tag, body, 2);
            std::memcpy(&channels, body + 2, 2);
            std::memcpy(&rate, body + 4, 4);
            std::memcpy(&bits, body + 14, 2);
            formatOk = tag == 1 && channels == 1 && rate == kSampleRate && bits == 16;
        }
        else if (std::memcmp(bytes.data() + at, "data", 4) == 0)
        {
            pcm.assign(body, body + size);
        }
        at += 8 + size + (size & 1u);
    }
    return formatOk && !pcm.empty();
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

    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = kSampleRate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = 2;
    format.nAvgBytesPerSec = kSampleRate * 2;
    for (IXAudio2SourceVoice*& voice : voices_)
        if (FAILED(engine_->CreateSourceVoice(&voice, &format, 0, 4.0f)))
            voice = nullptr;

    std::size_t loaded = 0;
    for (std::size_t i = 0; i < clips_.size(); ++i)
    {
        if (loadWav(resolve(kClipFiles[i]), clips_[i].pcm))
            ++loaded;
        else
            std::println("[audio] missing or unsupported clip: {}", kClipFiles[i]);
    }
    master_->SetVolume(0.7f);
    std::println("[audio] XAudio2 ready | clips {}/{} | voices {}", loaded, clips_.size(), kVoices);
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
    for (IXAudio2SourceVoice* voice : voices_)
    {
        if (!voice)
            continue;
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued == 0)
        {
            chosen = voice;
            break;
        }
    }
    if (!chosen)
    {
        for (std::size_t tries = 0; tries < kVoices && !chosen; ++tries)
        {
            chosen = voices_[nextSteal_];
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
    chosen->SetFrequencyRatio(std::clamp(cue.pitch, 0.25f, 4.0f));
    if (SUCCEEDED(chosen->SubmitSourceBuffer(&buffer)))
        chosen->Start();
}
} // namespace game
