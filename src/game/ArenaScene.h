#pragma once

#include "game/MapData.h"
#include "game/Physics.h"
#include "game/TankEntity.h"
#include "game/TimeManager.h"
#include "game/TrickshotController.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <utility>
#include <vector>

namespace game
{
struct HitRecord
{
    EntityId targetId{kInvalidEntityId};
    PartKind part{PartKind::None};
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    int damage{0};
};

enum class EnemyAiMode : std::uint8_t
{
    Recovery = 0,
    HazardShot,
    RangedCombat,
    Chase,
    Patrol,
};

struct EnemyBrainContext
{
    bool playerAlive{true};
    glm::vec3 playerPos{0.0f};
    std::span<const TraceCollider> colliders{};
    std::span<const std::pair<EntityId, OBB>> activeDrums{};
    EntityId playerId{kInvalidEntityId};
};

struct EnemyBrainCommand
{
    EnemyAiMode mode{EnemyAiMode::Patrol};
    glm::vec3 worldMoveDirXZ{0.0f};
    glm::vec3 aimTarget{0.0f, 0.9f, 0.0f};
    bool fireRequested{false};
};

struct EnemyEntity
{
    EntityId id{kInvalidEntityId};
    TankEntity tank{};
    std::vector<glm::vec3> patrolWaypoints{};
    std::size_t patrolIndex{0};
    glm::vec3 lastKnownPlayerPos{0.0f};
    float memoryRemainingSec{0.0f};
    float recoveryHoldSec{0.0f};
    float strafePhase{0.0f};
    float hitFlashRemaining{0.0f};
    bool hasLastKnownPlayerPos{false};
    bool heavy{false};
    EnemyAiMode lastMode{EnemyAiMode::Patrol};
    std::string lastNodePath{}; // BT path of the action that produced the last command

    EnemyBrainCommand tickBrain(float dt, const EnemyBrainContext& ctx);
};

struct PropBody
{
    EntityId id{kInvalidEntityId};
    glm::vec3 prevPos{0.0f};
    glm::vec3 pos{0.0f};
    glm::quat prevRot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 velocity{0.0f};
    glm::vec3 angularVel{0.0f};
    glm::vec3 halfExtents{1.0f};

    OBB toOBB(float alpha = 1.0f) const;
    void reset(EntityId propId, const glm::vec3& center, const glm::vec3& extents);
    void applyHitImpulse(const glm::vec3& hitPoint, const glm::vec3& impulseDir);
    void step(
        float dt,
        const RampSurface* ramp = nullptr,
        glm::vec2 arenaHalfExtents = glm::vec2{23.0f},
        std::span<const OBB> solidObstacles = {});
};

using shared::PreviewBoxItem;

using shared::PreviewLineItem;

using shared::PreviewTankItem;

struct PreviewFrame : shared::RenderFrameSnapshot
{
    // 0..1 strength of the player's own grounded drive input this tick (0 while locked, airborne or idle).
    // Gates the player afterimage so knockback, flips and blasts do not smear the hull.
    float playerDriveInput{0.0f};
};

struct AimCameraContext
{
    glm::vec3 playerPos{0.0f};
    glm::vec3 aimPoint{0.0f, 0.9f, -10.0f};
    float planarSpeed{0.0f};
    bool hasTargetFocus{false};
    bool airborne{false};
    float heightAboveGround{0.0f};
};

class ArenaScene
{
public:
    void reset(shared::MatchOutcome initialOutcome = shared::MatchOutcome::Playing);
    void updateRealTime(
        float rawDt,
        float renderAlpha,
        const glm::vec2& rawMouseDelta,
        bool rmbHeld,
        bool lmbHeld,
        float mainCamFovDeg);
    void queueZoomPick(const PresentedView& view);
    bool fixedUpdate(float dt, const TickCommand& cmd, const PresentedView& view);
    void adjustZoomAim(const glm::vec2& mouseDelta) { trickshot_.adjustZoomAim(mouseDelta); ++stateRevision_; }
    PreviewFrame buildFrame(float alpha);

    const TankEntity& player() const { return player_; }
    glm::vec3 playerInterpolatedPosition(float alpha) const { return player_.interpolatedPosition(alpha); }
    glm::vec3 playerInterpolatedForwardXZ(float alpha) const { return player_.interpolatedForwardXZ(alpha); }
    AimCameraContext cameraAimContext(float alpha) const;
    const std::vector<EnemyEntity>& enemies() const { return enemies_; }
    const std::vector<Projectile>& projectiles() const { return projectiles_; }
    const std::vector<HitRecord>& frameHits() const { return frameHits_; }
    const TrickshotController& trickshot() const { return trickshot_; }
    // Dash (Shift) adds a light world slow-mo (down to 0.82x at full boost) on top of the trickshot slow.
    float timeScale() const
    {
        const float dashScale = 1.0f - 0.18f * std::clamp(player_.boostBlend(), 0.0f, 1.0f);
        return std::min(trickshot_.timeScale(), dashScale);
    }
    std::uint32_t totalTargetHits() const { return totalTargetHits_; }
    shared::MatchOutcome matchOutcome() const { return matchOutcome_; }
    bool debugOverlay() const { return debugOverlay_; }
    glm::vec2 mapHalfExtents() const { return {floorBox_.halfExtents.x, floorBox_.halfExtents.z}; }
    glm::vec3 boundFollowEye(glm::vec3 eye, const glm::vec3& playerPos) const;
    glm::vec3 fitCamera(const glm::vec3& anchor, const glm::vec3& desired, float& armLength, float dt,
        float wideWeight = 0.0f) const;
    glm::vec3 constrainCameraLook(const glm::vec3& eye, const glm::vec3& target, const glm::vec3& fallback) const;

    std::vector<shared::FXEvent> consumeEffects();
    void clearFrameHits() { frameHits_.clear(); }

    // Live editor object management (docs/editor/LIVE_PROTOCOL.md). Call between fixed ticks.
    // Each returns false and fills `message` when the request is rejected.
    struct EditorPropInfo
    {
        EntityId id{kInvalidEntityId};
        const char* kind{""};
        glm::vec3 pos{0.0f};
        bool alive{true};
        const char* state{"ground"};
    };
    bool editorSelect(EntityId id, std::string& message);
    bool editorMove(EntityId id, const glm::vec3& pos, std::string& message);
    bool editorSpawn(std::string_view kind, const glm::vec3& pos, EntityId& outId, std::string& message);
    bool editorRemove(EntityId id, std::string& message);
    EntityId editorSelectedId() const { return editorSelectedId_; }
    // Re-reads assets/maps/arena.json and restarts the round on success; keeps the current map otherwise.
    bool reloadMap(std::string& message);
    const MapData& map() const { return map_; }
    std::vector<EditorPropInfo> editorProps() const;

private:
    glm::vec3 editorGroundPoint(const glm::vec3& pos) const;
    bool editorEntityPosition(EntityId id, glm::vec3& out) const;
    EntityId spawnEnemy(
        const TankSpec& spec,
        const glm::vec3& groundPos,
        float bodyYawRad,
        std::vector<glm::vec3> patrolWaypoints,
        bool heavy = false);
    EnemyEntity* findAliveEnemy(EntityId id);
    const EnemyEntity* findAliveEnemy(EntityId id) const;
    void gatherCollidersInto(std::vector<TraceCollider>& out, bool interpolated, float alpha) const;
    std::vector<TraceCollider> gatherColliders(bool interpolated, float alpha) const;
    glm::vec3 computeMouseAimPoint(
        const glm::vec2& cursorPos,
        const PresentedView& view,
        EntityId* outHoveredEnemyId = nullptr) const;
    glm::vec3 traceAimRay(
        const glm::vec3& origin, const glm::vec3& direction, EntityId* outHoveredEnemyId = nullptr) const;
    void firePlayerCannon(bool ignoreCooldown);
    SegmentHit traceWallAcrossBreech(const TankPose& pose) const;
    void queueShot(const TankEntity& tank, Projectile& projectile, float effectScale);
    void stepProjectiles(float dt);

    OBB floorBox_{};
    struct RampGeometry { RampSurface surface; OBB deck; OBB support; };
    std::vector<RampGeometry> ramps_{};
    const RampSurface* rampNear(const glm::vec3& position) const;
    float surfaceHeight(const glm::vec3& position) const;
    glm::vec2 driveBounds() const { return mapHalfExtents() - glm::vec2{1.65f}; }
    PropBody barricade_{};
    std::vector<OBB> walls_{};
    enum class DrumPhase { Intact, Primed, Blast, Debris };
    struct Drum
    {
        EntityId id{};
        OBB box{};
        DrumPhase phase{DrumPhase::Intact};
        float phaseElapsed{};
        bool solid() const { return phase == DrumPhase::Intact || phase == DrumPhase::Primed; }
    };
    std::vector<Drum> drums_{};
    void primeDrum(Drum& drum);
    void updateDrums(float dt);
    void explodeDrum(Drum& drum);
    void stepDebris(float dt);
    void resolveArenaContacts();

    TankEntity player_{};
    std::vector<EnemyEntity> enemies_{};
    std::vector<Projectile> projectiles_{};
    std::vector<shared::FXEvent> effects_{};
    std::vector<HitRecord> frameHits_{};
    std::vector<TraceCollider> displayedColliders_{};
    TrickshotController trickshot_{};
    std::optional<ZoomPick> queuedZoomPick_{};

    struct ExplosionBurst
    {
        glm::vec3 origin{0.0f};
        float elapsed{0.0f};
        float duration{0.45f};
    };

    std::vector<ExplosionBurst> explosionBursts_{};
    struct DebrisPiece
    {
        glm::vec3 prevPos{0.0f};
        glm::vec3 pos{0.0f};
        glm::quat prevRot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 velocity{0.0f};
        glm::vec3 angularVel{0.0f};
        glm::vec3 size{0.5f};
        shared::BoxModelKind kind{shared::BoxModelKind::DebrisWood};
        float age{0.0f};
        float lifetime{3.5f};
    };
    std::vector<DebrisPiece> debris_{};
    std::mt19937 rng_{std::random_device{}()};
    glm::vec3 worldAimPoint_{0.0f, 0.9f, -10.0f};
    glm::vec2 lastCursorPos_{640.0f, 360.0f};
    EntityId hoveredEnemyId_{kInvalidEntityId};
    EntityId nextEntityId_{1};
    std::uint32_t totalTargetHits_{0};
    shared::MatchOutcome matchOutcome_{shared::MatchOutcome::Playing};
    bool debugOverlay_{false};
    float playerDriveInput_{0.0f};
    EntityId editorSelectedId_{kInvalidEntityId};
    MapData map_{builtInMap()};
    bool pendingRestartNotice_{false};
    // Bumped whenever scene state may change outside const queries; keys the camera blocker cache.
    std::uint64_t stateRevision_{0};
    mutable std::vector<OBB> cameraBlockers_{};
    mutable std::uint64_t cameraBlockersRevision_{~std::uint64_t{0}};
    friend void runCp04UnitChecks();
    friend void runCp05UnitChecks();
};

void runCp01UnitChecks();
void runCp02UnitChecks();
void runCp04UnitChecks();
void runCp05UnitChecks();
} // namespace game
