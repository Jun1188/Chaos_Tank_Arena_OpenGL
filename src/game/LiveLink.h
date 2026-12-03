#pragma once
// Game side of the live editor protocol (docs/editor/LIVE_PROTOCOL.md): applies tuning.json,
// collects commands.json, and publishes telemetry.json. File based, polled 4 times per second.
#include "game/MiniJson.h"

#include <filesystem>
#include <string>
#include <vector>

namespace game
{
class ArenaScene;

struct LiveFrameStats
{
    float fps{0.0f};
    float avgMs{0.0f};
    float p95Ms{0.0f};
    float maxMs{0.0f};
    int physicsTicks{0};
    float timeScale{1.0f};
};

class LiveLink
{
public:
    LiveLink();

    // Records one frame time. Call every frame.
    void recordFrame(float frameMs, int physicsTicks, float timeScale);
    // Polls inputs; returns true when it is time to publish (every 0.25 s).
    bool poll(double now);
    // Commands received since the last call.
    std::vector<json::Value> takeCommands();
    // Writes telemetry. `render` and `gpuMs` are filled by the caller (render state lives outside game).
    void publish(double now, const ArenaScene& scene, const json::Value& render, const json::Value& gpuMs,
        const json::Value& counters);

    // Handles scene edit ops (select/move/spawn/remove_entity). Returns false if `op` is not one of them.
    bool applySceneCommand(ArenaScene& scene, const json::Value& command);

    void log(std::string line);
    void resetParams();

private:
    struct Param
    {
        std::string name;
        std::string group;
        float* value;
        float def;
        float min;
        float max;
        std::string desc;
    };
    void add(const char* name, const char* group, float& v, float lo, float hi, const char* desc);
    void readTuning();
    void readCommands();
    LiveFrameStats stats() const;

    std::filesystem::path dir_{"live"};
    std::vector<Param> params_;
    std::vector<json::Value> pending_;
    std::vector<std::string> logs_;
    std::vector<float> frameMs_;
    std::size_t frameHead_{0};
    int lastTicks_{0};
    float lastScale_{1.0f};
    long long tuningSeq_{-1};
    long long commandSeq_{-1};
    long long telemetrySeq_{0};
    std::filesystem::file_time_type tuningTime_{};
    std::filesystem::file_time_type commandsTime_{};
    double nextPoll_{0.0};
    bool enabled_{true};
};
} // namespace game
