#pragma once

#include "game/Physics.h"

#include <algorithm>
#include <glm/glm.hpp>
#include <span>

namespace game
{
using shared::PresentedView;

using shared::TrickshotState;

enum class ZoomTriggerSource : std::uint8_t
{
    None = 0,
    RightMouse,
    LeftHold,
};

using shared::CameraRequest;

using shared::TrickshotHudState;

struct TrickshotConfig
{
    float minHeightH{1.6f};
    float maxRadiusR{12.5f};
    float airborneMildSlowScale{0.55f};
    float slowTimeScale{0.32f};
    float lmbZoomHoldThresholdSec{1.2f};
    float transitionInDurationSec{0.34f};
    float transitionOutDurationSec{0.32f};
    float subFovDeg{34.0f};
    float maxAimYawRad{0.42f};
    float maxAimPitchRad{0.32f};
    float aimSensitivityRadPerPx{0.0028f};
};

struct ZoomPick
{
    SegmentHit contact{};
    glm::vec3 direction{0.0f, 0.0f, -1.0f};
    glm::vec3 localHit{0.0f};
};

class TrickshotController
{
public:
    void reset(const TrickshotConfig& config = {});
    void onTakeoff(bool enableMildSlow = false);
    void toggleMildAirborneSlow();
    bool mildAirborneSlowActive() const { return mildAirborneSlowActive_; }

    static ZoomPick pick(
        const glm::vec2& cursorPos,
        const PresentedView& view,
        std::span<const TraceCollider> displayedColliders,
        EntityId playerId);

    void select(const ZoomPick& result);
    glm::vec3 selectedAnchor(const shared::TankPose& pose) const;
    bool pickBlockedByWall() const { return isRightMouseZoom() && selection_.contact.part == PartKind::Wall; }
    void setSelectedTargetForTest(EntityId targetId) { selectedTargetId_ = targetId; selection_ = {}; }

    bool canEnter(
        bool isAirborne,
        float heightAboveGround,
        bool targetAlive,
        const glm::vec3& playerPos,
        const glm::vec3& targetPos) const;

    void beginZoom(ZoomTriggerSource source, const glm::vec3& initialAimDir);
    void endZoom(const char* reason, bool isAirborne);
    void adjustZoomAim(const glm::vec2& mouseDelta);

    void update(
        float rawDt,
        const glm::vec2& rawMouseDelta,
        bool rmbHeld,
        bool lmbHeld,
        bool isAirborne,
        bool targetAlive,
        const glm::vec3& mainCamPos,
        const glm::vec3& mainCamLookAt,
        float mainCamFovDeg,
        const glm::vec3& playerPos,
        const glm::vec3& fallbackForward,
        const glm::vec3& targetPos);

    glm::vec3 computeAimWorldTarget(const glm::vec3& originPos, bool hasTarget, const glm::vec3& targetCenter) const;

    bool isZoomActive() const
    {
        return state_ == TrickshotState::TransitionIn || state_ == TrickshotState::AimReady;
    }
    bool isRightMouseZoom() const { return isZoomActive() && zoomSource_ == ZoomTriggerSource::RightMouse; }
    bool isLeftHoldZoom() const { return isZoomActive() && zoomSource_ == ZoomTriggerSource::LeftHold; }
    bool lmbHoldReachedThreshold() const { return lmbHoldSec_ >= config_.lmbZoomHoldThresholdSec; }
    float chargeProgress() const
    {
        if (isLeftHoldZoom())
            return 1.0f;
        return std::clamp(lmbHoldSec_ / std::max(config_.lmbZoomHoldThresholdSec, 1e-4f), 0.0f, 1.0f);
    }

    EntityId selectedTargetId() const { return selectedTargetId_; }
    TrickshotState state() const { return state_; }
    float timeScale() const { return timeScale_; }
    float zoomAlphaFade() const { return cameraRequest_.blendAlpha; }
    const glm::vec3& zoomFocusPoint() const { return lastZoomFocusPoint_; }
    const CameraRequest& cameraRequest() const { return cameraRequest_; }
    const TrickshotConfig& config() const { return config_; }
    TrickshotHudState hudState() const;

private:
    float nonFocusTimeScale(bool isAirborne) const;

    TrickshotConfig config_{};
    TrickshotState state_{TrickshotState::Idle};
    ZoomTriggerSource zoomSource_{ZoomTriggerSource::None};
    EntityId selectedTargetId_{kInvalidEntityId};
    ZoomPick selection_{};
    bool mildAirborneSlowActive_{false};
    bool usedThisAirborne_{false};
    bool showClickIcon_{false};

    float transitionT_{0.0f};
    float lmbHoldSec_{0.0f};
    float timeScale_{1.0f};
    float aimYawOffset_{0.0f};
    float aimPitchOffset_{0.0f};
    glm::vec3 freeZoomBaseDir_{0.0f, 0.0f, -1.0f};

    glm::vec3 camTrackPos_{0.0f, 0.0f, 10.0f};
    bool camTrackInitialized_{false};
    bool subCamInitialized_{false};
    glm::vec3 lastSubCamPos_{0.0f, 6.0f, 8.0f};
    glm::vec3 lastSubCamLookAt_{0.0f, 1.0f, -8.0f};
    glm::vec3 lastZoomFocusPoint_{0.0f, 1.0f, -10.0f};
    CameraRequest cameraRequest_{};
};
} // namespace game
