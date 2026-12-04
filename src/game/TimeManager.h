#pragma once

#include <glm/glm.hpp>

namespace game
{
inline constexpr float kFixedDt = 1.0f / 120.0f;
// At most this many fixed ticks per rendered frame (50 ms of game time). After a hitch the rest of the
// backlog is dropped instead of simulated, so one slow frame cannot snowball into the next ones.
inline constexpr int kMaxStepsPerFrame = 6;

struct TickCommand
{
    float moveForward{0.0f};
    float moveRight{0.0f};
    bool boostActive{false};
    float manualTurretTurn{0.0f};
    float manualBarrelPitch{0.0f};
    glm::vec2 cursorPos{0.0f, 0.0f};
    glm::vec2 selectCursorPos{0.0f, 0.0f};
    bool hasMouseAim{false};
    bool cursorMoved{false};
    bool lmbHeld{false};
    bool rmbHeld{false};
    bool fireRequested{false};
    bool lmbReleased{false};
    bool selectTargetRequested{false};
    bool rmbReleased{false};
    bool explosionToggleRequested{false};
    bool enhancedJumpRequested{false};
    bool centralAim{false};
    glm::vec3 aimRayOrigin{0.0f};
    glm::vec3 aimDirection{0.0f, 0.0f, -1.0f};
    glm::vec2 zoomMouseDelta{0.0f};
    bool alignHullRequested{false};
    bool startRequested{false};
    bool restartRequested{false};
    bool toggleDebugRequested{false};
    bool despawnSelectedTargetRequested{false};
};

class InputBuffer
{
public:
    void onKey(int key, int action, int mods = 0);
    void onMouseButton(int button, int action);
    void onCursorPos(float x, float y);
    void resyncCursor() { cursorInitialized_ = false; }

    TickCommand peekCommand() const;
    glm::vec2 consumeRawMouseDelta();
    bool isLmbHeld() const { return lmbHeld_; }
    bool isRmbHeld() const { return rmbHeld_; }
    void consumeOneShot();
    void reset();

private:
    bool w_{false};
    bool s_{false};
    bool a_{false};
    bool d_{false};
    bool leftShift_{false};
    bool rightShift_{false};
    bool arrowLeft_{false};
    bool arrowRight_{false};
    bool arrowUp_{false};
    bool arrowDown_{false};

    bool lmbHeld_{false};
    bool rmbHeld_{false};

    glm::vec2 cursorPos_{0.0f, 0.0f};
    glm::vec2 selectCursorPos_{0.0f, 0.0f};
    glm::vec2 rawMouseDelta_{0.0f, 0.0f};
    bool cursorInitialized_{false};
    bool hasMouseAim_{false};
    bool cursorMovedQueued_{false};

    bool fireQueued_{false};
    bool lmbReleasedQueued_{false};
    bool selectTargetQueued_{false};
    bool rmbReleasedQueued_{false};
    bool explosionToggleQueued_{false};
    bool enhancedJumpQueued_{false};
    bool alignHullQueued_{false};
    bool startQueued_{false};
    bool restartQueued_{false};
    bool toggleDebugQueued_{false};
    bool despawnSelectedTargetQueued_{false};
};

class TimeManager
{
public:
    void reset();
    void beginFrame(float rawDeltaSeconds, float timeScale = 1.0f);
    bool consumeStep();

    float alpha() const;
    float fixedDt() const { return kFixedDt; }
    float timeScale() const { return scale_; }

private:
    float accumulator_{0.0f};
    int stepsThisFrame_{0};
    float scale_{1.0f};
};
} // namespace game
