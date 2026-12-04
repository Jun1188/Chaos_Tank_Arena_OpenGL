#include "game/TankEntity.h"
#include "game/LiveTuning.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace game
{
namespace
{
constexpr float kBarrelReturnSeconds = 0.26f;
constexpr float kBarrelTravel = 0.55f;
constexpr float kMaxAirRiseSpeed = 17.5f;
constexpr float kDashChargeSeconds = 2.2f;     // holding Shift this long reaches full dash charge
constexpr float kDashChargeSpeedBonus = 1.1f;  // full charge = boosted speed x 2.1 (~51 m/s)
constexpr float kExplosiveDashSpeed = 26.0f;   // Shift+Space shove on top of the drive speed
constexpr float kMaxGroundSpeed = 60.0f;

float smoothProgress(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

inline float maxHullSpin() { return liveTuning().flip.maxSpin; }

// The relative quaternion keeps sub-milliradian gaps measurable in float.
float rotationGap(const glm::quat& from, const glm::quat& to)
{
    const glm::quat delta = glm::conjugate(from) * to;
    return 2.0f * std::atan2(glm::length(glm::vec3{delta.x, delta.y, delta.z}), std::abs(delta.w));
}

glm::quat limitedSlerp(const glm::quat& from, const glm::quat& to, float weight, float budgetRad)
{
    const float gap = rotationGap(from, to);
    if (gap == 0.0f || budgetRad <= 0.0f)
        return from;
    return glm::normalize(glm::slerp(from, to, std::min(weight, budgetRad / gap)));
}

float barrelReturnWeight(float t)
{
    const float phase = glm::pi<float>() * 1.8f * t;
    const float sinc = phase < 1e-5f ? 1.0f : std::sin(phase) / phase;
    return sinc * std::exp(-2.6f * t) * (1.0f - t);
}

float wrapAnglePi(float angle)
{
    while (angle > glm::pi<float>())
        angle -= glm::two_pi<float>();
    while (angle < -glm::pi<float>())
        angle += glm::two_pi<float>();
    return angle;
}

float lerpAngle(float a, float b, float t)
{
    return a + wrapAnglePi(b - a) * t;
}

OBB makePartOBB(const glm::mat4& partWorld, const glm::vec3& localOffset, const glm::vec3& halfExtents)
{
    OBB obb{};
    obb.center = glm::vec3(partWorld * glm::vec4(localOffset, 1.0f));
    obb.axes = glm::mat3(partWorld);
    obb.halfExtents = halfExtents;
    return obb;
}

glm::mat4 makePartDrawMatrix(const glm::mat4& partWorld, const glm::vec3& localOffset, const glm::vec3& halfExtents)
{
    const glm::mat4 offset = glm::translate(glm::mat4{1.0f}, localOffset);
    const glm::mat4 scale = glm::scale(glm::mat4{1.0f}, halfExtents * 2.0f);
    return partWorld * offset * scale;
}

void resolveRampSideAndBackWalls(
    glm::vec3& pos,
    glm::vec3& vel,
    float previousBottomY,
    bool wasOnRamp,
    float radiusXZ,
    const RampSurface* ramp)
{
    if (ramp == nullptr || wasOnRamp)
        return;

    const float minX = ramp->minX - radiusXZ;
    const float maxX = ramp->maxX + radiusXZ;
    const float minZ = ramp->endZ - radiusXZ;
    const float maxZ = ramp->startZ;

    if (pos.x <= minX || pos.x >= maxX || pos.z <= minZ || pos.z >= maxZ)
        return;

    const float sampleX = std::clamp(pos.x, ramp->minX, ramp->maxX);
    const float sampleZ = std::clamp(pos.z, ramp->endZ, ramp->startZ);
    const float deckY = ramp->heightAt(sampleX, sampleZ);

    // Allow smooth entry from the low front lip or landing onto the deck from above.
    if (deckY <= 0.45f || previousBottomY + 0.35f >= deckY)
        return;

    const float penLeft = pos.x - minX;
    const float penRight = maxX - pos.x;
    const float penBack = pos.z - minZ;

    if (penLeft <= penRight && penLeft <= penBack)
    {
        pos.x = minX;
        vel.x = std::min(vel.x, 0.0f);
    }
    else if (penRight <= penLeft && penRight <= penBack)
    {
        pos.x = maxX;
        vel.x = std::max(vel.x, 0.0f);
    }
    else
    {
        pos.z = minZ;
        vel.z = std::min(vel.z, 0.0f);
    }
}

void resolveSolidObstacles(glm::vec3& bodyPos, glm::vec3& velocity, const glm::quat& rotation,
    std::span<const OBB> obstacles, const TankSpec& spec, float restitution = 0.0f)
{
    const auto axes = glm::mat3_cast(rotation);
    const OBB hull{bodyPos + axes * spec.bodyLocalOffset, axes, spec.bodyHalfExtents};
    Physics::resolveSolidContacts(hull, bodyPos, velocity, obstacles, restitution);
}

float minBodyYAboveSurface(const glm::quat& rot, const TankSpec& spec)
{
    const glm::mat3 axes = glm::mat3_cast(rot);
    const float centerOffsetY = (axes * spec.bodyLocalOffset).y;
    const float supportExtentY =
        std::abs(axes[0].y) * spec.bodyHalfExtents.x +
        std::abs(axes[1].y) * spec.bodyHalfExtents.y +
        std::abs(axes[2].y) * spec.bodyHalfExtents.z;
    return std::max(0.0f, supportExtentY - centerOffsetY);
}
} // namespace

float RampSurface::heightAt(float x, float z) const
{
    if (!containsXZ(x, z))
        return 0.0f;

    const float span = std::max(startZ - endZ, 1e-4f);
    const float t = std::clamp((startZ - z) / span, 0.0f, 1.0f);
    return t * topHeight;
}

float RampSurface::slopePitchRad() const
{
    return std::atan2(topHeight, std::max(startZ - endZ, 1e-4f));
}

TankSpec makeSandTankSpec()
{
    // sand-tank.glb: Y-up, -Z forward. Bounds include fixed tracks; pivots are node-local.
    TankSpec spec{};
    spec.bodyHalfExtents = {1.13f, 0.435f, 1.51f};
    spec.bodyLocalOffset = {0.0f, 0.435f, -0.03f};
    spec.turretMount = {0.0f, 0.79f, 0.29f};
    spec.turretHalfExtents = {0.70f, 0.291f, 0.8265f};
    spec.turretLocalOffset = {0.0f, 0.256f, -0.0515f};
    spec.barrelHinge = {0.0f, 0.32f, -0.86f};
    spec.barrelHalfExtents = {0.115f, 0.115f, 1.026f};
    spec.barrelLocalOffset = {0.0f, 0.0f, -0.974f};
    spec.muzzleOffset = {0.0f, 0.0f, -2.01f};
    return spec;
}

TankSpec makeHoverEnemySpec()
{
    // hover-enemy-v4.glb: +Z nose/sensor/barrel rotated 180 deg around Y to match -Z forward, hovering high (+2.25m).
    TankSpec spec{};
    spec.bodyHalfExtents = {1.32f, 0.46f, 1.16f};
    spec.bodyLocalOffset = {0.0f, 1.80f, 0.06f};
    spec.turretMount = {0.0f, 2.25f, 0.0f};
    spec.turretHalfExtents = {1.56f, 0.62f, 1.15f};
    spec.turretLocalOffset = {0.0f, 0.28f, 0.08f};
    spec.barrelHinge = {0.0f, -0.596f, -0.62f};
    spec.barrelHalfExtents = {0.18f, 0.18f, 0.74f};
    spec.barrelLocalOffset = {0.0f, 0.0f, -0.745f};
    spec.muzzleOffset = {0.0f, 0.0f, -1.50f};
    spec.roadWheelRadius = 0.0f;
    spec.comicManeuvers = false;
    spec.moveSpeed = 6.2f;
    spec.turnSpeedRad = 7.8f;
    spec.fireCooldownSec = 1.65f;
    spec.projectileSpeed = 26.0f;
    spec.projectileDamage = 15;
    return spec;
}

glm::quat TankEntity::buildBodyRotation(float yaw, float pitch) const
{
    const glm::quat qYaw = glm::angleAxis(yaw, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::quat qPitch = glm::angleAxis(pitch, glm::vec3{1.0f, 0.0f, 0.0f});
    return glm::normalize(qYaw * qPitch);
}

void TankEntity::reset(EntityId id, const glm::vec3& groundPos, float bodyYawRad, const TankSpec& spec)
{
    id_ = id;
    spec_ = spec;
    curr_ = ControlState{};
    curr_.bodyPos = groundPos;
    curr_.bodyYaw = wrapAnglePi(bodyYawRad);
    curr_.bodyPitch = 0.0f;
    curr_.bodyRot = buildBodyRotation(curr_.bodyYaw, curr_.bodyPitch);
    curr_.velocity = glm::vec3{0.0f};
    curr_.angularVel = glm::vec3{0.0f};
    curr_.turretYaw = 0.0f;
    curr_.barrelPitch = 0.0f;
    curr_.airborne = false;
    curr_.onRamp = false;
    prev_ = curr_;
    hp_ = spec_.maxHp;
    cooldownRemaining_ = 0.0f;
    barrelReturnTime_ = kBarrelReturnSeconds;
    landingStartHeight_ = landingAlignment_ = 0.0f;
    tookOffThisTick_ = false;
    airRecoilCount_ = 0;
    recoilHopActive_ = false;
    groundRollActive_ = false;
    recoilSettleActive_ = false;
    recoilSettleElapsed_ = 0.0f;
    recoilStartRot_ = curr_.bodyRot;
    hullAlignActive_ = false;
    hullAlignElapsed_ = 0.0f;
    hullAlignStartYaw_ = curr_.bodyYaw;
    hullAlignTargetYaw_ = curr_.bodyYaw;
    hullAlignStartRot_ = curr_.bodyRot;
    driveBasisYaw_ = curr_.bodyYaw;
    recoilSlideVelXZ_ = glm::vec3{0.0f};
    driveTiltLocked_ = false;
    boostBlend_ = 0.0f;
    dashCharge_ = 0.0f;
    dashHalt_ = 0.0f;
    launchLock_ = 0.0f;
    comicFlight_ = false;
    comicSpinRemaining_ = comicSpinTotal_ = comicSpinRate_ = 0.0f;
    bankRoll_ = 0.0f;
    wallRiding_ = false;
    wallRideTime_ = wallContactGap_ = 0.0f;
}

void TankEntity::teleport(const glm::vec3& groundPos)
{
    curr_.bodyPos = groundPos;
    curr_.velocity = glm::vec3{0.0f};
    curr_.angularVel = glm::vec3{0.0f};
    curr_.airborne = false;
    curr_.onRamp = false;
    recoilHopActive_ = groundRollActive_ = recoilSettleActive_ = false;
    recoilSlideVelXZ_ = glm::vec3{0.0f};
    tookOffThisTick_ = false;
    airRecoilCount_ = 0;
    prev_ = curr_;
}

void TankEntity::beginTick(float dt)
{
    prev_ = curr_;
    barrelReturnTime_ = std::min(kBarrelReturnSeconds, barrelReturnTime_ + dt);
    curr_.barrelRecoil = kBarrelTravel * barrelReturnWeight(barrelReturnTime_ / kBarrelReturnSeconds);
    cooldownRemaining_ = std::max(0.0f, cooldownRemaining_ - dt);
    tookOffThisTick_ = false;
}

float TankEntity::heightAboveGround(const RampSurface* ramp) const
{
    const float surfaceY = ramp ? ramp->heightAt(curr_.bodyPos.x, curr_.bodyPos.z) : 0.0f;
    return std::max(0.0f, curr_.bodyPos.y - surfaceY);
}

glm::vec3 TankEntity::interpolatedPosition(float alpha) const
{
    return glm::mix(prev_.bodyPos, curr_.bodyPos, std::clamp(alpha, 0.0f, 1.0f));
}

glm::vec3 TankEntity::interpolatedForwardXZ(float alpha) const
{
    const float yaw = lerpAngle(prev_.bodyYaw, curr_.bodyYaw, std::clamp(alpha, 0.0f, 1.0f));
    return glm::vec3{-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

void TankEntity::resetHullToAim(const glm::vec3& aimForwardXZ)
{
    if (!alive())
        return;

    glm::vec3 flatAim{aimForwardXZ.x, 0.0f, aimForwardXZ.z};
    const float len = glm::length(flatAim);
    const float desiredYaw = (len > 1e-4f)
        ? std::atan2(-flatAim.x / len, -flatAim.z / len)
        : curr_.bodyYaw;

    curr_.angularVel = glm::vec3{0.0f};
    recoilSlideVelXZ_ = glm::vec3{0.0f};
    recoilHopActive_ = false;
    groundRollActive_ = false;
    recoilSettleActive_ = false;

    landingStartHeight_ = landingAlignment_ = 0.0f;
    hullAlignActive_ = true;
    hullAlignElapsed_ = 0.0f;
    hullAlignStartYaw_ = curr_.bodyYaw;
    hullAlignTargetYaw_ = wrapAnglePi(desiredYaw);
    hullAlignStartRot_ = curr_.bodyRot;
    driveBasisYaw_ = hullAlignTargetYaw_;
}

void TankEntity::triggerExplosionJump(const glm::vec3& horizontalDirXZ, bool enhanced)
{
    if (!alive())
        return;

    glm::vec3 baseDir{horizontalDirXZ.x, 0.0f, horizontalDirXZ.z};
    const float len = glm::length(baseDir);
    if (len > 1e-4f)
        baseDir /= len;
    else
        baseDir = glm::vec3{-std::sin(curr_.bodyYaw), 0.0f, -std::cos(curr_.bodyYaw)};

    std::uniform_real_distribution<float> angleJitterDist(-0.90f, 0.90f);
    std::uniform_real_distribution<float> horizSpeedDist(6.0f, 10.5f);
    std::uniform_real_distribution<float> upSpeedDist(14.5f, 16.0f);
    std::uniform_real_distribution<float> pitchSpinDist(5.0f, 10.0f);
    std::uniform_real_distribution<float> yawSpinDist(-6.5f, 6.5f);
    std::uniform_real_distribution<float> rollSpinDist(4.5f, 9.5f);
    std::uniform_int_distribution<int> signDist(0, 1);

    const float jitter = angleJitterDist(rng_);
    const float c = std::cos(jitter);
    const float s = std::sin(jitter);
    const glm::vec3 randomizedDir{
        baseDir.x * c - baseDir.z * s,
        0.0f,
        baseDir.x * s + baseDir.z * c};

    const float pitchSign = signDist(rng_) == 0 ? 1.0f : -1.0f;
    const float rollSign = signDist(rng_) == 0 ? 1.0f : -1.0f;

    const glm::vec3 carry{curr_.velocity.x, 0.0f, curr_.velocity.z};
    const glm::vec3 launch = enhanced ? baseDir * 18.5f : randomizedDir * horizSpeedDist(rng_);
    curr_.velocity = carry * 0.35f + launch + glm::vec3{0.0f, upSpeedDist(rng_), 0.0f};
    curr_.angularVel = glm::vec3{
        pitchSign * pitchSpinDist(rng_),
        yawSpinDist(rng_),
        rollSign * rollSpinDist(rng_)};
    curr_.airborne = true;
    curr_.onRamp = false;
    recoilHopActive_ = false;
    groundRollActive_ = false;
    recoilSettleActive_ = false;
    hullAlignActive_ = false;
    airRecoilCount_ = 0;
    landingStartHeight_ = landingAlignment_ = 0.0f;
    tookOffThisTick_ = true;
}

void TankEntity::triggerExplosiveDash(const glm::vec3& dirXZ)
{
    if (!alive() || curr_.airborne)
        return;
    glm::vec3 dir{dirXZ.x, 0.0f, dirXZ.z};
    const float len = glm::length(dir);
    dir = len > 1e-4f ? dir / len : glm::vec3{-std::sin(curr_.bodyYaw), 0.0f, -std::cos(curr_.bodyYaw)};
    // The slide term decays over ~0.3 s on top of the boosted drive speed.
    recoilSlideVelXZ_ = dir * kExplosiveDashSpeed;
    dashCharge_ = 1.0f;
    dashHalt_ = 0.0f;
    boostBlend_ = 1.0f;
    curr_.bodyYaw = std::atan2(-dir.x, -dir.z);
}

void TankEntity::haltDash(float stunSeconds)
{
    dashCharge_ = 0.0f;
    recoilSlideVelXZ_ = glm::vec3{0.0f};
    if (stunSeconds > 0.0f)
    {
        dashHalt_ = stunSeconds;
        boostBlend_ = 0.0f;
        curr_.velocity.x = 0.0f;
        curr_.velocity.z = 0.0f;
    }
}

void TankEntity::applyFireRecoil(const glm::vec3& fireForward)
{
    if (!alive())
        return;

    barrelReturnTime_ = 0.0f;
    curr_.barrelRecoil = kBarrelTravel;
    if (!spec_.comicManeuvers)
        return;

    landingStartHeight_ = landingAlignment_ = 0.0f;
    glm::vec3 recoilDir = -fireForward;
    const float len = glm::length(recoilDir);
    recoilDir = (len > 1e-4f) ? (recoilDir / len) : glm::vec3{0.0f, 0.0f, 1.0f};

    std::uniform_real_distribution<float> kickJitterDist(0.92f, 1.24f);
    std::uniform_real_distribution<float> wobbleDist(-3.2f, 3.2f);
    const float mult = kickJitterDist(rng_);

    const glm::vec3 recoilHoriz{recoilDir.x, 0.0f, recoilDir.z};
    const float horizLen = glm::length(recoilHoriz);
    const glm::vec3 recoilXZ = (horizLen > 1e-4f) ? (recoilHoriz / horizLen) : glm::vec3{0.0f, 0.0f, 1.0f};

    const glm::vec3 worldTorqueAxis = glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, recoilXZ);
    glm::vec3 localTorqueAxis = glm::inverse(curr_.bodyRot) * worldTorqueAxis;
    localTorqueAxis.z *= 1.60f; // Emphasize lateral-fire roll kick vs forward-fire nose-up pitch.

    if (curr_.airborne)
    {
        // Airborne recoil diminishes exponentially on repeated mid-air shots so the tank cannot fly forever.
        const float decay = std::pow(0.55f, static_cast<float>(airRecoilCount_));
        ++airRecoilCount_;

        const float upAllowance = (curr_.bodyPos.y < 6.5f) ? (3.6f * decay * mult) : 0.0f;
        curr_.velocity += recoilXZ * (18.0f * decay * mult) + glm::vec3{0.0f, upAllowance, 0.0f};
        curr_.velocity.y = std::min(curr_.velocity.y, kMaxAirRiseSpeed);
        curr_.angularVel += localTorqueAxis * (14.0f * decay * mult) +
                            glm::vec3{wobbleDist(rng_), wobbleDist(rng_), wobbleDist(rng_)} * decay;
        recoilSettleActive_ = false;
        hullAlignActive_ = false;
    }
    else
    {
        // Grounded recoil: a comic back-flip hop away from the muzzle, then a clean landing.
        curr_.bodyPos.y += 0.03f;
        applyComicLaunch(ComicImpact::Fire, recoilXZ, mult);
        airRecoilCount_ = 1;
        groundRollActive_ = false;
    }
}

void TankEntity::applyHitImpulse(const glm::vec3& hitPoint, const glm::vec3& impulseDir)
{
    glm::vec3 dir = impulseDir;
    const float len = glm::length(dir);
    dir = (len > 1e-4f) ? (dir / len) : glm::vec3{0.0f, 0.0f, -1.0f};

    (void)hitPoint;
    // Normal shells only knock back: a shove along the shell path plus a short hop, no tumble.
    const glm::vec3 pushXZ = glm::length(glm::vec2{dir.x, dir.z}) > 1e-4f
        ? glm::normalize(glm::vec3{dir.x, 0.0f, dir.z})
        : glm::vec3{std::sin(curr_.bodyYaw), 0.0f, std::cos(curr_.bodyYaw)};
    const glm::vec3 carry = contactVelocity() * 0.4f;
    curr_.velocity = glm::vec3{carry.x, std::max(carry.y, 0.0f), carry.z} + pushXZ * 9.0f
        + glm::vec3{0.0f, 4.2f, 0.0f};
    curr_.angularVel = glm::vec3{0.0f};
    comicSpinRemaining_ = 0.0f;
    beginAirborneImpact();
}

void TankEntity::beginAirborneImpact()
{
    recoilSlideVelXZ_ = glm::vec3{0.0f};
    landingStartHeight_ = landingAlignment_ = 0.0f;
    curr_.airborne = true;
    curr_.onRamp = false;
    recoilHopActive_ = false;
    groundRollActive_ = false;
    recoilSettleActive_ = false;
    hullAlignActive_ = false;
}

void TankEntity::applyBlastVelocity(const glm::vec3& deltaVelocity)
{
    curr_.velocity = contactVelocity() + deltaVelocity;
    const float speed = glm::length(curr_.velocity);
    if (speed > 38.0f)
        curr_.velocity *= 38.0f / speed;
    curr_.velocity.y = std::min(kMaxAirRiseSpeed, curr_.velocity.y);
    beginAirborneImpact();
}

void TankEntity::applyComicLaunch(ComicImpact impact, const glm::vec3& awayDir, float power)
{
    glm::vec3 away{awayDir.x, 0.0f, awayDir.z};
    const float awayLength = glm::length(away);
    // Straight down/up hits fall back to pushing the hull backward.
    away = awayLength > 1e-4f ? away / awayLength
        : glm::vec3{std::sin(curr_.bodyYaw), 0.0f, std::cos(curr_.bodyYaw)};
    power = std::clamp(power, 0.3f, 1.6f);

    // Per-kind launch: speeds (m/s), whole spin turns and air-control lock (s).
    float horizontalSpeed = 17.0f;
    float upSpeed = 15.5f;
    float turns = 3.0f;
    float lockSeconds = 0.9f;
    // Tumble axis: the top tips away from the source (rotation about the travel-normal axis).
    glm::vec3 axisWorld = glm::normalize(glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, away));
    switch (impact)
    {
    case ComicImpact::Hit:
        horizontalSpeed = 18.0f * power;
        upSpeed = 16.0f * power;
        turns = power > 0.75f ? 5.0f : 4.0f;
        lockSeconds = 0.9f;
        break;
    case ComicImpact::Fire:
        horizontalSpeed = 9.5f * power;
        upSpeed = 11.5f * power;
        turns = 2.0f;
        lockSeconds = 0.45f;
        break;
    case ComicImpact::SuperJump:
        horizontalSpeed = 16.0f * power;
        upSpeed = 17.5f;
        turns = 3.0f;
        lockSeconds = 0.0f; // the player keeps air control during a super jump
        axisWorld = glm::normalize(axisWorld + glm::vec3{0.0f, 0.25f, 0.0f});
        break;
    case ComicImpact::Blast:
    {
        horizontalSpeed = 15.0f * power;
        upSpeed = 17.5f * power;
        turns = power > 0.8f ? 7.0f : 5.0f;
        lockSeconds = 1.0f;
        // Twist: blend in a yaw spin and a random lean so blasts read as a wild corkscrew.
        std::uniform_real_distribution<float> lean(-0.35f, 0.35f);
        axisWorld = glm::normalize(axisWorld + glm::vec3{0.0f, 0.65f, 0.0f} + away * lean(rng_));
        break;
    }
    }

    // Replace (not add) the motion so repeated hits never stack into a jittery mess.
    curr_.velocity = away * horizontalSpeed + glm::vec3{0.0f, std::min(upSpeed, kMaxAirRiseSpeed), 0.0f};
    curr_.angularVel = glm::vec3{0.0f};
    beginAirborneImpact();

    // Finish the spin in ~75% of the predicted flight (rise + faster fall) so the landing settle is short.
    // Whole turns about a fixed hull-local axis return the hull to its launch orientation.
    const float rise = std::min(upSpeed, kMaxAirRiseSpeed);
    const float flightTime = std::max(0.45f, rise / spec_.gravity * 1.86f);
    comicSpinAxisLocal_ = glm::normalize(glm::inverse(curr_.bodyRot) * axisWorld);
    comicSpinTotal_ = comicSpinRemaining_ = turns * glm::two_pi<float>();
    comicSpinRate_ = std::clamp(comicSpinTotal_ / (flightTime * 0.7f), 12.0f, 55.0f);
    launchLock_ = std::max(launchLock_, lockSeconds);
    comicFlight_ = true;
    dashCharge_ = 0.0f; // any comic launch ends a charge dash
}

// Wall ride: while flying from a comic launch, steering into a wall sticks the hull to it and
// carries it along the face with low gravity. Releasing input, losing the wall or running out of
// time kicks the hull off the wall (a small wall jump).
void TankEntity::updateWallRide(const glm::vec3& pushOut, const glm::vec3& moveDirXZ, float moveInputLen, float dt)
{
    constexpr float kMaxRide = 1.4f;       // seconds on one wall
    constexpr float kContactGrace = 0.12f; // tolerate a tick or two without contact
    constexpr float kRideSpeed = 14.0f;    // minimum speed along the wall
    const glm::vec3 push{pushOut.x, 0.0f, pushOut.z};
    const float pushLength = glm::length(push);
    const bool touching = pushLength > 1e-4f;
    if (touching)
        wallNormal_ = push / pushLength;
    const bool steering = moveInputLen > 0.1f;

    if (!wallRiding_)
    {
        if (!(comicFlight_ && touching && steering && spec_.comicManeuvers))
            return;
        wallRiding_ = true;
        wallRideTime_ = 0.0f;
        wallContactGap_ = 0.0f;
        launchLock_ = 0.0f;
    }

    wallRideTime_ += dt;
    wallContactGap_ = touching ? 0.0f : wallContactGap_ + dt;
    if (!steering || wallContactGap_ > kContactGrace || wallRideTime_ > kMaxRide)
    {
        wallRiding_ = false;
        curr_.velocity += wallNormal_ * 7.0f + glm::vec3{0.0f, 5.5f, 0.0f};
        // Kick-off tumble away from the wall keeps the exaggerated feel.
        curr_.angularVel = glm::inverse(curr_.bodyRot)
            * glm::normalize(glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, wallNormal_)) * 2.8f;
        return;
    }

    // Run along the wall in the steered direction (the wall-facing part of the input is dropped).
    glm::vec3 along = moveDirXZ - wallNormal_ * glm::dot(moveDirXZ, wallNormal_);
    if (glm::length(along) < 1e-3f)
    {
        const glm::vec3 horizontal{curr_.velocity.x, 0.0f, curr_.velocity.z};
        along = horizontal - wallNormal_ * glm::dot(horizontal, wallNormal_);
    }
    along = glm::length(along) > 1e-3f ? glm::normalize(along) : glm::cross(wallNormal_, glm::vec3{0.0f, 1.0f, 0.0f});
    const float speed = std::max(kRideSpeed, glm::dot(curr_.velocity, along));
    // Early ride climbs a little, then the arc sags under a quarter of normal gravity.
    const float climb = wallRideTime_ < 0.35f ? 3.0f : curr_.velocity.y - spec_.gravity * 0.25f * dt;
    curr_.velocity = along * speed - wallNormal_ * 1.5f + glm::vec3{0.0f, std::max(climb, -4.0f), 0.0f};
    curr_.angularVel = glm::vec3{0.0f};

    // Tracks face the wall: hull up tilts away from it, nose points along the run.
    const glm::vec3 forward = along;
    glm::vec3 up = glm::normalize(wallNormal_ * 0.9f + glm::vec3{0.0f, 0.45f, 0.0f});
    const glm::vec3 right = glm::normalize(glm::cross(forward, up));
    up = glm::cross(right, forward);
    const glm::quat rideRot = glm::quat_cast(glm::mat3{right, up, -forward});
    curr_.bodyRot = glm::normalize(glm::slerp(curr_.bodyRot, rideRot, 1.0f - std::exp(-14.0f * dt)));
    curr_.bodyYaw = std::atan2(-forward.x, -forward.z);
}

glm::vec3 TankEntity::contactVelocity() const
{
    if (curr_.airborne)
        return curr_.velocity;
    return {curr_.velocity.x, 0.0f, curr_.velocity.z};
}

Physics::ContactMotion TankEntity::contactMotion() const
{
    return {contactVelocity(), curr_.bodyRot * curr_.angularVel, 1.0f};
}

OBB TankEntity::contactHull() const
{
    const glm::mat3 axes = glm::mat3_cast(curr_.bodyRot);
    OBB hull{curr_.bodyPos + axes * spec_.bodyLocalOffset, axes, spec_.bodyHalfExtents};
    // Extend the hover contact envelope down to the lane while keeping the shot hitbox on the model.
    const float lowerExtension = std::max(0.0f, spec_.bodyLocalOffset.y - spec_.bodyHalfExtents.y - 0.18f);
    hull.center -= hull.axes[1] * (0.5f * lowerExtension);
    hull.halfExtents.y += 0.5f * lowerExtension;
    return hull;
}

void TankEntity::separateContact(const glm::vec3& displacement, const RampSurface* ramp, const glm::vec2& arenaHalfExtents)
{
    curr_.bodyPos += displacement;
    curr_.bodyPos.x = std::clamp(curr_.bodyPos.x, -arenaHalfExtents.x, arenaHalfExtents.x);
    curr_.bodyPos.z = std::clamp(curr_.bodyPos.z, -arenaHalfExtents.y, arenaHalfExtents.y);
    const float surface = ramp ? ramp->heightAt(curr_.bodyPos.x, curr_.bodyPos.z) : 0.0f;
    const float clearance = minBodyYAboveSurface(curr_.bodyRot, spec_);
    curr_.bodyPos.y = std::max(curr_.bodyPos.y, surface + clearance - 0.035f);
}

void TankEntity::applyContactImpulse(const glm::vec3& point, const glm::vec3& impulse, bool applyTorque)
{
    const glm::vec3 before = contactVelocity();
    const glm::vec3 angularBefore = curr_.angularVel;
    curr_.velocity = before;
    const OBB hull = contactHull();
    // During a comic launch keep the single clean tumble; contacts only redirect the arc.
    const glm::vec3 torquePoint = (applyTorque && !isComicLaunched()) ? point : hull.center;
    Physics::applyImpulseAt(hull, 1.0f, torquePoint, impulse, curr_.velocity, curr_.angularVel);
    const bool startedSpin = glm::distance(curr_.angularVel, angularBefore) > 0.12f;
    if (curr_.airborne)
    {
        if (startedSpin)
            landingStartHeight_ = landingAlignment_ = 0.0f;
        return;
    }

    const glm::vec3 delta = curr_.velocity - before;
    if (delta.y > 1.5f)
    {
        beginAirborneImpact();
        return;
    }

    curr_.velocity.y = 0.0f;
    recoilSlideVelXZ_ += glm::vec3{delta.x, 0.0f, delta.z};
    if (startedSpin)
    {
        groundRollActive_ = true;
        recoilSettleActive_ = false;
        hullAlignActive_ = false;
    }
}

bool TankEntity::updateDriveTiltLock()
{
    const float upY = (curr_.bodyRot * glm::vec3{0.0f, 1.0f, 0.0f}).y;
    if (upY <= liveTuning().flip.lockUpY)
        driveTiltLocked_ = true;
    else if (upY >= liveTuning().flip.unlockUpY && !groundRollActive_ && !recoilSettleActive_ && !hullAlignActive_)
        driveTiltLocked_ = false;
    return driveTiltLocked_;
}

void TankEntity::applyDrive(
    float moveForwardInput,
    float moveRightInput,
    bool boostActive,
    float dt,
    const RampSurface* ramp,
    std::span<const OBB> solidObstacles,
    glm::vec2 arenaHalfExtents,
    const glm::vec3* playerForwardXZ)
{
    if (!alive())
        return;

    const glm::vec3 previousPos = curr_.bodyPos;
    const float previousYaw = curr_.bodyYaw;

    const float previousBottomY = previousPos.y - minBodyYAboveSurface(curr_.bodyRot, spec_);
    launchLock_ = std::max(0.0f, launchLock_ - dt);
    if (!curr_.airborne)
    {
        wallRiding_ = false;
        // Any grounding path (landing, teleport, ramp) ends the launch arc and its control lock.
        comicFlight_ = false;
        comicSpinRemaining_ = 0.0f;
        launchLock_ = 0.0f;
    }
    const bool launchLocked = curr_.airborne && launchLock_ > 0.0f;

    // Dash charge: grows while Shift is held and the hull is driven, raising the top speed each second.
    // Releasing Shift or the drive input drops it; a wall hit stops the hull for a moment (haltDash).
    dashHalt_ = std::max(0.0f, dashHalt_ - dt);
    if (dashHalt_ > 0.0f)
    {
        moveForwardInput = 0.0f;
        moveRightInput = 0.0f;
        boostActive = false;
    }
    const bool dashDriving = std::abs(moveForwardInput) + std::abs(moveRightInput) > 0.1f;
    if (boostActive && dashDriving)
    {
        if (!curr_.airborne)
            dashCharge_ = std::min(1.0f, dashCharge_ + dt / kDashChargeSeconds);
    }
    else
    {
        dashCharge_ = 0.0f;
    }

    const float boostTarget = boostActive ? 1.0f : 0.0f;
    boostBlend_ += (boostTarget - boostBlend_) * (1.0f - std::exp(-(boostActive ? liveTuning().motion.boostInRate : liveTuning().motion.boostOutRate) * dt));
    const float effectiveMoveSpeed = spec_.moveSpeed * glm::mix(1.0f, spec_.boostSpeedMultiplier, boostBlend_)
        * (1.0f + kDashChargeSpeedBonus * dashCharge_);

    // AI uses the hull home basis. Player movement follows the live mouse direction.
    const glm::vec3 basisFwd = playerForwardXZ
        ? *playerForwardXZ
        : glm::vec3{-std::sin(driveBasisYaw_), 0.0f, -std::cos(driveBasisYaw_)};
    const glm::vec3 basisRight = glm::normalize(glm::cross(basisFwd, glm::vec3{0.0f, 1.0f, 0.0f}));

    glm::vec3 moveDirXZ = basisFwd * moveForwardInput + basisRight * moveRightInput;
    float moveInputLen = glm::length(moveDirXZ);
    if (moveInputLen > 1e-4f)
    {
        moveDirXZ /= moveInputLen;
    }
    else if (boostActive)
    {
        moveDirXZ = playerForwardXZ
            ? basisFwd
            : glm::vec3{-std::sin(curr_.bodyYaw), 0.0f, -std::cos(curr_.bodyYaw)};
        moveInputLen = 1.0f;
    }
    else
    {
        moveDirXZ = glm::vec3{0.0f};
    }

    if (hullAlignActive_ && moveInputLen > 1e-4f &&
        (moveForwardInput <= 0.0f || std::abs(moveRightInput) > 1e-4f))
    {
        hullAlignActive_ = false;
    }

    const bool manualAlignment = hullAlignActive_;
    const float rotationBudget = maxHullSpin() * dt;
    if (manualAlignment)
    {
        hullAlignElapsed_ += dt;
        const float u = std::min(hullAlignElapsed_ / std::max(liveTuning().flip.alignDuration, 1e-4f), 1.0f);
        const float weight = easeOr(liveTuning().flip.alignEase, u, smoothProgress(u));
        const glm::quat end = buildBodyRotation(hullAlignTargetYaw_, 0.0f);
        const glm::quat goal = glm::normalize(glm::slerp(hullAlignStartRot_, end, weight));
        curr_.angularVel = glm::vec3{0.0f};
        curr_.bodyYaw = lerpAngle(hullAlignStartYaw_, hullAlignTargetYaw_, weight);
        curr_.bodyRot = limitedSlerp(curr_.bodyRot, goal, 1.0f, rotationBudget);
        if (u >= 1.0f && rotationGap(curr_.bodyRot, end) < 0.001f)
            hullAlignActive_ = false;
    }

    const float spin = glm::length(curr_.angularVel);
    if (spin > maxHullSpin())
        curr_.angularVel *= maxHullSpin() / spin;

    if (!curr_.airborne)
    {
        if (!manualAlignment && moveInputLen > 1e-4f)
        {
            const glm::vec3 hullForward = playerForwardXZ ? basisFwd : moveDirXZ;
            const float desiredYaw = std::atan2(-hullForward.x, -hullForward.z);
            const float yawDelta = wrapAnglePi(desiredYaw - curr_.bodyYaw);
            const float maxStep = spec_.turnSpeedRad * dt;
            curr_.bodyYaw = wrapAnglePi(curr_.bodyYaw + std::clamp(yawDelta, -maxStep, maxStep));
        }

        const glm::vec3 forwardXZ{-std::sin(curr_.bodyYaw), 0.0f, -std::cos(curr_.bodyYaw)};
        recoilSlideVelXZ_ *= std::exp(-3.8f * dt);
        glm::vec3 groundVel = moveDirXZ * effectiveMoveSpeed + recoilSlideVelXZ_;
        const float groundSpeed = glm::length(groundVel);
        if (groundSpeed > kMaxGroundSpeed)
            groundVel *= kMaxGroundSpeed / groundSpeed;
        glm::vec3 candidatePos{
            std::clamp(curr_.bodyPos.x + groundVel.x * dt, -arenaHalfExtents.x, arenaHalfExtents.x),
            curr_.bodyPos.y,
            std::clamp(curr_.bodyPos.z + groundVel.z * dt, -arenaHalfExtents.y, arenaHalfExtents.y)};

        const bool wasOnRamp = curr_.onRamp;
        const float bodyRadius = std::min(spec_.bodyHalfExtents.x, spec_.bodyHalfExtents.z);
        resolveRampSideAndBackWalls(candidatePos, groundVel, previousBottomY, wasOnRamp, bodyRadius, ramp);
        resolveSolidObstacles(candidatePos, groundVel, curr_.bodyRot, solidObstacles, spec_);
        candidatePos.x = std::clamp(candidatePos.x, -arenaHalfExtents.x, arenaHalfExtents.x);
        candidatePos.z = std::clamp(candidatePos.z, -arenaHalfExtents.y, arenaHalfExtents.y);

        const float nextX = candidatePos.x;
        const float nextZ = candidatePos.z;
        const float prevSurfaceY = ramp ? ramp->heightAt(previousPos.x, previousPos.z) : 0.0f;

        const bool nextOnRamp = ramp && ramp->containsXZ(nextX, nextZ);
        const bool crossedLaunchLip =
            ramp && wasOnRamp &&
            ((nextZ < ramp->endZ && prevSurfaceY >= ramp->topHeight * 0.72f) ||
             (!nextOnRamp && prevSurfaceY > 0.85f));

        if (crossedLaunchLip)
        {
            const glm::vec3 horizVel = (dt > 1e-6f)
                ? glm::vec3{(nextX - previousPos.x) / dt, 0.0f, (nextZ - previousPos.z) / dt}
                : moveDirXZ * effectiveMoveSpeed;
            const float horizSpeed = glm::length(horizVel);
            const float launchUp = std::clamp(horizSpeed * std::tan(ramp->slopePitchRad()) * 1.55f, 6.4f, 11.5f);

            curr_.bodyPos = glm::vec3{nextX, prevSurfaceY + 0.03f, nextZ};
            curr_.velocity = glm::vec3{horizVel.x, launchUp, horizVel.z};
            curr_.angularVel = glm::vec3{spec_.comicManeuvers ? 1.7f : 0.0f, 0.0f, 0.0f};
            curr_.airborne = true;
            curr_.onRamp = false;
            recoilHopActive_ = false;
            groundRollActive_ = false;
            recoilSettleActive_ = false;
            airRecoilCount_ = 0;
            landingStartHeight_ = landingAlignment_ = 0.0f;
            tookOffThisTick_ = true;
        }
        else
        {
            const bool finalOnRamp = ramp && ramp->containsXZ(nextX, nextZ);
            const float surfaceY = ramp ? ramp->heightAt(nextX, nextZ) : 0.0f;

            // Exaggerated body language: deep dash squat and a bank into turns (camera ignores hull rotation).
            const float dashLean = -0.16f * boostBlend_;
            const float targetPitch = finalOnRamp
                ? (ramp->slopePitchRad() * glm::dot(forwardXZ, glm::vec3{0.0f, 0.0f, -1.0f}))
                : dashLean;
            curr_.bodyPitch += (targetPitch - curr_.bodyPitch) * (1.0f - std::exp(-liveTuning().motion.pitchRate * dt));
            const float turnRate = dt > 1e-6f ? wrapAnglePi(curr_.bodyYaw - previousYaw) / dt : 0.0f;
            const float bankTarget = spec_.comicManeuvers
                ? std::clamp(turnRate * 0.055f * glm::mix(1.0f, 1.6f, boostBlend_), -0.30f, 0.30f) : 0.0f;
            bankRoll_ += (bankTarget - bankRoll_) * (1.0f - std::exp(-9.0f * dt));
            const glm::quat targetRot = buildBodyRotation(curr_.bodyYaw, curr_.bodyPitch)
                * glm::angleAxis(bankRoll_, glm::vec3{0.0f, 0.0f, 1.0f});

            if (!manualAlignment && groundRollActive_)
            {
                const float angSpeed = glm::length(curr_.angularVel);
                if (angSpeed > 0.35f)
                {
                    const glm::quat stepRot = glm::angleAxis(angSpeed * dt, curr_.angularVel / angSpeed);
                    curr_.bodyRot = glm::normalize(curr_.bodyRot * stepRot);
                    curr_.angularVel *= std::exp(-3.6f * dt);
                }
                else
                {
                    curr_.angularVel = glm::vec3{0.0f};
                    groundRollActive_ = false;
                    recoilStartRot_ = curr_.bodyRot;
                    recoilSettleElapsed_ = 0.0f;
                    recoilSettleActive_ = true;
                }
            }
            else if (!manualAlignment && recoilSettleActive_)
            {
                // Follow the landing curve within the same angular speed limit as free rotation.
                recoilSettleElapsed_ += dt;
                const float u = std::clamp(recoilSettleElapsed_ / std::max(liveTuning().flip.settleDuration, 1e-4f), 0.0f, 1.0f);
                const glm::quat goal = glm::normalize(glm::slerp(recoilStartRot_, targetRot, easeOr(liveTuning().flip.settleEase, u, smoothProgress(u))));
                curr_.bodyRot = limitedSlerp(curr_.bodyRot, goal, 1.0f, rotationBudget);
                if (u >= 1.0f && rotationGap(curr_.bodyRot, targetRot) < 0.001f)
                {
                    recoilSettleActive_ = false;
                }
            }
            else if (!manualAlignment)
            {
                curr_.angularVel = glm::vec3{0.0f};
                curr_.bodyRot = limitedSlerp(curr_.bodyRot, targetRot, 1.0f - std::exp(-liveTuning().motion.hullFollowRate * dt), rotationBudget);
            }

            const float minClearance = minBodyYAboveSurface(curr_.bodyRot, spec_);
            curr_.bodyPos = glm::vec3{nextX, surfaceY + minClearance, nextZ};
            curr_.onRamp = finalOnRamp;
            curr_.velocity = (dt > 1e-6f) ? (curr_.bodyPos - previousPos) / dt : glm::vec3{0.0f};
        }

        const float travel = glm::dot(curr_.bodyPos - previousPos, forwardXZ);
        const float turnTravel = wrapAnglePi(curr_.bodyYaw - previousYaw) * spec_.trackHalfSpacing;
        if (spec_.roadWheelRadius > 0.0f)
            curr_.wheelSpinRad -= glm::vec2{travel - turnTravel, travel + turnTravel} / spec_.roadWheelRadius;
        return;
    }

    // Airborne: altitude-enhanced gravity + brisk descent so high jumps land quickly without dragging.
    const float airAccel = spec_.airControlAccel * glm::mix(1.0f, 1.45f, boostBlend_);
    if (!launchLocked)
        curr_.velocity += moveDirXZ * (airAccel * dt);
    if (boostActive && !recoilHopActive_ && !launchLocked)
    {
        const glm::vec3 lateral = glm::inverse(curr_.bodyRot) * moveDirXZ;
        const float blend = 1.0f - std::exp(-3.4f * dt);
        curr_.velocity.x = glm::mix(curr_.velocity.x, moveDirXZ.x * effectiveMoveSpeed, blend);
        curr_.velocity.z = glm::mix(curr_.velocity.z, moveDirXZ.z * effectiveMoveSpeed, blend);
        curr_.angularVel.z = glm::mix(curr_.angularVel.z, -lateral.x * 4.0f, blend);
    }

    const float surfaceNow = ramp ? ramp->heightAt(curr_.bodyPos.x, curr_.bodyPos.z) : 0.0f;
    const float altitude = std::max(0.0f, curr_.bodyPos.y - surfaceNow);
    float effectiveGravity = spec_.gravity;
    if (altitude > 4.5f)
        effectiveGravity += (altitude - 4.5f) * 4.2f;
    if (!recoilHopActive_ && altitude > 1.0f && std::abs(curr_.velocity.y) < 2.2f)
        effectiveGravity *= 0.62f;
    if (curr_.velocity.y < 0.0f)
        effectiveGravity *= 1.35f;

    curr_.velocity.y -= effectiveGravity * dt;
    curr_.velocity.y = std::min(curr_.velocity.y, kMaxAirRiseSpeed);

    curr_.bodyPos += curr_.velocity * dt;
    const float bodyRadius = std::min(spec_.bodyHalfExtents.x, spec_.bodyHalfExtents.z);
    resolveRampSideAndBackWalls(curr_.bodyPos, curr_.velocity, previousBottomY, false, bodyRadius, ramp);
    const glm::vec3 beforeSolids = curr_.bodyPos;
    resolveSolidObstacles(curr_.bodyPos, curr_.velocity, curr_.bodyRot, solidObstacles, spec_, 0.24f);
    curr_.bodyPos.x = std::clamp(curr_.bodyPos.x, -arenaHalfExtents.x, arenaHalfExtents.x);
    curr_.bodyPos.z = std::clamp(curr_.bodyPos.z, -arenaHalfExtents.y, arenaHalfExtents.y);
    updateWallRide(curr_.bodyPos - beforeSolids, moveDirXZ, moveInputLen, dt);

    float freeRotation = 0.0f;
    const bool comicSpinning = comicSpinRemaining_ > 0.0f && !wallRiding_;
    if (comicSpinning)
    {
        // Scripted comic spin: fast whole turns, bypassing the free-rotation budget and damping.
        const float step = std::min(comicSpinRate_ * dt, comicSpinRemaining_);
        curr_.bodyRot = glm::normalize(curr_.bodyRot * glm::angleAxis(step, comicSpinAxisLocal_));
        comicSpinRemaining_ -= step;
        curr_.angularVel = glm::vec3{0.0f};
        freeRotation = rotationBudget;
    }
    else if (!manualAlignment && !wallRiding_)
    {
        const float angSpeed = glm::length(curr_.angularVel);
        if (angSpeed > 1e-4f)
        {
            freeRotation = std::min(angSpeed * dt, rotationBudget);
            const glm::quat stepRot = glm::angleAxis(freeRotation, curr_.angularVel / angSpeed);
            curr_.bodyRot = glm::normalize(curr_.bodyRot * stepRot);
            curr_.angularVel *= std::exp((recoilHopActive_ ? -2.8f : -0.85f) * dt);
        }
    }

    const float surfaceBelow = ramp ? ramp->heightAt(curr_.bodyPos.x, curr_.bodyPos.z) : 0.0f;
    const float minClearanceNow = minBodyYAboveSurface(curr_.bodyRot, spec_);
    const float heightNow = std::max(0.0f, curr_.bodyPos.y - (surfaceBelow + minClearanceNow));

    // Begin reducing free rotation at the apex. Contact height still comes from the rotating hull.
    if (!manualAlignment && !wallRiding_ && !comicSpinning && curr_.velocity.y <= 0.0f)
    {
        if (landingStartHeight_ == 0.0f)
        {
            landingStartHeight_ = std::max(heightNow, 0.25f);
            const glm::vec3 forward = curr_.bodyRot * glm::vec3{0.0f, 0.0f, -1.0f};
            if (forward.x * forward.x + forward.z * forward.z > 0.04f)
                curr_.bodyYaw = std::atan2(-forward.x, -forward.z);
        }

        const float descent = 1.0f - std::clamp(heightNow / landingStartHeight_, 0.0f, 1.0f);
        landingAlignment_ = std::max(landingAlignment_, smoothProgress(descent));
        const float blend = 1.0f - std::exp(-liveTuning().flip.descentRate * landingAlignment_ * dt);
        curr_.angularVel *= std::exp(-liveTuning().flip.descentDamping * landingAlignment_ * dt);

        const glm::vec3 yawFwd{-std::sin(curr_.bodyYaw), 0.0f, -std::cos(curr_.bodyYaw)};
        const float landingSlopePitch = ramp && ramp->containsXZ(curr_.bodyPos.x, curr_.bodyPos.z)
            ? ramp->slopePitchRad() * glm::dot(yawFwd, glm::vec3{0.0f, 0.0f, -1.0f})
            : 0.0f;
        const glm::quat uprightRot = buildBodyRotation(curr_.bodyYaw, landingSlopePitch);
        curr_.bodyRot = limitedSlerp(curr_.bodyRot, uprightRot, blend,
            std::min(liveTuning().flip.descentMaxRate * dt, rotationBudget - freeRotation));
    }

    const float landingY = surfaceBelow + minBodyYAboveSurface(curr_.bodyRot, spec_);
    if (curr_.bodyPos.y < landingY)
    {
        // Strict floor/ramp contact clamp: prevents any hull/track corner from ever dipping underground.
        curr_.bodyPos.y = landingY;
    }

    if (curr_.bodyPos.y <= landingY + 1e-4f && curr_.velocity.y <= 0.0f)
    {
        resolveRampSideAndBackWalls(curr_.bodyPos, curr_.velocity, previousBottomY, false, bodyRadius, ramp);
        resolveSolidObstacles(curr_.bodyPos, curr_.velocity, curr_.bodyRot, solidObstacles, spec_);
        curr_.bodyPos.x = std::clamp(curr_.bodyPos.x, -arenaHalfExtents.x, arenaHalfExtents.x);
        curr_.bodyPos.z = std::clamp(curr_.bodyPos.z, -arenaHalfExtents.y, arenaHalfExtents.y);

        const float resolvedSurface = ramp ? ramp->heightAt(curr_.bodyPos.x, curr_.bodyPos.z) : 0.0f;
        curr_.bodyPos.y = resolvedSurface + minBodyYAboveSurface(curr_.bodyRot, spec_);
        recoilSlideVelXZ_ = glm::vec3{curr_.velocity.x * 0.28f, 0.0f, curr_.velocity.z * 0.28f};
        curr_.velocity = glm::vec3{0.0f};
        curr_.angularVel = glm::vec3{0.0f};
        curr_.airborne = false;
        recoilHopActive_ = false;
        launchLock_ = 0.0f;
        comicFlight_ = false;
        comicSpinRemaining_ = 0.0f;
        airRecoilCount_ = 0;
        curr_.onRamp = ramp && ramp->containsXZ(curr_.bodyPos.x, curr_.bodyPos.z) && resolvedSurface > 0.01f;
        curr_.bodyPitch = 0.0f;
        landingStartHeight_ = landingAlignment_ = 0.0f;

        // Continuous, zero-snap smooth settle from landing orientation to flat neutral pose.
        recoilStartRot_ = curr_.bodyRot;
        recoilSettleElapsed_ = 0.0f;
        recoilSettleActive_ = !manualAlignment;
    }
}

void TankEntity::adjustManualAim(float turretTurnInput, float barrelPitchInput, float dt)
{
    if (!alive())
        return;

    curr_.turretYaw = wrapAnglePi(curr_.turretYaw + turretTurnInput * spec_.manualAimSpeedRad * dt);
    curr_.barrelPitch = std::clamp(
        curr_.barrelPitch + barrelPitchInput * spec_.manualAimSpeedRad * dt,
        spec_.minPitchRad,
        spec_.maxPitchRad);
}

void TankEntity::aimAt(const glm::vec3& worldTarget, bool syncPrev)
{
    if (!alive())
        return;

    const glm::mat4 bodyWorld =
        glm::translate(glm::mat4{1.0f}, curr_.bodyPos) * glm::mat4_cast(curr_.bodyRot);
    const glm::vec3 localAtMount =
        glm::vec3(glm::inverse(bodyWorld) * glm::vec4(worldTarget, 1.0f)) - spec_.turretMount;

    const float horizSq = localAtMount.x * localAtMount.x + localAtMount.z * localAtMount.z;
    if (horizSq > 1e-6f)
        curr_.turretYaw = std::atan2(-localAtMount.x, -localAtMount.z);

    const glm::mat4 turretWorld =
        bodyWorld *
        glm::translate(glm::mat4{1.0f}, spec_.turretMount) *
        glm::rotate(glm::mat4{1.0f}, curr_.turretYaw, glm::vec3{0.0f, 1.0f, 0.0f});

    const glm::vec3 localAtHinge =
        glm::vec3(glm::inverse(turretWorld) * glm::vec4(worldTarget, 1.0f)) - spec_.barrelHinge;
    const float hingeHoriz =
        std::sqrt(localAtHinge.x * localAtHinge.x + localAtHinge.z * localAtHinge.z);

    if (hingeHoriz > 1e-5f || std::abs(localAtHinge.y) > 1e-5f)
    {
        curr_.barrelPitch = std::clamp(
            std::atan2(localAtHinge.y, std::max(hingeHoriz, 1e-4f)),
            spec_.minPitchRad,
            spec_.maxPitchRad);
    }

    if (syncPrev)
    {
        prev_.turretYaw = curr_.turretYaw;
        prev_.barrelPitch = curr_.barrelPitch;
    }
}

TankPose TankEntity::evaluatePose() const
{
    return evaluateFromState(curr_);
}

TankPose TankEntity::evaluatePose(float alpha, const RampSurface* ramp) const
{
    const float t = std::clamp(alpha, 0.0f, 1.0f);
    ControlState blended{};
    blended.bodyPos = glm::mix(prev_.bodyPos, curr_.bodyPos, t);
    blended.bodyRot = glm::normalize(glm::slerp(prev_.bodyRot, curr_.bodyRot, t));
    const float supportedHeight = ramp && (prev_.onRamp || curr_.onRamp)
        ? ramp->heightAt(blended.bodyPos.x, blended.bodyPos.z)
        : 0.0f;
    blended.bodyPos.y = std::max(blended.bodyPos.y, supportedHeight + minBodyYAboveSurface(blended.bodyRot, spec_));
    blended.bodyYaw = lerpAngle(prev_.bodyYaw, curr_.bodyYaw, t);
    blended.bodyPitch = glm::mix(prev_.bodyPitch, curr_.bodyPitch, t);
    blended.turretYaw = lerpAngle(prev_.turretYaw, curr_.turretYaw, t);
    blended.barrelPitch = glm::mix(prev_.barrelPitch, curr_.barrelPitch, t);
    blended.barrelRecoil = glm::mix(prev_.barrelRecoil, curr_.barrelRecoil, t);
    blended.wheelSpinRad = glm::mix(prev_.wheelSpinRad, curr_.wheelSpinRad, t);
    blended.airborne = curr_.airborne;
    blended.onRamp = curr_.onRamp;
    return evaluateFromState(blended);
}

TankPose TankEntity::evaluateFromState(const ControlState& state) const
{
    TankPose pose{};
    pose.wheelSpinRad = state.wheelSpinRad;
    pose.bodyWorld =
        glm::translate(glm::mat4{1.0f}, state.bodyPos) * glm::mat4_cast(state.bodyRot);

    pose.turretWorld =
        pose.bodyWorld *
        glm::translate(glm::mat4{1.0f}, spec_.turretMount) *
        glm::rotate(glm::mat4{1.0f}, state.turretYaw, glm::vec3{0.0f, 1.0f, 0.0f});

    pose.barrelHingeWorld =
        glm::vec3(pose.turretWorld * glm::vec4(spec_.barrelHinge, 1.0f));

    pose.barrelWorld =
        pose.turretWorld *
        glm::translate(glm::mat4{1.0f}, spec_.barrelHinge) *
        glm::rotate(glm::mat4{1.0f}, state.barrelPitch, glm::vec3{1.0f, 0.0f, 0.0f}) *
        glm::translate(glm::mat4{1.0f}, glm::vec3{0, 0, state.barrelRecoil});

    const glm::mat4 muzzleWorld =
        pose.barrelWorld * glm::translate(glm::mat4{1.0f}, spec_.muzzleOffset);

    pose.muzzleOrigin = glm::vec3(muzzleWorld[3]);
    pose.muzzleAxes = glm::mat3(muzzleWorld);
    pose.muzzleForward = glm::normalize(-pose.muzzleAxes[2]);

    pose.bodyOBB = makePartOBB(pose.bodyWorld, spec_.bodyLocalOffset, spec_.bodyHalfExtents);
    pose.turretOBB = makePartOBB(pose.turretWorld, spec_.turretLocalOffset, spec_.turretHalfExtents);
    pose.barrelOBB = makePartOBB(pose.barrelWorld, spec_.barrelLocalOffset, spec_.barrelHalfExtents);

    pose.bodyDraw = makePartDrawMatrix(pose.bodyWorld, spec_.bodyLocalOffset, spec_.bodyHalfExtents);
    pose.turretDraw = makePartDrawMatrix(pose.turretWorld, spec_.turretLocalOffset, spec_.turretHalfExtents);
    pose.barrelDraw = makePartDrawMatrix(pose.barrelWorld, spec_.barrelLocalOffset, spec_.barrelHalfExtents);

    return pose;
}

bool TankEntity::tryFire(Projectile& outProjectile, bool ignoreCooldown)
{
    if (!alive() || (!ignoreCooldown && cooldownRemaining_ > 0.0f))
        return false;

    const TankPose pose = evaluatePose();
    outProjectile = Projectile{};
    outProjectile.ownerId = id_;
    outProjectile.prevPos = pose.muzzleOrigin;
    outProjectile.pos = pose.muzzleOrigin;
    outProjectile.velocity = glm::normalize(pose.muzzleForward) * spec_.projectileSpeed;
    outProjectile.remainingLife = spec_.projectileLifetimeSec;
    outProjectile.damage = spec_.projectileDamage;
    outProjectile.pendingRemoval = false;

    cooldownRemaining_ = spec_.fireCooldownSec;
    return true;
}

void TankEntity::applyDamage(int amount)
{
    if (amount <= 0)
        return;
    hp_ = std::max(0, hp_ - amount);
}
} // namespace game
