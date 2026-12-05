#pragma once

#include <cstdint>

#include "game/Physics.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <random>
#include <span>

namespace game
{
struct RampSurface
{
    float minX{9.0f};
    float maxX{14.5f};
    float startZ{14.0f};
    float endZ{6.5f};
    float topHeight{2.8f};

    bool containsXZ(float x, float z) const
    {
        return x >= minX && x <= maxX && z <= startZ && z >= endZ;
    }

    float heightAt(float x, float z) const;
    float slopePitchRad() const;
};

struct TankSpec
{
    glm::vec3 bodyHalfExtents{1.10f, 0.45f, 1.50f};
    glm::vec3 bodyLocalOffset{0.0f, 0.45f, 0.0f};

    glm::vec3 turretMount{0.0f, 0.90f, 0.0f};
    glm::vec3 turretHalfExtents{0.70f, 0.30f, 0.80f};
    glm::vec3 turretLocalOffset{0.0f, 0.30f, 0.0f};

    glm::vec3 barrelHinge{0.0f, 0.30f, -0.75f};
    glm::vec3 barrelHalfExtents{0.12f, 0.12f, 0.85f};
    glm::vec3 barrelLocalOffset{0.0f, 0.0f, -0.85f};
    glm::vec3 muzzleOffset{0.0f, 0.0f, -1.75f};

    float roadWheelRadius{0.176f};
    float trackHalfSpacing{0.813f};

    bool comicManeuvers{true};
    float moveSpeed{8.5f};
    float boostSpeedMultiplier{2.85f};
    float turnSpeedRad{14.0f};
    float airControlAccel{5.5f};
    float gravity{15.5f};
    float manualAimSpeedRad{1.8f};
    float minPitchRad{-0.75f};
    float maxPitchRad{1.05f};

    float fireCooldownSec{0.35f};
    float projectileSpeed{32.0f};
    float projectileLifetimeSec{2.5f};
    int projectileDamage{25};
    int maxHp{100};
};

TankSpec makeSandTankSpec();
TankSpec makeHoverEnemySpec();

using shared::TankPose;

// Shell: plain cannon round, knockback only. Missile: super-jump homing round. MegaShell: blue-gauge round.
// Missile and MegaShell explode on contact or expiry (ArenaScene::applyExplosion -> comic Blast launch).
enum class ProjectileKind : std::uint8_t
{
    Shell = 0,
    Missile,
    MegaShell,
};

struct Projectile
{
    EntityId ownerId{kInvalidEntityId};
    glm::vec3 prevPos{0.0f};
    glm::vec3 pos{0.0f};
    glm::vec3 velocity{0.0f};
    float remainingLife{0.0f};
    int damage{25};
    bool pendingRemoval{false};
    ProjectileKind kind{ProjectileKind::Shell};
    EntityId homingTarget{kInvalidEntityId}; // Missile, or an airborne trickshot shell.
    float homingRate{0.0f};                  // rad/s steering toward homingTarget (non-missile shells)
    float blastRadius{0.0f};                 // Missile / MegaShell only.
    bool trickshot{false};                   // fired from the RMB trickshot zoom (mega shell, motion blur)
    std::uint32_t serial{0};                 // unique per shot: render tracks each smoke trail by it
};

enum class ComicImpact : std::uint8_t
{
    Hit = 0, // shell impact: fast backward tumbles along the shell path
    Fire,    // own cannon recoil: a quick back-flip hop
    Blast,     // explosion: tall launch with twisting spins
    BlastDash, // Shift+Space: forward hop with flips and a twist, air control kept
};

class TankEntity
{
public:
    void reset(EntityId id, const glm::vec3& groundPos, float bodyYawRad, const TankSpec& spec = {});
    void beginTick(float dt);

    void applyDrive(
        float moveForwardInput,
        float moveRightInput,
        bool boostActive,
        float dt,
        const RampSurface* ramp = nullptr,
        std::span<const OBB> solidObstacles = {},
        glm::vec2 arenaHalfExtents = glm::vec2{23.0f},
        const glm::vec3* playerForwardXZ = nullptr);
    bool updateDriveTiltLock();
    void resetHullToAim(const glm::vec3& aimForwardXZ);
    // Editor move: place the hull on new ground, keep HP, facing and turret; clear motion and air state.
    void teleport(const glm::vec3& groundPos);
    void triggerExplosionJump(const glm::vec3& horizontalDirXZ, bool enhanced = false);
    // Shift+Space: a blast behind the hull throws it forward in a spinning hop and fills the dash charge,
    // so holding Shift after landing keeps the top speed.
    void triggerExplosiveDash(const glm::vec3& dirXZ);
    // Holding Shift while driving builds dash charge (0..1) that keeps raising the top speed.
    float dashCharge() const { return dashCharge_; }
    // 0..1 how much of the Shift+Space blast shove is still pushing the hull.
    float dashSlideRatio() const;
    // Ends the charge. stunSeconds > 0 also stops the hull and ignores drive input for that long
    // (hitting a wall); 0 only clears the charge (a ram already launched the hull).
    void haltDash(float stunSeconds);
    void applyFireRecoil(const glm::vec3& fireForward);
    // Normal (non-explosive) shell hit: knockback only (push + small hop, no spin). Explosions use
    // applyComicLaunch(ComicImpact::Blast, ...) instead.
    void applyHitImpulse(const glm::vec3& hitPoint, const glm::vec3& impulseDir);
    void applyBlastVelocity(const glm::vec3& deltaVelocity);
    // Exaggerated cartoon knockback (ragdoll-sandbox style): a big arc away from the source while the
    // hull spins a whole number of fast turns, so it lands in its launch orientation.
    // The impact kind picks the spin: Hit tumbles backward, Fire back-flips, Blast spins up with a twist.
    // Air control is suspended for a kind-specific time so the arc reads before the player steers again.
    void applyComicLaunch(ComicImpact impact, const glm::vec3& awayDir, float power = 1.0f);
    // True for the whole launch arc (until landing), not only while air control is locked.
    bool isComicLaunched() const { return curr_.airborne && comicFlight_; }
    // 0..1 while the scripted comic spin is still turning (drives render blur and glow).
    float comicSpinProgress() const { return comicSpinTotal_ > 1e-4f ? comicSpinRemaining_ / comicSpinTotal_ : 0.0f; }
    bool isWallRiding() const { return curr_.airborne && wallRiding_; }
    void applyContactImpulse(const glm::vec3& point, const glm::vec3& impulse, bool applyTorque);
    void separateContact(const glm::vec3& displacement, const RampSurface* ramp, const glm::vec2& arenaHalfExtents);
    glm::vec3 contactVelocity() const;
    OBB contactHull() const;
    Physics::ContactMotion contactMotion() const;
    void adjustManualAim(float turretTurnInput, float barrelPitchInput, float dt);
    void aimAt(const glm::vec3& worldTarget, bool syncPrev = false);

    TankPose evaluatePose() const;
    TankPose evaluatePose(float alpha, const RampSurface* ramp = nullptr) const;
    glm::vec3 interpolatedPosition(float alpha) const;
    glm::vec3 interpolatedForwardXZ(float alpha) const;

    bool tryFire(Projectile& outProjectile, bool ignoreCooldown = false);
    void applyDamage(int amount);

    EntityId id() const { return id_; }
    int hp() const { return hp_; }
    int maxHp() const { return spec_.maxHp; }
    bool alive() const { return hp_ > 0; }
    bool isAirborne() const { return curr_.airborne; }
    bool isRollingFromContact() const { return groundRollActive_; }
    bool isInRecoilHop() const { return curr_.airborne && recoilHopActive_; }
    bool tookOffThisTick() const { return tookOffThisTick_; }
    float heightAboveGround(const RampSurface* ramp = nullptr) const;
    float cooldownRemaining() const { return cooldownRemaining_; }
    float driveBasisYaw() const { return driveBasisYaw_; }
    float boostBlend() const { return boostBlend_; }
    const glm::vec3& position() const { return curr_.bodyPos; }
    const glm::vec3& velocity() const { return curr_.velocity; }
    const TankSpec& spec() const { return spec_; }

private:
    struct ControlState
    {
        glm::vec3 bodyPos{0.0f};
        glm::quat bodyRot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 velocity{0.0f};
        glm::vec3 angularVel{0.0f};
        float bodyYaw{0.0f};
        float bodyPitch{0.0f};
        float turretYaw{0.0f};
        float barrelPitch{0.0f};
        float barrelRecoil{};
        glm::vec2 wheelSpinRad{0.0f};
        bool airborne{false};
        bool onRamp{false};
    };

    TankPose evaluateFromState(const ControlState& state) const;
    glm::quat buildBodyRotation(float yaw, float pitch) const;
    void beginAirborneImpact();

    EntityId id_{kInvalidEntityId};
    TankSpec spec_{};
    ControlState prev_{};
    ControlState curr_{};
    int hp_{100};
    float cooldownRemaining_{0.0f};
    bool tookOffThisTick_{false};
    int airRecoilCount_{0};
    float barrelReturnTime_{0.26f};
    float landingStartHeight_{0.0f};
    float landingAlignment_{0.0f};
    bool recoilHopActive_{false};
    bool groundRollActive_{false};
    bool recoilSettleActive_{false};
    float recoilSettleElapsed_{0.0f};
    float recoilSettleDuration_{0.85f};
    glm::quat recoilStartRot_{1.0f, 0.0f, 0.0f, 0.0f};
    bool driveTiltLocked_{false};
    bool hullAlignActive_{false};
    float hullAlignElapsed_{0.0f};
    float hullAlignDuration_{0.80f};
    float hullAlignStartYaw_{0.0f};
    float hullAlignTargetYaw_{0.0f};
    glm::quat hullAlignStartRot_{1.0f, 0.0f, 0.0f, 0.0f};
    float driveBasisYaw_{0.0f};
    glm::vec3 recoilSlideVelXZ_{0.0f};
    float boostBlend_{0.0f};
    float dashCharge_{0.0f};
    float dashHalt_{0.0f};
    float launchLock_{0.0f};
    bool comicFlight_{false};
    glm::vec3 comicSpinAxisLocal_{1.0f, 0.0f, 0.0f};
    float comicSpinRemaining_{0.0f}; // rad left of the scripted spin
    float comicSpinTotal_{0.0f};
    float comicSpinRate_{0.0f};      // rad/s
    float bankRoll_{0.0f}; // smoothed lean into turns (rad, about the hull's forward axis)
    bool wallRiding_{false};
    float wallRideTime_{0.0f};
    float wallContactGap_{0.0f};
    glm::vec3 wallNormal_{0.0f, 0.0f, 1.0f};
    void updateWallRide(const glm::vec3& pushOut, const glm::vec3& moveDirXZ, float moveInputLen, float dt);
    std::mt19937 rng_{std::random_device{}()};
};
} // namespace game
