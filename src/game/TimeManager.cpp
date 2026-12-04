#include "game/TimeManager.h"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>

namespace game
{
namespace
{
constexpr float kMaxFrameDeltaSeconds = 0.25f;
constexpr float kStepEpsilon = 1e-6f;
} // namespace

void InputBuffer::onKey(int key, int action, int mods)
{
    if (action != GLFW_PRESS && action != GLFW_RELEASE)
        return;

    const bool pressed = (action == GLFW_PRESS);
    switch (key)
    {
    case GLFW_KEY_W:
        w_ = pressed;
        break;
    case GLFW_KEY_S:
        s_ = pressed;
        break;
    case GLFW_KEY_A:
        a_ = pressed;
        break;
    case GLFW_KEY_D:
        d_ = pressed;
        break;
    case GLFW_KEY_LEFT_SHIFT:
        leftShift_ = pressed;
        break;
    case GLFW_KEY_RIGHT_SHIFT:
        rightShift_ = pressed;
        break;
    case GLFW_KEY_LEFT:
        arrowLeft_ = pressed;
        if (pressed)
            hasMouseAim_ = false;
        break;
    case GLFW_KEY_RIGHT:
        arrowRight_ = pressed;
        if (pressed)
            hasMouseAim_ = false;
        break;
    case GLFW_KEY_UP:
        arrowUp_ = pressed;
        if (pressed)
            hasMouseAim_ = false;
        break;
    case GLFW_KEY_DOWN:
        arrowDown_ = pressed;
        if (pressed)
            hasMouseAim_ = false;
        break;
    case GLFW_KEY_SPACE:
        if (pressed)
        {
            explosionToggleQueued_ = true;
            enhancedJumpQueued_ = enhancedJumpQueued_ || (mods & GLFW_MOD_SHIFT) != 0 || leftShift_ || rightShift_;
        }
        break;
    case GLFW_KEY_R:
        if (pressed)
        {
            const bool shiftActive = ((mods & GLFW_MOD_SHIFT) != 0) || leftShift_ || rightShift_;
            if (shiftActive)
                restartQueued_ = true;
            else
                alignHullQueued_ = true;
        }
        break;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER:
        if (pressed)
            startQueued_ = true;
        break;
    case GLFW_KEY_F5:
        if (pressed)
            restartQueued_ = true;
        break;
    case GLFW_KEY_T:
    case GLFW_KEY_F1:
        if (pressed)
            toggleDebugQueued_ = true;
        break;
    case GLFW_KEY_F3:
        if (pressed)
            despawnSelectedTargetQueued_ = true;
        break;
    default:
        break;
    }
}

void InputBuffer::onMouseButton(int button, int action)
{
    if (button == GLFW_MOUSE_BUTTON_LEFT)
    {
        if (action == GLFW_PRESS)
        {
            lmbHeld_ = true;
            fireQueued_ = true;
        }
        else if (action == GLFW_RELEASE)
        {
            lmbHeld_ = false;
            lmbReleasedQueued_ = true;
        }
    }
    else if (button == GLFW_MOUSE_BUTTON_RIGHT)
    {
        if (action == GLFW_PRESS)
        {
            rmbHeld_ = true;
            selectTargetQueued_ = true;
            selectCursorPos_ = cursorPos_;
        }
        else if (action == GLFW_RELEASE)
        {
            rmbHeld_ = false;
            rmbReleasedQueued_ = true;
        }
    }
}

void InputBuffer::onCursorPos(float x, float y)
{
    const glm::vec2 next{x, y};
    if (!cursorInitialized_)
    {
        cursorPos_ = next;
        cursorInitialized_ = true;
        return;
    }

    const glm::vec2 delta = next - cursorPos_;
    cursorPos_ = next;
    rawMouseDelta_ += delta;
    if (std::abs(delta.x) + std::abs(delta.y) > 0.35f)
    {
        hasMouseAim_ = true;
        cursorMovedQueued_ = true;
    }
}

TickCommand InputBuffer::peekCommand() const
{
    TickCommand cmd{};
    cmd.moveForward = (w_ ? 1.0f : 0.0f) - (s_ ? 1.0f : 0.0f);
    cmd.moveRight = (d_ ? 1.0f : 0.0f) - (a_ ? 1.0f : 0.0f);
    cmd.boostActive = leftShift_ || rightShift_;
    cmd.manualTurretTurn = (arrowLeft_ ? 1.0f : 0.0f) - (arrowRight_ ? 1.0f : 0.0f);
    cmd.manualBarrelPitch = (arrowUp_ ? 1.0f : 0.0f) - (arrowDown_ ? 1.0f : 0.0f);
    cmd.cursorPos = cursorPos_;
    cmd.selectCursorPos = selectCursorPos_;
    cmd.hasMouseAim = hasMouseAim_;
    cmd.cursorMoved = cursorMovedQueued_;
    cmd.lmbHeld = lmbHeld_;
    cmd.rmbHeld = rmbHeld_;
    cmd.fireRequested = fireQueued_;
    cmd.lmbReleased = lmbReleasedQueued_;
    cmd.selectTargetRequested = selectTargetQueued_;
    cmd.rmbReleased = rmbReleasedQueued_;
    cmd.explosionToggleRequested = explosionToggleQueued_;
    cmd.enhancedJumpRequested = enhancedJumpQueued_;
    cmd.alignHullRequested = alignHullQueued_;
    cmd.startRequested = startQueued_;
    cmd.restartRequested = restartQueued_;
    cmd.toggleDebugRequested = toggleDebugQueued_;
    cmd.despawnSelectedTargetRequested = despawnSelectedTargetQueued_;
    return cmd;
}

glm::vec2 InputBuffer::consumeRawMouseDelta()
{
    const glm::vec2 delta = rawMouseDelta_;
    rawMouseDelta_ = glm::vec2{0.0f, 0.0f};
    return delta;
}

void InputBuffer::consumeOneShot()
{
    startQueued_ = false;
    enhancedJumpQueued_ = false;
    cursorMovedQueued_ = false;
    fireQueued_ = false;
    lmbReleasedQueued_ = false;
    selectTargetQueued_ = false;
    rmbReleasedQueued_ = false;
    explosionToggleQueued_ = false;
    alignHullQueued_ = false;
    restartQueued_ = false;
    toggleDebugQueued_ = false;
    despawnSelectedTargetQueued_ = false;
}

void InputBuffer::reset()
{
    startQueued_ = false;
    enhancedJumpQueued_ = false;
    cursorInitialized_ = false;
    w_ = false;
    s_ = false;
    a_ = false;
    d_ = false;
    leftShift_ = false;
    rightShift_ = false;
    arrowLeft_ = false;
    arrowRight_ = false;
    arrowUp_ = false;
    arrowDown_ = false;
    lmbHeld_ = false;
    rmbHeld_ = false;
    rawMouseDelta_ = glm::vec2{0.0f, 0.0f};
    hasMouseAim_ = false;
    cursorMovedQueued_ = false;
    fireQueued_ = false;
    lmbReleasedQueued_ = false;
    selectTargetQueued_ = false;
    rmbReleasedQueued_ = false;
    explosionToggleQueued_ = false;
    alignHullQueued_ = false;
    restartQueued_ = false;
    toggleDebugQueued_ = false;
    despawnSelectedTargetQueued_ = false;
}

void TimeManager::reset()
{
    accumulator_ = 0.0f;
    scale_ = 1.0f;
    stepsThisFrame_ = 0;
}

void TimeManager::beginFrame(float rawDeltaSeconds, float timeScale)
{
    const float clampedDt = std::clamp(rawDeltaSeconds, 0.0f, kMaxFrameDeltaSeconds);
    scale_ = std::max(0.0f, timeScale);
    accumulator_ += clampedDt * scale_;
    stepsThisFrame_ = 0;
}

bool TimeManager::consumeStep()
{
    if (accumulator_ + kStepEpsilon < kFixedDt)
        return false;
    if (stepsThisFrame_ >= kMaxStepsPerFrame)
    {
        // Keep only the sub-tick remainder so interpolation (alpha) stays continuous.
        accumulator_ = std::fmod(accumulator_, kFixedDt);
        return false;
    }

    ++stepsThisFrame_;
    accumulator_ = std::max(0.0f, accumulator_ - kFixedDt);
    return true;
}

float TimeManager::alpha() const
{
    return std::clamp(accumulator_ / kFixedDt, 0.0f, 1.0f);
}
} // namespace game
