#pragma once

#include "game/Enemy.h"
#include "game/GameHud.h"
#include "game/SoundBank.h"
#include "game/MapData.h"
#include "game/Physics.h"
#include "game/TankEntity.h"
#include "game/TimeManager.h"
#include "game/TrickshotController.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <memory>
#include <random>
#include <ranges>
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

// Enemy types live in game/Enemy.h (abstract Enemy + RedTankEnemy / HeavyTankEnemy / HoverEnemy).
using EnemyEntity = Enemy;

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

// One entry per in-flight projectile, parallel to RenderFrameSnapshot::shells, so main.cpp can
// give player, enemy, missile and mega rounds distinct smoke trails.
struct ShellTrailView
{
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    ProjectileKind kind{ProjectileKind::Shell};
    bool fromPlayer{false};
    std::uint32_t serial{0};
};

struct PreviewFrame : shared::RenderFrameSnapshot
{
    // Dash / mega gauges and the flag goal for the HUD.
    HudLoopState loop{};
    std::vector<ShellTrailView> shellTrails{};
    // Dying enemies: main.cpp keeps pouring smoke here so the wreck vanishes inside it.
    struct DeathSmogView
    {
        glm::vec3 position{0.0f};
        float age{0.0f};
        std::uint32_t id{0};
    };
    std::vector<DeathSmogView> deathSmogs{};
    // Mega shells are drawn larger than shells, with trailing motion-blur copies (blur 0..1).
    struct MegaShellView
    {
        glm::vec3 position{0.0f};
        glm::vec3 velocity{0.0f};
        float blur{0.0f};
    };
    std::vector<MegaShellView> megaShells{};
    // 0..1 acceleration the player feels (dash charge, Shift+Space shove): drives the motion blur
    // spline, the lens widening and the camera rumble.
    float playerAccelBlur{0.0f};
    // Enemy/world time multiplier from the dash slow (1 = normal); ambient dust falls at this rate.
    float worldTimeScale{1.0f};
    // Engine sound: planar speed / top dash speed, and throttle (drive input or Shift).
    float playerSpeedRatio{0.0f};
    float playerThrottle{0.0f};
    // 0..1 strength of the player's own grounded drive input this tick (0 while locked, airborne or idle).
    // Gates the player afterimage so knockback, flips and blasts do not smear the hull.
    float playerDriveInput{0.0f};
    // 0..1 motion-blur (afterimage) weight; eased to 0 while game time is slowed (dash slow, trickshot).
    float motionBlurWeight{1.0f};
    // 0..1 while the player flies a comic knockback (1 while spinning): enables blur echoes and glow.
    float playerComicLaunch{0.0f};
    // Player hull center: the renderer hides obstacles on the camera -> focus segment.
    glm::vec3 cameraFocusPos{0.0f};
    float cameraFocusRadius{1.2f};
    bool hasCameraFocus{false};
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
    auto enemies() const
    {
        return enemies_ | std::views::transform([](const std::unique_ptr<Enemy>& e) -> const Enemy& { return *e; });
    }
    const std::vector<Projectile>& projectiles() const { return projectiles_; }
    const std::vector<HitRecord>& frameHits() const { return frameHits_; }
    const TrickshotController& trickshot() const { return trickshot_; }
    // Dash (Shift) adds a light world slow-mo (down to 0.82x at full boost) on top of the trickshot slow.
    float timeScale() const
    {
        // Dash no longer slows the whole game: it slows only the enemies (worldSlow_, see fixedUpdate).
        return trickshot_.timeScale();
    }
    std::uint32_t totalTargetHits() const { return totalTargetHits_; }
    shared::MatchOutcome matchOutcome() const { return matchOutcome_; }
    bool debugOverlay() const { return debugOverlay_; }
    glm::vec2 mapHalfExtents() const { return {floorBox_.halfExtents.x, floorBox_.halfExtents.z}; }
    // Floor or ramp deck height under a point (read-only; render uses it to place ground scorch marks).
    float groundHeightAt(const glm::vec3& position) const { return surfaceHeight(position); }
    glm::vec3 boundFollowEye(glm::vec3 eye, const glm::vec3& playerPos) const;
    glm::vec3 fitCamera(const glm::vec3& anchor, const glm::vec3& desired, float& armLength, float dt,
        float wideWeight = 0.0f) const;
    glm::vec3 constrainCameraLook(const glm::vec3& eye, const glm::vec3& target, const glm::vec3& fallback) const;

    std::vector<shared::FXEvent> consumeEffects();
    // Sound cues queued during fixed ticks since the last call (played by main.cpp).
    std::vector<SoundCue> consumeSoundCues()
    {
        std::vector<SoundCue> cues;
        cues.swap(soundCues_);
        return cues;
    }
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
        EnemyType type,
        const glm::vec3& groundPos,
        float bodyYawRad,
        std::vector<glm::vec3> patrolWaypoints);
    // Range over enemies as references (storage is polymorphic unique_ptr).
    auto enemyView()
    {
        return enemies_ | std::views::transform([](std::unique_ptr<Enemy>& e) -> Enemy& { return *e; });
    }
    auto enemyView() const
    {
        return enemies_ | std::views::transform([](const std::unique_ptr<Enemy>& e) -> const Enemy& { return *e; });
    }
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
    // megaShot: the RMB trickshot round. guideTarget: an airborne trickshot bends toward this enemy.
    void firePlayerCannon(bool ignoreCooldown, bool megaShot = false, EntityId guideTarget = kInvalidEntityId);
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
    // Explosive attacks (drums, missiles, mega shells) launch every tank in range with a comic Blast;
    // plain shells only knock back (TankEntity::applyHitImpulse).
    struct ExplosionSpec
    {
        glm::vec3 center{0.0f};
        float radius{8.5f};
        int damage{45};
        EntityId ownerId{kInvalidEntityId}; // this tank is not hurt by its own blast
        float fxScale{0.0f};                // 0 = caller already emitted the effect
        bool primeDrums{true};
    };
    void applyExplosion(const ExplosionSpec& spec);
    // Shift+LMB (not zoomed) with a full dash gauge: homing missiles at the nearest enemies.
    void fireMissileSalvo(const glm::vec3& aimForwardXZ);
    // Shift+Space: blast behind the hull, fast forward shove, full dash charge.
    void launchExplosiveDash(const glm::vec3& aimForwardXZ);
    void checkDashImpacts();
    float explosiveDashCooldown_{0.0f};
    std::vector<SoundCue> soundCues_{};
    void cue(SoundId id, const glm::vec3& position, float volume = 1.0f, float pitch = 1.0f)
    {
        if (soundCues_.size() < 64)
            soundCues_.push_back({id, position, volume, pitch});
    }
    ZoomPick autoLockPick(const ZoomPick& raw, const PresentedView& view) const;
    float dashGauge_{0.0f};
    float prevDashCharge_{0.0f}; // last tick's dash charge: the rising edge plays the rev sound
    float worldSlow_{1.0f}; // enemy time multiplier while the player dashes
    std::uint32_t projectileSerial_{0};
    glm::vec3 goalPos_{0.0f};
    bool hasGoal_{false};
    bool goalReached_{false};
    void stepDebris(float dt);
    void resolveArenaContacts();

    TankEntity player_{};
    std::vector<std::unique_ptr<Enemy>> enemies_{};
    float motionBlurWeight_{1.0f};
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
    friend void runCp04UnitChecks();
    friend void runCp05UnitChecks();
};

void runCp01UnitChecks();
void runCp02UnitChecks();
void runCp04UnitChecks();
void runCp05UnitChecks();
} // namespace game
