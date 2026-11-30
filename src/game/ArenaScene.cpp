#include "game/ArenaScene.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <print>
#include <string_view>

namespace game
{
namespace
{
constexpr float kFloorHalfWidth = 48.0f;
constexpr float kFloorHalfThickness = 0.25f;
constexpr float kDrumPrimeSeconds = 0.13f;
constexpr float kDrumBlastSeconds = 0.36f;

std::string_view partName(PartKind part)
{
    switch (part)
    {
    case PartKind::Terrain:
        return "Terrain";
    case PartKind::Prop:
        return "Prop";
    case PartKind::Body:
        return "Body";
    case PartKind::Turret:
        return "Turret";
    case PartKind::Barrel:
        return "Barrel";
    default:
        return "None";
    }
}

glm::mat4 makeOBBDrawMatrix(const OBB& obb)
{
    glm::mat4 world{1.0f};
    world[0] = glm::vec4{obb.axes[0], 0.0f};
    world[1] = glm::vec4{obb.axes[1], 0.0f};
    world[2] = glm::vec4{obb.axes[2], 0.0f};
    world[3] = glm::vec4{obb.center, 1.0f};
    return world * glm::scale(glm::mat4{1.0f}, obb.halfExtents * 2.0f);
}

void appendAxesLines(
    std::vector<PreviewLineItem>& lines,
    const glm::vec3& origin,
    const glm::mat3& axes,
    float length)
{
    lines.push_back({origin, origin + axes[0] * length, glm::vec3{1.0f, 0.25f, 0.25f}});
    lines.push_back({origin, origin + axes[1] * length, glm::vec3{0.25f, 1.0f, 0.35f}});
    lines.push_back({origin, origin - axes[2] * length, glm::vec3{0.30f, 0.65f, 1.0f}});
}

void appendGroundCircle(
    std::vector<PreviewLineItem>& lines,
    const glm::vec3& center,
    float radius,
    const glm::vec3& color,
    int segments = 36)
{
    for (int i = 0; i < segments; ++i)
    {
        const float a0 = glm::two_pi<float>() * (static_cast<float>(i) / static_cast<float>(segments));
        const float a1 = glm::two_pi<float>() * (static_cast<float>(i + 1) / static_cast<float>(segments));
        const glm::vec3 p0{center.x + std::cos(a0) * radius, 0.04f, center.z + std::sin(a0) * radius};
        const glm::vec3 p1{center.x + std::cos(a1) * radius, 0.04f, center.z + std::sin(a1) * radius};
        lines.push_back({p0, p1, color});
    }
}

void appendTankPreview(
    PreviewFrame& frame,
    const TankPose& pose,
    const glm::vec3& baseColor,
    bool drawDebug,
    bool isPlayer,
    bool isZoomTarget,
    bool selectedHighlight,
    const glm::vec3& materialTint,
    shared::TankModelKind modelKind)
{
    const float tankRadius = std::max(glm::length(pose.bodyOBB.halfExtents), glm::length(pose.turretOBB.halfExtents));
    frame.tanks.push_back({pose, materialTint, isPlayer, isZoomTarget, pose.turretOBB.center, tankRadius, modelKind});

    frame.boxes.push_back({pose.bodyDraw, baseColor, false, true, isZoomTarget, pose.bodyOBB.center, glm::length(pose.bodyOBB.halfExtents)});
    frame.boxes.push_back({pose.turretDraw, baseColor * 1.18f, false, true, isZoomTarget, pose.turretOBB.center, glm::length(pose.turretOBB.halfExtents)});
    frame.boxes.push_back({pose.barrelDraw, baseColor * 0.82f, false, true, isPlayer || isZoomTarget, pose.barrelOBB.center, glm::length(pose.barrelOBB.halfExtents)});

    if (selectedHighlight)
    {
        const glm::vec3 focusColor{0.18f, 0.95f, 1.0f};
        frame.boxes.push_back({pose.bodyDraw, focusColor, true, false, true, pose.bodyOBB.center, tankRadius});
        frame.boxes.push_back({pose.turretDraw, focusColor, true, false, true, pose.turretOBB.center, glm::length(pose.turretOBB.halfExtents)});
        const glm::vec3 top = pose.turretOBB.center + glm::vec3{0.0f, 0.55f, 0.0f};
        frame.lines.push_back({top, top + glm::vec3{0.0f, 2.2f, 0.0f}, focusColor});
        frame.lines.push_back({top + glm::vec3{-0.45f, 1.8f, 0.0f}, top + glm::vec3{0.45f, 1.8f, 0.0f}, focusColor});
        frame.lines.push_back({top + glm::vec3{0.0f, 1.8f, -0.45f}, top + glm::vec3{0.0f, 1.8f, 0.45f}, focusColor});
    }

    if (!drawDebug)
        return;

    if (!selectedHighlight)
    {
        const glm::vec3 obbWireColor{0.95f, 0.90f, 0.25f};
        frame.boxes.push_back({pose.bodyDraw, obbWireColor, true, false, isZoomTarget, pose.bodyOBB.center, tankRadius});
        frame.boxes.push_back({pose.turretDraw, obbWireColor, true, false, isZoomTarget, pose.turretOBB.center, glm::length(pose.turretOBB.halfExtents)});
        frame.boxes.push_back({pose.barrelDraw, obbWireColor, true, false, isPlayer || isZoomTarget, pose.barrelOBB.center, glm::length(pose.barrelOBB.halfExtents)});
    }

    appendAxesLines(frame.lines, pose.bodyOBB.center, pose.bodyOBB.axes, 1.8f);
    appendAxesLines(frame.lines, pose.muzzleOrigin, pose.muzzleAxes, 0.75f);

    const float h = 0.22f;
    const glm::vec3 hinge = pose.barrelHingeWorld;
    const glm::vec3 hingeColor{1.0f, 0.85f, 0.15f};
    frame.lines.push_back({hinge - glm::vec3{h, 0.0f, 0.0f}, hinge + glm::vec3{h, 0.0f, 0.0f}, hingeColor});
    frame.lines.push_back({hinge - glm::vec3{0.0f, h, 0.0f}, hinge + glm::vec3{0.0f, h, 0.0f}, hingeColor});
    frame.lines.push_back({hinge - glm::vec3{0.0f, 0.0f, h}, hinge + glm::vec3{0.0f, 0.0f, h}, hingeColor});
}
} // namespace

OBB PropBody::toOBB(float alpha) const
{
    const float t = std::clamp(alpha, 0.0f, 1.0f);
    OBB obb{};
    obb.center = glm::mix(prevPos, pos, t);
    obb.axes = glm::mat3_cast(glm::normalize(glm::slerp(prevRot, rot, t)));
    obb.halfExtents = halfExtents;
    return obb;
}

void PropBody::reset(EntityId propId, const glm::vec3& center, const glm::vec3& extents)
{
    id = propId;
    pos = center;
    prevPos = center;
    rot = glm::quat{1.0f, 0.0f, 0.0f, 0.0f};
    prevRot = rot;
    velocity = glm::vec3{0.0f};
    angularVel = glm::vec3{0.0f};
    halfExtents = extents;
}

void PropBody::applyHitImpulse(const glm::vec3& hitPoint, const glm::vec3& impulseDir)
{
    glm::vec3 dir = impulseDir;
    const float len = glm::length(dir);
    dir = (len > 1e-4f) ? (dir / len) : glm::vec3{0.0f, 0.0f, -1.0f};

    Physics::applyImpulseAt(toOBB(), 0.85f, hitPoint, dir * 21.0f, velocity, angularVel);
    velocity.y = std::min(20.0f, velocity.y + 8.5f);
}

void PropBody::step(
    float dt,
    const RampSurface* ramp,
    float arenaHalfExtent,
    std::span<const OBB> solidObstacles)
{
    prevPos = pos;
    prevRot = rot;

    const float speedSq = glm::dot(velocity, velocity);
    const float angSpeed = glm::length(angularVel);
    const float surfaceCheck = ramp ? ramp->heightAt(pos.x, pos.z) : 0.0f;
    if (speedSq < 1e-5f && angSpeed < 1e-4f && pos.y <= surfaceCheck + halfExtents.y + 0.01f)
        return;

    if (speedSq >= 1e-5f || angSpeed >= 1e-4f || pos.y > surfaceCheck + halfExtents.y + 0.01f)
    {
        velocity.y -= 16.0f * dt;
        pos += velocity * dt;
    }

    const float propRadiusXZ = std::max(halfExtents.x, halfExtents.z);
    if (ramp != nullptr)
    {
        const float minX = ramp->minX - propRadiusXZ;
        const float maxX = ramp->maxX + propRadiusXZ;
        const float minZ = ramp->endZ - propRadiusXZ;
        const float maxZ = ramp->startZ;
        if (pos.x > minX && pos.x < maxX && pos.z > minZ && pos.z < maxZ)
        {
            const float deckY = ramp->heightAt(
                std::clamp(pos.x, ramp->minX, ramp->maxX),
                std::clamp(pos.z, ramp->endZ, ramp->startZ));
            if (deckY > 0.45f && prevPos.y < deckY + halfExtents.y * 0.5f)
            {
                const float penLeft = pos.x - minX;
                const float penRight = maxX - pos.x;
                const float penBack = pos.z - minZ;
                if (penLeft <= penRight && penLeft <= penBack)
                {
                    pos.x = minX;
                    velocity.x = std::min(velocity.x, 0.0f);
                }
                else if (penRight <= penLeft && penRight <= penBack)
                {
                    pos.x = maxX;
                    velocity.x = std::max(velocity.x, 0.0f);
                }
                else
                {
                    pos.z = minZ;
                    velocity.z = std::min(velocity.z, 0.0f);
                }
            }
        }
    }

    pos.x = std::clamp(pos.x, -arenaHalfExtent, arenaHalfExtent);
    pos.z = std::clamp(pos.z, -arenaHalfExtent, arenaHalfExtent);

    if (angSpeed > 1e-4f)
    {
        const glm::quat stepRot = glm::angleAxis(angSpeed * dt, angularVel / angSpeed);
        rot = glm::normalize(rot * stepRot);
        angularVel *= std::exp(-1.4f * dt);
    }

    Physics::resolveSolidContacts(toOBB(), pos, velocity, solidObstacles, 0.42f);
    const glm::mat3 axes = glm::mat3_cast(rot);
    const float supportHeight =
        std::abs(axes[0].y) * halfExtents.x +
        std::abs(axes[1].y) * halfExtents.y +
        std::abs(axes[2].y) * halfExtents.z;
    const float groundY = (ramp ? ramp->heightAt(pos.x, pos.z) : 0.0f) + supportHeight;

    if (pos.y <= groundY)
    {
        pos.y = groundY;
        if (velocity.y < -2.2f)
        {
            velocity.y = -velocity.y * 0.48f;
            velocity.x *= 0.72f;
            velocity.z *= 0.72f;
            angularVel *= 0.75f;
        }
        else
        {
            velocity.y = 0.0f;
            velocity.x *= std::exp(-5.0f * dt);
            velocity.z *= std::exp(-5.0f * dt);
            angularVel *= std::exp(-5.5f * dt);
        }
    }
}

EnemyBrainCommand EnemyEntity::tickBrain(float dt, const EnemyBrainContext& ctx)
{
    EnemyBrainCommand out{};
    const TankPose pose = tank.evaluatePose();
    out.aimTarget = pose.muzzleOrigin + pose.muzzleForward * 12.0f;
    if (!tank.alive())
        return out;

    strafePhase += dt * 1.45f;
    if (memoryRemainingSec > 0.0f)
        memoryRemainingSec = std::max(0.0f, memoryRemainingSec - dt);

    const bool tiltedHard = pose.bodyOBB.axes[1].y < 0.88f;
    if (tank.isAirborne() || tank.isRollingFromContact() || tiltedHard)
        recoveryHoldSec = std::max(recoveryHoldSec, 0.25f);
    else if (recoveryHoldSec > 0.0f)
        recoveryHoldSec = std::max(0.0f, recoveryHoldSec - dt);

    // Priority 1: Physics / airborne hit recovery (halt driving and firing until settled).
    if (tank.isAirborne() || tank.isRollingFromContact() || tiltedHard || recoveryHoldSec > 0.0f)
    {
        out.mode = EnemyAiMode::Recovery;
        lastMode = out.mode;
        return out;
    }

    auto steerAroundObstacle = [&](const glm::vec3& desiredDirXZ) -> glm::vec3
    {
        const float len = glm::length(glm::vec2{desiredDirXZ.x, desiredDirXZ.z});
        if (len < 1e-4f)
            return glm::vec3{0.0f};
        const glm::vec3 dir{desiredDirXZ.x / len, 0.0f, desiredDirXZ.z / len};
        if (ctx.colliders.empty())
            return dir;

        const glm::vec3 probeStart = tank.position() + glm::vec3{0.0f, 0.75f, 0.0f};
        const SegmentHit ahead = Physics::traceSegment(probeStart, probeStart + dir * 3.8f, ctx.colliders, id);
        if (!ahead.hit || ahead.part == PartKind::Terrain)
            return dir;

        const glm::vec3 sideRight{-dir.z, 0.0f, dir.x};
        const float sideSign = (std::sin(strafePhase * 0.5f) >= 0.0f) ? 1.0f : -1.0f;
        return glm::normalize(dir * 0.45f + sideRight * (0.88f * sideSign));
    };

    // Priority 2: Detonate explosive drum near the player when a clean line of fire exists.
    if (ctx.playerAlive)
    {
        for (const auto& [drumId, drumBox] : ctx.activeDrums)
        {
            if (glm::distance(drumBox.center, ctx.playerPos) > 8.0f)
                continue;
            const SegmentHit sight = Physics::traceSegment(pose.muzzleOrigin, drumBox.center, ctx.colliders, id);
            if (sight.hit && sight.entityId != drumId)
                continue;

            out.mode = EnemyAiMode::HazardShot;
            out.aimTarget = drumBox.center;
            const glm::vec3 toDrum = glm::normalize(drumBox.center - pose.muzzleOrigin);
            out.fireRequested = (tank.cooldownRemaining() <= 0.0f) && (glm::dot(pose.muzzleForward, toDrum) > 0.955f);
            lastMode = out.mode;
            return out;
        }
    }

    // Priority 3: Ranged combat when player is within sight and engagement range.
    if (ctx.playerAlive)
    {
        const glm::vec3 eyePos = pose.turretOBB.center + glm::vec3{0.0f, 0.35f, 0.0f};
        const glm::vec3 playerCenter = ctx.playerPos + glm::vec3{0.0f, 0.85f, 0.0f};
        const float distToPlayer = glm::distance(tank.position(), ctx.playerPos);
        if (distToPlayer <= 58.0f)
        {
            const SegmentHit los = Physics::traceSegment(eyePos, playerCenter, ctx.colliders, id);
            const bool playerVisible = !los.hit || (ctx.playerId != kInvalidEntityId && los.entityId == ctx.playerId);
            if (playerVisible)
            {
                lastKnownPlayerPos = ctx.playerPos;
                hasLastKnownPlayerPos = true;
                memoryRemainingSec = 7.5f;

                out.mode = EnemyAiMode::RangedCombat;
                out.aimTarget = playerCenter;

                glm::vec3 toPlayerXZ{ctx.playerPos.x - tank.position().x, 0.0f, ctx.playerPos.z - tank.position().z};
                const float horizLen = glm::length(toPlayerXZ);
                toPlayerXZ = (horizLen > 1e-4f) ? (toPlayerXZ / horizLen) : glm::vec3{0.0f, 0.0f, 1.0f};
                const glm::vec3 strafeRight{-toPlayerXZ.z, 0.0f, toPlayerXZ.x};
                const float radialDrive = (distToPlayer > 26.0f) ? 0.85f : (distToPlayer < 14.0f ? -0.65f : 0.0f);
                const float strafeDrive = std::sin(strafePhase) * 0.65f;
                out.worldMoveDirXZ = steerAroundObstacle(toPlayerXZ * radialDrive + strafeRight * strafeDrive);

                const glm::vec3 muzzleToTarget = glm::normalize(playerCenter - pose.muzzleOrigin);
                out.fireRequested =
                    (tank.cooldownRemaining() <= 0.0f) && (glm::dot(pose.muzzleForward, muzzleToTarget) > 0.965f);
                lastMode = out.mode;
                return out;
            }
        }
    }

    // Priority 4a: Chase last sensed player position before falling back to waypoint patrol.
    if (ctx.playerAlive && hasLastKnownPlayerPos && memoryRemainingSec > 0.0f)
    {
        const glm::vec3 toLastXZ{
            lastKnownPlayerPos.x - tank.position().x,
            0.0f,
            lastKnownPlayerPos.z - tank.position().z};
        const float distLast = glm::length(toLastXZ);
        if (distLast > 2.4f)
        {
            out.mode = EnemyAiMode::Chase;
            out.worldMoveDirXZ = steerAroundObstacle(toLastXZ);
            out.aimTarget = lastKnownPlayerPos + glm::vec3{0.0f, 0.85f, 0.0f};
            lastMode = out.mode;
            return out;
        }
        hasLastKnownPlayerPos = false;
    }

    // Priority 4b: Waypoint patrol & forward turret scan.
    out.mode = EnemyAiMode::Patrol;
    if (!patrolWaypoints.empty())
    {
        patrolIndex %= patrolWaypoints.size();
        glm::vec3 wp = patrolWaypoints[patrolIndex];
        glm::vec3 toWpXZ{wp.x - tank.position().x, 0.0f, wp.z - tank.position().z};
        if (glm::length(toWpXZ) < 2.0f && patrolWaypoints.size() > 1)
        {
            patrolIndex = (patrolIndex + 1) % patrolWaypoints.size();
            wp = patrolWaypoints[patrolIndex];
            toWpXZ = glm::vec3{wp.x - tank.position().x, 0.0f, wp.z - tank.position().z};
        }
        out.worldMoveDirXZ = steerAroundObstacle(toWpXZ);
        const float moveLen = glm::length(out.worldMoveDirXZ);
        const glm::vec3 scanFwd = (moveLen > 1e-4f) ? (out.worldMoveDirXZ / moveLen) : tank.interpolatedForwardXZ(1.0f);
        const glm::vec3 scanRight{-scanFwd.z, 0.0f, scanFwd.x};
        out.aimTarget = tank.position() + glm::vec3{0.0f, 0.95f, 0.0f} +
                        scanFwd * 12.0f + scanRight * (std::sin(strafePhase * 0.8f) * 3.2f);
    }
    lastMode = out.mode;
    return out;
}

EntityId ArenaScene::spawnEnemy(
    const TankSpec& spec,
    const glm::vec3& groundPos,
    float bodyYawRad,
    std::vector<glm::vec3> patrolWaypoints)
{
    EnemyEntity enemy{};
    enemy.id = nextEntityId_++;
    enemy.tank.reset(enemy.id, groundPos, bodyYawRad, spec);
    enemy.patrolWaypoints = std::move(patrolWaypoints);
    enemy.strafePhase = static_cast<float>(enemies_.size()) * 1.7f;
    enemies_.push_back(std::move(enemy));
    return enemies_.back().id;
}

void ArenaScene::reset(shared::MatchOutcome initialOutcome)
{
    floorBox_ = OBB{};
    floorBox_.center = glm::vec3{0.0f, -kFloorHalfThickness, 0.0f};
    floorBox_.axes = glm::mat3{1.0f};
    floorBox_.halfExtents = glm::vec3{kFloorHalfWidth, kFloorHalfThickness, kFloorHalfWidth};

    ramp_ = RampSurface{};
    {
        const float run = ramp_.startZ - ramp_.endZ;
        const float rise = ramp_.topHeight;
        const float deckLength = std::sqrt(run * run + rise * rise);
        const float slope = ramp_.slopePitchRad();
        const glm::mat4 deckRot = glm::rotate(glm::mat4{1.0f}, slope, glm::vec3{1.0f, 0.0f, 0.0f});
        const glm::mat3 deckAxes = glm::mat3(deckRot);
        const float halfThick = 0.14f;
        const glm::vec3 topMid{
            (ramp_.minX + ramp_.maxX) * 0.5f,
            rise * 0.5f,
            (ramp_.startZ + ramp_.endZ) * 0.5f};

        rampDeckBox_.center = topMid - deckAxes[1] * halfThick;
        rampDeckBox_.axes = deckAxes;
        rampDeckBox_.halfExtents = glm::vec3{(ramp_.maxX - ramp_.minX) * 0.5f, halfThick, deckLength * 0.5f};

        rampSupportBox_.center = glm::vec3{(ramp_.minX + ramp_.maxX) * 0.5f, rise * 0.42f, ramp_.endZ + 0.85f};
        rampSupportBox_.axes = glm::mat3{1.0f};
        rampSupportBox_.halfExtents = glm::vec3{(ramp_.maxX - ramp_.minX) * 0.48f, rise * 0.42f, 0.85f};
    }

    // South staging yard -> staggered gates -> north yard. The east ramp crosses the low side gate.
    walls_ = {
        OBB{{-22.0f, 4.0f, 0.0f}, glm::mat3{1.0f}, {0.85f, 4.0f, 39.0f}},
        OBB{{ 22.0f, 4.0f, 0.0f}, glm::mat3{1.0f}, {0.85f, 4.0f, 39.0f}},
        OBB{{0.0f, 4.0f,  38.0f}, glm::mat3{1.0f}, {22.0f, 4.0f, 0.85f}},
        OBB{{0.0f, 4.0f, -38.0f}, glm::mat3{1.0f}, {22.0f, 4.0f, 0.85f}},
        OBB{{-14.0f, 2.0f, 13.0f}, glm::mat3{1.0f}, {8.0f, 2.0f, 1.10f}},
        OBB{{  6.0f, 2.0f, 13.0f}, glm::mat3{1.0f}, {2.2f, 2.0f, 1.10f}},
        OBB{{ 15.5f, 0.9f,  3.0f}, glm::mat3{1.0f}, {6.5f, 0.9f, 0.85f}},
        OBB{{-11.5f, 2.0f, -6.0f}, glm::mat3{1.0f}, {10.5f, 2.0f, 1.15f}},
        OBB{{ 16.0f, 2.0f, -6.0f}, glm::mat3{1.0f}, { 6.0f, 2.0f, 1.15f}},
        OBB{{ -2.5f, 1.6f, 24.0f}, glm::mat3{1.0f}, {2.25f, 1.6f, 0.75f}},
        OBB{{-14.5f, 1.5f,-20.0f}, glm::mat3{1.0f}, {3.5f, 1.5f, 0.80f}},
        OBB{{ 14.0f, 1.5f,-25.0f}, glm::mat3{1.0f}, {4.4f, 1.5f, 0.80f}},
        OBB{{ -5.0f, 1.6f,-29.0f}, glm::mat3{1.0f}, {0.8f, 1.6f, 4.00f}},
    };

    nextEntityId_ = 1;
    const EntityId playerId = nextEntityId_++;
    player_.reset(playerId, {-3.5f, 0.0f, 30.0f}, 0.0f, makeSandTankSpec());

    enemies_.clear();
    TankSpec enemySpec = makeHoverEnemySpec();
    enemySpec.maxHp = 75;
    enemySpec.projectileDamage = 10;
    enemySpec.fireCooldownSec = 2.4f;
    const float south = glm::pi<float>();
    spawnEnemy(enemySpec, {-9.0f, 0.0f, 5.0f}, south,
        {{-11.0f, 0.0f, 7.0f}, {-2.0f, 0.0f, 8.0f}});
    spawnEnemy(enemySpec, {6.0f, 0.0f, -0.5f}, south,
        {{5.0f, 0.0f, 1.0f}, {5.0f, 0.0f, 8.5f}});
    spawnEnemy(enemySpec, {-14.0f, 0.0f, -13.0f}, south,
        {{-13.0f, 0.0f, -14.0f}, {-1.0f, 0.0f, -12.0f}});
    spawnEnemy(enemySpec, {14.0f, 0.0f, -14.0f}, south,
        {{15.0f, 0.0f, -13.0f}, {6.0f, 0.0f, -11.0f}});
    spawnEnemy(enemySpec, {-12.0f, 0.0f, -31.0f}, south,
        {{-11.0f, 0.0f, -32.0f}, {-9.0f, 0.0f, -22.0f}});
    spawnEnemy(enemySpec, {6.5f, 0.0f, -31.0f}, south,
        {{7.5f, 0.0f, -30.5f}, {5.0f, 0.0f, -21.0f}});

    // Movable cover on the upstream side of the north gate.
    const EntityId barricadeId = nextEntityId_++;
    barricade_.reset(barricadeId, {-4.4f, 1.05f, 0.8f}, {1.50f, 1.05f, 0.40f});

    drums_.clear();
    for (const glm::vec2 position : {glm::vec2{-11.0f, 19.0f}, glm::vec2{-15.0f, 20.0f}, glm::vec2{-17.6f, 17.5f},
             glm::vec2{0.2f, 9.5f}, glm::vec2{-3.4f, 6.2f}, glm::vec2{-6.7f, 3.8f},
             glm::vec2{13.7f, -0.5f}, glm::vec2{16.7f, -1.4f},
             glm::vec2{1.4f, -10.2f}, glm::vec2{4.0f, -14.0f}, glm::vec2{8.5f, -15.0f},
             glm::vec2{-17.5f, -24.0f}, glm::vec2{-14.0f, -25.5f}, glm::vec2{17.0f, -29.0f}})
    {
        const glm::vec3 center{position.x, 0.85f, position.y};
        drums_.push_back({nextEntityId_++, {center, glm::mat3{1.0f}, {0.62f, 0.85f, 0.62f}}});
    }
    projectiles_.clear();
    effects_.clear();
    frameHits_.clear();
    explosionBursts_.clear();
    trickshot_.reset();
    hoveredEnemyId_ = enemies_.front().id;
    worldAimPoint_ = enemies_.front().tank.evaluatePose().turretOBB.center;
    player_.aimAt(worldAimPoint_, true);
    totalTargetHits_ = 0;
    matchOutcome_ = initialOutcome;
    displayedColliders_ = gatherColliders(false, 0.0f);

    std::println(
        "[CP05] Reset | Player(ID={}) HP={}/{} | Enemies={} | Focus=None | Projectiles=0",
        player_.id(),
        player_.hp(),
        player_.maxHp(),
        enemies_.size());
}

void ArenaScene::updateRealTime(
    float rawDt,
    float renderAlpha,
    const glm::vec2& rawMouseDelta,
    bool rmbHeld,
    bool lmbHeld,
    const glm::vec3& mainCamPos,
    const glm::vec3& mainCamLookAt,
    float mainCamFovDeg)
{
    const float clampedDt = std::clamp(rawDt, 0.0f, 0.1f);
    for (ExplosionBurst& burst : explosionBursts_)
        burst.elapsed += clampedDt * trickshot_.timeScale();
    std::erase_if(explosionBursts_, [](const ExplosionBurst& b) { return b.elapsed >= b.duration; });

    const bool allowCombatZoom = (matchOutcome_ == shared::MatchOutcome::Playing) && player_.alive();
    const EnemyEntity* selected = findAliveEnemy(trickshot_.selectedTargetId());
    const bool targetAlive = (selected != nullptr);
    const glm::vec3 playerRenderPos = player_.interpolatedPosition(renderAlpha);
    const glm::vec3 targetRenderPos = targetAlive ? selected->tank.evaluatePose(renderAlpha, &ramp_).turretOBB.center : glm::vec3{0.0f};
    const TankPose playerPose = player_.evaluatePose(renderAlpha, &ramp_);

    trickshot_.update(
        clampedDt,
        rawMouseDelta,
        allowCombatZoom && rmbHeld,
        allowCombatZoom && lmbHeld,
        allowCombatZoom && player_.isAirborne() && !player_.isInRecoilHop(),
        targetAlive,
        mainCamPos,
        mainCamLookAt,
        mainCamFovDeg,
        playerRenderPos,
        playerPose.muzzleForward,
        targetRenderPos - glm::vec3{0.0f, 0.9f, 0.0f});

    if (allowCombatZoom && trickshot_.isZoomActive())
    {
        const glm::vec3 aimOrigin = playerRenderPos + glm::vec3{0.0f, 1.35f, 0.0f};
        const glm::vec3 targetCenter = targetRenderPos;
        const glm::vec3 zoomedAim = trickshot_.computeAimWorldTarget(aimOrigin, targetAlive, targetCenter);
        player_.aimAt(zoomedAim, true);
        worldAimPoint_ = zoomedAim;
    }
}

glm::vec3 ArenaScene::clipCameraToWalls(const glm::vec3& anchor, const glm::vec3& desired) const
{
    const glm::vec3 travel = desired - anchor;
    const float length = glm::length(travel);
    if (length < 0.25f)
        return desired;

    float firstContact = 1.0f;
    for (const OBB& wall : walls_)
    {
        float fraction{};
        glm::vec3 normal{};
        if (Physics::intersectSegmentOBB(anchor, desired, wall, fraction, normal))
            firstContact = std::min(firstContact, fraction);
    }
    const float safeDistance = firstContact < 1.0f ? std::max(0.0f, firstContact - 0.23f / length) : 1.0f;
    return anchor + travel * safeDistance;
}

AimCameraContext ArenaScene::cameraAimContext(float alpha) const
{
    AimCameraContext ctx{};
    ctx.playerPos = player_.interpolatedPosition(alpha);
    const glm::vec3 vel = player_.velocity();
    ctx.planarSpeed = glm::length(glm::vec2{vel.x, vel.z});
    ctx.airborne = player_.isAirborne();
    const float surfaceY = ramp_.heightAt(ctx.playerPos.x, ctx.playerPos.z);
    ctx.heightAboveGround = std::max(0.0f, ctx.playerPos.y - surfaceY);

    if (const EnemyEntity* selected = findAliveEnemy(trickshot_.selectedTargetId()))
    {
        ctx.aimPoint = selected->tank.evaluatePose(alpha, &ramp_).turretOBB.center;
        ctx.hasTargetFocus = true;
        return ctx;
    }

    if (const EnemyEntity* hovered = findAliveEnemy(hoveredEnemyId_))
    {
        ctx.aimPoint = hovered->tank.evaluatePose(alpha, &ramp_).turretOBB.center;
        ctx.hasTargetFocus = true;
        return ctx;
    }

    ctx.aimPoint = worldAimPoint_;
    ctx.hasTargetFocus = false;
    return ctx;
}

void ArenaScene::queueShot(const TankEntity& tank, Projectile projectile, float effectScale)
{
    const TankPose pose = tank.evaluatePose();
    const glm::vec3 direction = glm::normalize(projectile.velocity);
    const auto colliders = gatherColliders(false, 1.0f);
    const SegmentHit blockedBarrel = Physics::traceSegment(
        pose.barrelHingeWorld, pose.muzzleOrigin, colliders, tank.id());
    effects_.push_back({shared::FXKind::Fired, projectile.pos, direction, effectScale, tank.id()});
    if (blockedBarrel.hit)
    {
        const float beforeContact = std::max(0.0f, blockedBarrel.fraction - 0.002f);
        projectile.prevPos = projectile.pos = glm::mix(pose.barrelHingeWorld, pose.muzzleOrigin, beforeContact);
    }
    projectiles_.push_back(projectile);
}

void ArenaScene::firePlayerCannon(bool ignoreCooldown)
{
    Projectile spawned{};
    if (player_.tryFire(spawned, ignoreCooldown))
    {
        queueShot(player_, spawned, 1.0f);
        player_.applyFireRecoil(spawned.velocity);
        explosionBursts_.push_back({spawned.pos, 0.0f, 0.18f});
        std::println(
            "[CP02] Fire | Owner={} Origin=({:.2f}, {:.2f}, {:.2f}) Vel=({:.2f}, {:.2f}, {:.2f})",
            spawned.ownerId,
            spawned.pos.x,
            spawned.pos.y,
            spawned.pos.z,
            spawned.velocity.x,
            spawned.velocity.y,
            spawned.velocity.z);
    }
}

bool ArenaScene::fixedUpdate(float dt, const TickCommand& cmd, const PresentedView& view)
{
    const bool canStart = cmd.startRequested && matchOutcome_ != shared::MatchOutcome::Playing;
    const bool canRestart = cmd.restartRequested && matchOutcome_ != shared::MatchOutcome::Title;
    if (canStart || canRestart)
    {
        reset();
        return true;
    }

    if (cmd.toggleDebugRequested)
        debugOverlay_ = !debugOverlay_;
    if (matchOutcome_ != shared::MatchOutcome::Playing)
        return false;

    if (cmd.despawnSelectedTargetRequested)
    {
        if (EnemyEntity* selected = findAliveEnemy(trickshot_.selectedTargetId()))
        {
            selected->tank.applyDamage(selected->tank.maxHp());
            std::println("[CP02] QA-12 test | Selected Target(ID={}) removed/destroyed", selected->id);
        }
    }

    const bool playerCanAct = (matchOutcome_ == shared::MatchOutcome::Playing) && player_.alive();
    if (cmd.hasMouseAim)
        lastCursorPos_ = cmd.cursorPos;

    // RMB press: pick target and immediately enter zoom + slow (works on both ground and airborne).
    if (playerCanAct && cmd.selectTargetRequested)
    {
        const glm::vec2 pickPosition = cmd.centralAim ? view.windowSize * 0.5f : cmd.selectCursorPos;
        trickshot_.selectTarget(pickPosition, view, displayedColliders_, player_.id());
        const TankPose p = player_.evaluatePose();
        trickshot_.beginZoom(ZoomTriggerSource::RightMouse, p.muzzleForward);
    }

    if (cmd.rmbReleased && !cmd.rmbHeld && trickshot_.isRightMouseZoom())
        trickshot_.endZoom("RMB Released", playerCanAct && player_.isAirborne());

    trickshot_.adjustZoomAim(cmd.zoomMouseDelta);

    player_.beginTick(dt);
    for (EnemyEntity& enemy : enemies_)
        enemy.tank.beginTick(dt);

    const EnemyEntity* selectedTarget = findAliveEnemy(trickshot_.selectedTargetId());
    const glm::vec3 prevPlayerPos = player_.position();

    // Resolve current world aim point & horizontal aim forward BEFORE hull alignment (r) and driving (WASD).
    const bool manualAimThisTick =
        !trickshot_.isZoomActive() && (cmd.manualTurretTurn != 0.0f || cmd.manualBarrelPitch != 0.0f);
    glm::vec3 activeAimPoint = worldAimPoint_;
    if (trickshot_.isZoomActive())
    {
        const glm::vec3 aimOrigin = player_.position() + glm::vec3{0.0f, 1.35f, 0.0f};
        const bool targetAlive = (selectedTarget != nullptr);
        const glm::vec3 targetCenter = targetAlive ? selectedTarget->tank.evaluatePose().turretOBB.center : glm::vec3{0.0f};
        activeAimPoint = trickshot_.computeAimWorldTarget(aimOrigin, targetAlive, targetCenter);
        worldAimPoint_ = activeAimPoint;
    }
    else if (manualAimThisTick)
    {
        player_.adjustManualAim(cmd.manualTurretTurn, cmd.manualBarrelPitch, dt);
        const TankPose updatedPose = player_.evaluatePose();
        activeAimPoint = updatedPose.muzzleOrigin + updatedPose.muzzleForward * 18.0f;
        worldAimPoint_ = activeAimPoint;
        hoveredEnemyId_ = kInvalidEntityId;
    }
    else if (cmd.centralAim)
    {
        activeAimPoint = traceAimRay(cmd.aimRayOrigin, cmd.aimDirection, &hoveredEnemyId_);
        worldAimPoint_ = activeAimPoint;
    }
    else if (cmd.hasMouseAim && view.valid)
    {
        EntityId rayHoveredEnemy = kInvalidEntityId;
        activeAimPoint = computeMouseAimPoint(cmd.cursorPos, view, &rayHoveredEnemy);
        if (rayHoveredEnemy != kInvalidEntityId)
        {
            hoveredEnemyId_ = rayHoveredEnemy;
            if (const EnemyEntity* hov = findAliveEnemy(hoveredEnemyId_))
                worldAimPoint_ = hov->tank.evaluatePose().turretOBB.center;
        }
        else if (cmd.cursorMoved)
        {
            hoveredEnemyId_ = kInvalidEntityId;
            worldAimPoint_ = activeAimPoint;
        }
        else if (const EnemyEntity* hov = findAliveEnemy(hoveredEnemyId_))
        {
            worldAimPoint_ = hov->tank.evaluatePose().turretOBB.center;
        }
    }
    else if (const EnemyEntity* hov = findAliveEnemy(hoveredEnemyId_))
    {
        worldAimPoint_ = hov->tank.evaluatePose().turretOBB.center;
        activeAimPoint = worldAimPoint_;
    }

    glm::vec3 aimForwardXZ{
        activeAimPoint.x - player_.position().x,
        0.0f,
        activeAimPoint.z - player_.position().z};
    if (glm::dot(aimForwardXZ, aimForwardXZ) < 0.16f)
    {
        aimForwardXZ = glm::vec3{
            worldAimPoint_.x - player_.position().x,
            0.0f,
            worldAimPoint_.z - player_.position().z};
    }
    if (glm::dot(aimForwardXZ, aimForwardXZ) < 1e-4f)
        aimForwardXZ = player_.interpolatedForwardXZ(1.0f);
    else
        aimForwardXZ = glm::normalize(aimForwardXZ);

    if (cmd.centralAim && !trickshot_.isZoomActive())
        aimForwardXZ = glm::normalize(glm::vec3{cmd.aimDirection.x, 0.0f, cmd.aimDirection.z});

    if (playerCanAct && cmd.alignHullRequested)
    {
        player_.resetHullToAim(aimForwardXZ);
        std::println(
            "[CP02] Hull Pose Reset (r) | AimPoint=({:.2f}, {:.2f}, {:.2f})",
            activeAimPoint.x,
            activeAimPoint.y,
            activeAimPoint.z);
    }

    if (playerCanAct && cmd.explosionToggleRequested)
    {
        if (player_.isAirborne())
        {
            if (!player_.isInRecoilHop())
            {
                trickshot_.toggleMildAirborneSlow();
                std::println("[CP02] Airborne Mild Slow Toggle (Space) | TimeScale={:.2f}x", trickshot_.timeScale());
            }
        }
        else
        {
            const glm::vec3 aimRightXZ = glm::normalize(glm::cross(aimForwardXZ, glm::vec3{0.0f, 1.0f, 0.0f}));
            glm::vec3 jumpDir = aimForwardXZ * cmd.moveForward + aimRightXZ * cmd.moveRight;
            if (glm::dot(jumpDir, jumpDir) < 1e-4f)
                jumpDir = aimForwardXZ;
            const glm::vec3 launchOrigin = player_.position();
            player_.triggerExplosionJump(
                cmd.enhancedJumpRequested ? aimForwardXZ : jumpDir, cmd.enhancedJumpRequested);
            explosionBursts_.push_back({launchOrigin, 0.0f, 0.45f});
            const float intensity = cmd.enhancedJumpRequested ? 1.55f : 1.15f;
            effects_.push_back({shared::FXKind::Takeoff, launchOrigin, glm::normalize(player_.velocity()),
                intensity, player_.id()});
            trickshot_.onTakeoff(true);
            std::println("[CP02] Explosion Jump (Space) | Airborne Mild Slow={:.2f}x", trickshot_.timeScale());
        }
    }

    barricade_.step(dt, &ramp_, kFloorHalfWidth - 2.0f);

    const float descentSpeed = -player_.velocity().y;
    const bool wasAirborne = player_.isAirborne() && !player_.isInRecoilHop();
    player_.applyDrive(
        playerCanAct ? cmd.moveForward : 0.0f,
        playerCanAct ? cmd.moveRight : 0.0f,
        playerCanAct && cmd.boostActive,
        dt,
        &ramp_,
        {},
        kFloorHalfWidth - 2.0f,
        cmd.centralAim ? &aimForwardXZ : nullptr);

    if (wasAirborne && !player_.isAirborne() && descentSpeed > 7.5f)
    {
        const glm::vec3 slamOrigin = player_.position();
        effects_.push_back({shared::FXKind::Landing, slamOrigin, {0, 1, 0}, 1.4f, player_.id()});
        explosionBursts_.push_back({slamOrigin, 0.0f, 0.28f});

        const float slamScale = std::clamp((descentSpeed - 7.5f) / 8.0f, 0.35f, 1.0f);
        if (const float propDist = glm::distance(barricade_.pos, slamOrigin); propDist < 7.5f)
            barricade_.applyHitImpulse(slamOrigin, (barricade_.pos - slamOrigin) + glm::vec3{0.0f, 0.8f * slamScale, 0.0f});
        for (EnemyEntity& enemy : enemies_)
        {
            const float dist = glm::distance(enemy.tank.position(), slamOrigin);
            if (enemy.tank.alive() && dist < 7.0f)
            {
                glm::vec3 away = enemy.tank.position() - slamOrigin;
                away.y = 2.5f;
                enemy.tank.applyBlastVelocity(glm::normalize(away) * (12.0f * slamScale));
            }
        }
    }

    // Prevent driving straight over an un-locked ground aim point from flipping the sightline 180 degrees.
    if (!cmd.centralAim && selectedTarget == nullptr && hoveredEnemyId_ == kInvalidEntityId)
    {
        const glm::vec2 toAimAfter{
            worldAimPoint_.x - player_.position().x,
            worldAimPoint_.z - player_.position().z};
        const float distAfter = glm::length(toAimAfter);
        if (distAfter < 5.5f)
        {
            glm::vec2 prevSight{
                worldAimPoint_.x - prevPlayerPos.x,
                worldAimPoint_.z - prevPlayerPos.z};
            const float prevLen = glm::length(prevSight);
            prevSight = (prevLen > 1e-4f) ? (prevSight / prevLen) : glm::vec2{0.0f, -1.0f};
            worldAimPoint_.x = player_.position().x + prevSight.x * 5.5f;
            worldAimPoint_.z = player_.position().z + prevSight.y * 5.5f;
        }
    }

    // Step enemy 4-priority BT & comic hit physics with full obstacle & player collision.
    const std::vector<TraceCollider> aiColliders = gatherColliders(false, 1.0f);
    std::vector<std::pair<EntityId, OBB>> activeDrums{};
    activeDrums.reserve(drums_.size());
    for (const Drum& drum : drums_)
    {
        if (drum.phase == DrumPhase::Intact)
            activeDrums.emplace_back(drum.id, drum.box);
    }

    for (EnemyEntity& enemy : enemies_)
    {
        if (!enemy.tank.alive())
            continue;

        float enemyMoveFwd = 0.0f;
        float enemyMoveRight = 0.0f;
        EnemyBrainCommand brainCmd{};
        if (matchOutcome_ == shared::MatchOutcome::Playing)
        {
            const EnemyBrainContext brainCtx{player_.alive(), player_.position(), aiColliders, activeDrums, player_.id()};
            brainCmd = enemy.tickBrain(dt, brainCtx);
            const float basisYaw = enemy.tank.driveBasisYaw();
            const glm::vec3 basisFwd{-std::sin(basisYaw), 0.0f, -std::cos(basisYaw)};
            const glm::vec3 basisRight = glm::normalize(glm::cross(basisFwd, glm::vec3{0.0f, 1.0f, 0.0f}));
            enemyMoveFwd = glm::dot(brainCmd.worldMoveDirXZ, basisFwd);
            enemyMoveRight = glm::dot(brainCmd.worldMoveDirXZ, basisRight);
        }

        enemy.tank.applyDrive(
            enemyMoveFwd,
            enemyMoveRight,
            false,
            dt,
            &ramp_,
            {},
            kFloorHalfWidth - 2.0f);

        if (matchOutcome_ == shared::MatchOutcome::Playing && brainCmd.mode != EnemyAiMode::Recovery)
        {
            enemy.tank.aimAt(brainCmd.aimTarget);
            if (brainCmd.fireRequested)
            {
                Projectile spawned{};
                if (enemy.tank.tryFire(spawned, false))
                {
                    queueShot(enemy.tank, spawned, 0.85f);
                    enemy.tank.applyFireRecoil(spawned.velocity);
                    explosionBursts_.push_back({spawned.pos, 0.0f, 0.16f});
                }
            }
        }
    }

    resolveArenaContacts();

    if (playerCanAct && player_.tookOffThisTick() && !cmd.explosionToggleRequested)
        trickshot_.onTakeoff(true);

    if (playerCanAct && trickshot_.isZoomActive())
    {
        const glm::vec3 aimOrigin = player_.position() + glm::vec3{0.0f, 1.35f, 0.0f};
        const bool targetAlive = (selectedTarget != nullptr);
        const glm::vec3 targetCenter = targetAlive ? selectedTarget->tank.evaluatePose().turretOBB.center : glm::vec3{0.0f};
        const glm::vec3 zoomedAim = trickshot_.computeAimWorldTarget(aimOrigin, targetAlive, targetCenter);
        player_.aimAt(zoomedAim, true);
        worldAimPoint_ = zoomedAim;
    }
    else if (playerCanAct && !manualAimThisTick)
    {
        if (!cmd.centralAim && cmd.hasMouseAim && view.valid)
            activeAimPoint = computeMouseAimPoint(cmd.cursorPos, view);
        player_.aimAt(activeAimPoint);
    }

    // LMB press while RMB-zoomed -> release zoom+slow and fire immediately!
    // Normal LMB press -> fire immediately!
    if (playerCanAct && cmd.fireRequested)
    {
        const bool wasRmbZoom = trickshot_.isRightMouseZoom();
        if (wasRmbZoom)
            trickshot_.endZoom("LMB Fired", player_.isAirborne());
        firePlayerCannon(wasRmbZoom);
    }

    // LMB release after >=1.2s LMB hold-zoom -> release zoom+slow and fire!
    if (playerCanAct && cmd.lmbReleased && trickshot_.isLeftHoldZoom())
    {
        trickshot_.endZoom("LMB Hold Released & Fired", player_.isAirborne());
        firePlayerCannon(true);
    }

    updateDrums(dt);
    stepProjectiles(dt);

    if (hoveredEnemyId_ != kInvalidEntityId && findAliveEnemy(hoveredEnemyId_) == nullptr)
        hoveredEnemyId_ = kInvalidEntityId;
    if (trickshot_.selectedTargetId() != kInvalidEntityId && findAliveEnemy(trickshot_.selectedTargetId()) == nullptr)
    {
        trickshot_.setSelectedTargetForTest(kInvalidEntityId);
        if (trickshot_.isZoomActive())
            trickshot_.endZoom("Target Defeated", player_.alive() && player_.isAirborne());
    }

    if (matchOutcome_ == shared::MatchOutcome::Playing)
    {
        std::uint32_t aliveCount = 0;
        for (const EnemyEntity& enemy : enemies_)
        {
            if (enemy.tank.alive())
                ++aliveCount;
        }
        if (!player_.alive())
        {
            matchOutcome_ = shared::MatchOutcome::Defeat;
            trickshot_.endZoom("Player Defeated", false);
            std::println("[CP05] Match Result: DEFEAT | Press Enter, Shift+R or F5 to restart");
        }
        else if (!enemies_.empty() && aliveCount == 0)
        {
            matchOutcome_ = shared::MatchOutcome::Victory;
            trickshot_.endZoom("All Enemies Defeated", player_.isAirborne());
            std::println("[CP05] Match Result: VICTORY | Press Enter, Shift+R or F5 to restart");
        }
    }
    return false;
}

EnemyEntity* ArenaScene::findAliveEnemy(EntityId id)
{
    if (id == kInvalidEntityId)
        return nullptr;
    for (EnemyEntity& enemy : enemies_)
    {
        if (enemy.id == id && enemy.tank.alive())
            return &enemy;
    }
    return nullptr;
}

const EnemyEntity* ArenaScene::findAliveEnemy(EntityId id) const
{
    if (id == kInvalidEntityId)
        return nullptr;
    for (const EnemyEntity& enemy : enemies_)
    {
        if (enemy.id == id && enemy.tank.alive())
            return &enemy;
    }
    return nullptr;
}

std::vector<TraceCollider> ArenaScene::gatherColliders(bool interpolated, float alpha) const
{
    std::vector<TraceCollider> colliders{};
    colliders.reserve(4 + walls_.size() + drums_.size() + (1 + enemies_.size()) * 3);

    colliders.push_back({kInvalidEntityId, PartKind::Terrain, floorBox_});
    colliders.push_back({kInvalidEntityId, PartKind::Terrain, rampDeckBox_});
    colliders.push_back({kInvalidEntityId, PartKind::Terrain, rampSupportBox_});
    colliders.push_back({barricade_.id, PartKind::Prop, barricade_.toOBB(interpolated ? alpha : 1.0f)});

    for (const OBB& wall : walls_)
        colliders.push_back({kInvalidEntityId, PartKind::Prop, wall});
    for (const Drum& drum : drums_)
        if (drum.solid()) colliders.push_back({drum.id, PartKind::Prop, drum.box});

    if (player_.alive())
    {
        const TankPose p = interpolated ? player_.evaluatePose(alpha, &ramp_) : player_.evaluatePose();
        colliders.push_back({player_.id(), PartKind::Body, p.bodyOBB});
        colliders.push_back({player_.id(), PartKind::Turret, p.turretOBB});
        colliders.push_back({player_.id(), PartKind::Barrel, p.barrelOBB});
    }

    for (const EnemyEntity& enemy : enemies_)
    {
        if (!enemy.tank.alive())
            continue;

        const TankPose e = interpolated ? enemy.tank.evaluatePose(alpha, &ramp_) : enemy.tank.evaluatePose();
        colliders.push_back({enemy.id, PartKind::Body, e.bodyOBB});
        colliders.push_back({enemy.id, PartKind::Turret, e.turretOBB});
        colliders.push_back({enemy.id, PartKind::Barrel, e.barrelOBB});
    }

    return colliders;
}

glm::vec3 ArenaScene::computeMouseAimPoint(
    const glm::vec2& cursorPos,
    const PresentedView& view,
    EntityId* outHoveredEnemyId) const
{
    if (outHoveredEnemyId != nullptr)
        *outHoveredEnemyId = kInvalidEntityId;

    const float scaleX = (view.windowSize.x > 1.0f) ? (static_cast<float>(view.viewport.z) / view.windowSize.x) : 1.0f;
    const float scaleY = (view.windowSize.y > 1.0f) ? (static_cast<float>(view.viewport.w) / view.windowSize.y) : 1.0f;
    const float fbX = static_cast<float>(view.viewport.x) + cursorPos.x * scaleX;
    const float fbY = static_cast<float>(view.viewport.y) + (view.windowSize.y - cursorPos.y) * scaleY;
    const glm::vec4 vp{
        static_cast<float>(view.viewport.x),
        static_cast<float>(view.viewport.y),
        static_cast<float>(view.viewport.z),
        static_cast<float>(view.viewport.w)};

    const glm::vec3 nearPt = glm::unProject(glm::vec3{fbX, fbY, 0.0f}, view.view, view.projection, vp);
    const glm::vec3 farPt = glm::unProject(glm::vec3{fbX, fbY, 1.0f}, view.view, view.projection, vp);
    const glm::vec3 diff = farPt - nearPt;
    const float lenSq = glm::dot(diff, diff);
    if (lenSq < 1e-8f)
        return player_.position() + glm::vec3{0.0f, 1.0f, -10.0f};

    const glm::vec3 rayDir = diff / std::sqrt(lenSq);
    return traceAimRay(nearPt, rayDir, outHoveredEnemyId);
}

glm::vec3 ArenaScene::traceAimRay(
    const glm::vec3& nearPt, const glm::vec3& rayDir, EntityId* outHoveredEnemyId) const
{
    if (outHoveredEnemyId)
        *outHoveredEnemyId = kInvalidEntityId;
    const glm::vec3 rayEnd = nearPt + rayDir * 200.0f;

    const std::vector<TraceCollider> colliders = gatherColliders(false, 0.0f);
    const SegmentHit hit = Physics::traceSegment(nearPt, rayEnd, colliders, player_.id());

    glm::vec3 target = hit.hit ? hit.point : (nearPt + rayDir * 45.0f);
    if (findAliveEnemy(hit.entityId))
    {
        if (outHoveredEnemyId) *outHoveredEnemyId = hit.entityId;
    }
    else if (!hit.hit || hit.part == PartKind::Terrain)
    {
        float nearest = 2.2f;
        for (const auto& enemy : enemies_)
        {
            if (!enemy.tank.alive()) continue;
            const auto center = enemy.tank.evaluatePose().turretOBB.center;
            const float along = glm::dot(center - nearPt, rayDir);
            if (along < 0.0f) continue;
            const float gap = glm::length(center - (nearPt + along * rayDir));
            if (gap >= nearest) continue;
            const auto visible = Physics::traceSegment(nearPt, center, colliders, player_.id());
            if (visible.entityId != enemy.id) continue;
            nearest = gap;
            target = glm::mix(nearPt + along * rayDir, center, 1.0f - gap / 2.2f);
            if (outHoveredEnemyId) *outHoveredEnemyId = enemy.id;
        }
    }

    const glm::vec3 fromTank = target - player_.position();
    const float horizDistSq = fromTank.x * fromTank.x + fromTank.z * fromTank.z;
    if (horizDistSq < 2.25f)
    {
        glm::vec2 xz{rayDir.x, rayDir.z};
        const float xzLen = glm::length(xz);
        xz = (xzLen > 1e-4f) ? (xz / xzLen) : glm::vec2{0.0f, -1.0f};
        target.x = player_.position().x + xz.x * 1.5f;
        target.z = player_.position().z + xz.y * 1.5f;
    }
    return target;
}

void ArenaScene::primeDrum(Drum& drum)
{
    if (drum.phase == DrumPhase::Intact)
    {
        drum.phase = DrumPhase::Primed;
        drum.phaseElapsed = 0.0f;
    }
}

void ArenaScene::updateDrums(float dt)
{
    // Advance all timers before chain reactions can prime another drum.
    for (Drum& drum : drums_)
        if (drum.phase == DrumPhase::Primed || drum.phase == DrumPhase::Blast)
            drum.phaseElapsed += dt;

    for (Drum& drum : drums_)
    {
        if (drum.phase == DrumPhase::Primed && drum.phaseElapsed >= kDrumPrimeSeconds)
            explodeDrum(drum);
        else if (drum.phase == DrumPhase::Blast && drum.phaseElapsed >= kDrumBlastSeconds)
            drum.phase = DrumPhase::Debris;
    }
}

void ArenaScene::explodeDrum(Drum& drum)
{
    if (drum.phase != DrumPhase::Primed)
        return;
    drum.phase = DrumPhase::Blast;
    drum.phaseElapsed = 0.0f;
    const auto center = drum.box.center;
    effects_.push_back({shared::FXKind::Explosion, center, {0, 1, 0}, 1.8f, drum.id});
    explosionBursts_.push_back({center, 0.0f, kDrumBlastSeconds});
    auto blast = [&](TankEntity& tank) {
        constexpr float radius = 8.5f;
        constexpr float rebound = 0.85f;
        const glm::vec3 offset = tank.contactHull().center - center;
        const float distance = glm::length(offset);
        if (!tank.alive() || distance >= radius)
            return;

        const float strength = 1.0f - distance / radius;
        const glm::vec2 flat{offset.x, offset.z};
        const float flatDistance = glm::length(flat);
        const glm::vec2 away = flatDistance > 0.001f ? flat / flatDistance : glm::vec2{0.0f};
        tank.applyBlastVelocity(glm::vec3{away.x * 27.0f, 14.0f, away.y * 27.0f} * (rebound * strength));
        tank.applyDamage(static_cast<int>(45.0f * strength));
    };
    blast(player_);
    for (auto& enemy : enemies_) blast(enemy.tank);
    if (glm::distance(barricade_.pos, center) < 8.5f)
        barricade_.applyHitImpulse(center, (barricade_.pos - center) + glm::vec3{0.0f, 1.4f, 0.0f});
    for (auto& nearby : drums_)
        if (glm::distance(center, nearby.box.center) < 5.0f)
            primeDrum(nearby);
}

void ArenaScene::resolveArenaContacts()
{
    constexpr float arenaLimit = kFloorHalfWidth - 2.0f;
    constexpr float propMass = 0.85f;
    constexpr float propInverseMass = 1.0f / propMass;
    constexpr float contactSlop = 0.035f;
    constexpr float drumImpactSpeed = 9.0f;

    std::vector<TankEntity*> tanks;
    tanks.reserve(1 + enemies_.size());
    if (player_.alive())
        tanks.push_back(&player_);
    for (EnemyEntity& enemy : enemies_)
        if (enemy.tank.alive()) tanks.push_back(&enemy.tank);

    const auto correction = [](const Physics::ContactResponse& response) {
        return response.normal * std::max(0.0f, response.depth - contactSlop);
    };
    const auto bounceTank = [](TankEntity& tank, const Physics::ContactResponse& response, float sign) {
        if (response.closingSpeed > 0.0f)
            tank.applyContactImpulse(response.point, response.impulse * sign, response.applyTorque);
    };
    const auto bounceProp = [&](const Physics::ContactResponse& response, float sign) {
        if (response.closingSpeed <= 0.0f)
            return;
        const OBB box = barricade_.toOBB();
        const glm::vec3 point = response.applyTorque ? response.point : box.center;
        Physics::applyImpulseAt(box, propMass, point, response.impulse * sign, barricade_.velocity, barricade_.angularVel);
    };
    const auto propMotion = [&]() -> Physics::ContactMotion {
        return {barricade_.velocity, barricade_.rot * barricade_.angularVel, propInverseMass};
    };
    const auto separateProp = [&](const glm::vec3& displacement) {
        barricade_.pos += displacement;
        barricade_.pos.x = std::clamp(barricade_.pos.x, -arenaLimit, arenaLimit);
        barricade_.pos.z = std::clamp(barricade_.pos.z, -arenaLimit, arenaLimit);
        const OBB box = barricade_.toOBB();
        const float extentY = std::abs(box.axes[0].y) * box.halfExtents.x
            + std::abs(box.axes[1].y) * box.halfExtents.y
            + std::abs(box.axes[2].y) * box.halfExtents.z;
        const float floorY = ramp_.heightAt(box.center.x, box.center.z);
        barricade_.pos.y = std::max(barricade_.pos.y, floorY + extentY - contactSlop);
    };

    // Resolve moving pairs once per pass, then keep the separated bodies out of fixed geometry.
    for (int pass = 0; pass < 3; ++pass)
    {
        for (std::size_t i = 0; i < tanks.size(); ++i)
        {
            TankEntity& first = *tanks[i];
            for (std::size_t j = i + 1; j < tanks.size(); ++j)
            {
                TankEntity& second = *tanks[j];
                Physics::ContactResponse contact;
                if (!Physics::computeContactResponse(first.contactHull(), first.contactMotion(),
                    second.contactHull(), second.contactMotion(), 0.65f, contact))
                    continue;

                bounceTank(first, contact, 1.0f);
                bounceTank(second, contact, -1.0f);
                const glm::vec3 halfCorrection = correction(contact) * 0.5f;
                const glm::vec3 firstBefore = first.position();
                const glm::vec3 secondBefore = second.position();
                first.separateContact(halfCorrection, &ramp_, arenaLimit);
                second.separateContact(-halfCorrection, &ramp_, arenaLimit);

                // Transfer a blocked share to the other hull, for example after landing on a tank.
                const float required = glm::dot(halfCorrection, contact.normal);
                const float firstMoved = glm::dot(first.position() - firstBefore, contact.normal);
                const float secondMoved = glm::dot(secondBefore - second.position(), contact.normal);
                const float remaining = 2.0f * required - firstMoved - secondMoved;
                if (required > 0.0f && remaining > 0.001f)
                {
                    if (firstMoved < secondMoved)
                        second.separateContact(-contact.normal * remaining, &ramp_, arenaLimit);
                    else
                        first.separateContact(contact.normal * remaining, &ramp_, arenaLimit);
                }
            }

            Physics::ContactResponse contact;
            const float inverseMassSum = 1.0f + propInverseMass;
            if (Physics::computeContactResponse(first.contactHull(), first.contactMotion(),
                barricade_.toOBB(), propMotion(), 0.65f, contact))
            {
                bounceTank(first, contact, 1.0f);
                bounceProp(contact, -1.0f);
                const glm::vec3 displacement = correction(contact) / inverseMassSum;
                first.separateContact(displacement, &ramp_, arenaLimit);
                separateProp(-displacement * propInverseMass);
            }
        }

        const auto againstFixed = [&](const OBB& obstacle, Drum* drum) {
            for (TankEntity* tank : tanks)
            {
                Physics::ContactResponse contact;
                if (!Physics::computeContactResponse(tank->contactHull(), tank->contactMotion(),
                    obstacle, {}, 0.42f, contact))
                    continue;

                if (drum && contact.closingSpeed >= drumImpactSpeed)
                    primeDrum(*drum);
                bounceTank(*tank, contact, 1.0f);
                tank->separateContact(correction(contact), &ramp_, arenaLimit);
            }

            Physics::ContactResponse contact;
            if (Physics::computeContactResponse(barricade_.toOBB(), propMotion(),
                obstacle, {}, 0.42f, contact))
            {
                if (drum && contact.closingSpeed >= drumImpactSpeed)
                    primeDrum(*drum);
                bounceProp(contact, 1.0f);
                separateProp(correction(contact));
            }
        };

        for (const OBB& wall : walls_)
            againstFixed(wall, nullptr);
        for (Drum& drum : drums_)
            if (drum.solid()) againstFixed(drum.box, &drum);
    }
}

void ArenaScene::stepProjectiles(float dt)
{
    if (projectiles_.empty())
        return;

    for (Projectile& proj : projectiles_)
    {
        if (proj.pendingRemoval)
            continue;

        proj.prevPos = proj.pos;
        const float stepDt = std::min(dt, proj.remainingLife);
        const glm::vec3 nextPos = proj.pos + proj.velocity * stepDt;

        const auto colliders = gatherColliders(false, 1.0f);
        const SegmentHit contact = Physics::traceSegment(proj.pos, nextPos, colliders, proj.ownerId);
        if (contact.hit && contact.part == PartKind::Prop &&
            contact.entityId != kInvalidEntityId && contact.entityId != barricade_.id)
        {
            for (auto& drum : drums_)
                if (drum.id == contact.entityId) primeDrum(drum);
            proj.pendingRemoval = true;
            continue;
        }
        if (contact.hit)
        {
            const bool tankHit = contact.part == PartKind::Body || contact.part == PartKind::Turret || contact.part == PartKind::Barrel;
            effects_.push_back({tankHit ? shared::FXKind::HitTank : shared::FXKind::Impact,
                contact.point, contact.normal, 1.0f, proj.ownerId, contact.entityId});
        }
        if (contact.hit && contact.part == PartKind::Prop && contact.entityId == barricade_.id)
        {
            proj.pos = contact.point;
            proj.pendingRemoval = true;
            barricade_.applyHitImpulse(contact.point, proj.velocity);
            explosionBursts_.push_back({contact.point, 0.0f, 0.30f});
            std::println(
                "[CP02] Prop Hit! Barricade(ID={}) Contact=({:.2f}, {:.2f}, {:.2f})",
                barricade_.id,
                contact.point.x,
                contact.point.y,
                contact.point.z);
        }
        else if (contact.hit && contact.entityId != kInvalidEntityId && contact.part != PartKind::Terrain)
        {
            proj.pos = contact.point;
            proj.pendingRemoval = true;

            if (EnemyEntity* hitEnemy = findAliveEnemy(contact.entityId))
            {
                hitEnemy->tank.applyDamage(proj.damage);
                hitEnemy->tank.applyHitImpulse(contact.point, proj.velocity);
                explosionBursts_.push_back({contact.point, 0.0f, 0.32f});
                ++totalTargetHits_;
                frameHits_.push_back({
                    hitEnemy->id,
                    contact.part,
                    contact.point,
                    contact.normal,
                    proj.damage});

                std::println(
                    "[CP05] Hit! Enemy(ID={}) Part={} HP={}/{} Contact=({:.2f}, {:.2f}, {:.2f}) TotalHits={}",
                    hitEnemy->id,
                    partName(contact.part),
                    hitEnemy->tank.hp(),
                    hitEnemy->tank.maxHp(),
                    contact.point.x,
                    contact.point.y,
                    contact.point.z,
                    totalTargetHits_);
            }
            else if (contact.entityId == player_.id() && player_.alive())
            {
                player_.applyDamage(proj.damage);
                player_.applyHitImpulse(contact.point, proj.velocity);
                explosionBursts_.push_back({contact.point, 0.0f, 0.32f});
                frameHits_.push_back({
                    player_.id(),
                    contact.part,
                    contact.point,
                    contact.normal,
                    proj.damage});

                std::println(
                    "[CP05] Player Hit! Part={} HP={}/{} Contact=({:.2f}, {:.2f}, {:.2f})",
                    partName(contact.part),
                    player_.hp(),
                    player_.maxHp(),
                    contact.point.x,
                    contact.point.y,
                    contact.point.z);
            }
        }
        else if (contact.hit || proj.remainingLife <= dt + 1e-6f)
        {
            proj.pos = contact.hit ? contact.point : nextPos;
            proj.pendingRemoval = true;
            std::println(
                "[CP01] Miss/Expire ({}) | EndPos=({:.2f}, {:.2f}, {:.2f}) | TotalHits={}",
                contact.hit ? "Terrain" : "Lifetime",
                proj.pos.x,
                proj.pos.y,
                proj.pos.z,
                totalTargetHits_);
        }
        else
        {
            proj.pos = nextPos;
            proj.remainingLife -= stepDt;
        }
    }

    std::erase_if(projectiles_, [](const Projectile& p) { return p.pendingRemoval; });
}

std::vector<shared::FXEvent> ArenaScene::consumeEffects()
{
    std::vector<shared::FXEvent> events;
    events.swap(effects_);
    return events;
}

PreviewFrame ArenaScene::buildFrame(float alpha)
{
    displayedColliders_ = gatherColliders(true, alpha);

    PreviewFrame frame{};
    const auto muzzle = player_.evaluatePose(alpha, &ramp_);
    const auto end = muzzle.muzzleOrigin + muzzle.muzzleForward *
        (player_.spec().projectileSpeed * player_.spec().projectileLifetimeSec);
    const auto aim = Physics::traceSegment(muzzle.barrelHingeWorld, end, displayedColliders_, player_.id());
    frame.hasImpact = aim.hit;
    frame.impactPoint = aim.hit ? aim.point : end;
    frame.canHitEnemy = aim.hit && findAliveEnemy(aim.entityId);
    if (player_.alive())
    {
        const glm::vec3 aimColor = frame.canHitEnemy ? glm::vec3{1.0f, 0.40f, 0.08f} : glm::vec3{0.20f, 0.90f, 1.0f};
        const glm::vec3 aimLineEnd = aim.hit ? aim.point : muzzle.muzzleOrigin + muzzle.muzzleForward * 26.0f;
        frame.lines.push_back({muzzle.muzzleOrigin, aimLineEnd, aimColor});
        if (aim.hit)
        {
            const auto normal = aim.normal;
            const auto tangent = glm::normalize(glm::cross(normal, std::abs(normal.y) < 0.8f ?
                glm::vec3{0, 1, 0} : glm::vec3{1, 0, 0}));
            const auto bitangent = glm::cross(normal, tangent);
            const auto origin = aim.point + normal * 0.025f;
            auto ring = [&](int i) {
                const float angle = glm::two_pi<float>() * static_cast<float>(i) / 24.0f;
                return origin + 0.26f * (tangent * std::cos(angle) + bitangent * std::sin(angle));
            };
            for (int i = 0; i < 24; ++i)
                frame.lines.push_back({ring(i), ring(i + 1), aimColor});
        }
    }
    frame.debugOverlay = debugOverlay_;
    frame.playerPos = player_.position();
    frame.playerAirborne = player_.isAirborne();
    frame.playerHeight = player_.heightAboveGround(&ramp_);
    frame.playerHp = player_.hp();
    frame.playerMaxHp = player_.maxHp();
    frame.totalEnemies = static_cast<std::uint32_t>(enemies_.size());
    frame.aliveEnemies = 0;
    const EnemyEntity* hudTarget = findAliveEnemy(trickshot_.selectedTargetId());
    if (hudTarget == nullptr)
        hudTarget = findAliveEnemy(hoveredEnemyId_);
    for (const EnemyEntity& enemy : enemies_)
    {
        if (enemy.tank.alive())
        {
            ++frame.aliveEnemies;
            if (hudTarget == nullptr)
                hudTarget = &enemy;
        }
    }
    if (hudTarget != nullptr)
    {
        frame.targetHp = hudTarget->tank.hp();
        frame.targetMaxHp = hudTarget->tank.maxHp();
    }
    else if (!enemies_.empty())
    {
        frame.targetHp = 0;
        frame.targetMaxHp = enemies_.front().tank.maxHp();
    }
    frame.matchOutcome = matchOutcome_;
    frame.totalTargetHits = totalTargetHits_;
    frame.activeProjectiles = projectiles_.size();
    frame.cameraRequest = trickshot_.cameraRequest();
    frame.trickshot = trickshot_.hudState();
    frame.zoomAlphaFade = trickshot_.zoomAlphaFade();
    frame.zoomTargetPos = trickshot_.zoomFocusPoint();
    frame.boostRatio = player_.boostBlend();
    frame.chargeProgress = trickshot_.chargeProgress();
    frame.cursorPos = lastCursorPos_;

    for (const OBB& wall : walls_)
    {
        const glm::vec3 tint = wall.halfExtents.y > 3.0f
            ? glm::vec3{0.25f, 0.33f, 0.40f}
            : (wall.halfExtents.y < 1.0f ? glm::vec3{0.66f, 0.42f, 0.16f} : glm::vec3{0.47f, 0.54f, 0.61f});
        frame.boxes.push_back({makeOBBDrawMatrix(wall), tint,
            false, false, false, wall.center, glm::length(wall.halfExtents)});
    }

    const glm::vec3 lanePaint{0.30f, 0.69f, 0.71f};
    for (const glm::vec3 mark : {glm::vec3{-0.9f, 0.018f, 17.0f}, glm::vec3{-0.9f, 0.018f, 11.0f},
             glm::vec3{2.0f, 0.018f, 2.0f}, glm::vec3{3.0f, 0.018f, -4.0f}})
    {
        const glm::vec3 tip = mark + glm::vec3{0.0f, 0.0f, -1.2f};
        frame.lines.push_back({mark + glm::vec3{-0.8f, 0.0f, 0.0f}, tip, lanePaint});
        frame.lines.push_back({mark + glm::vec3{0.8f, 0.0f, 0.0f}, tip, lanePaint});
    }

    for (const Drum& drum : drums_)
    {
        OBB visual = drum.box;
        float tilt = 0.0f;
        if (drum.phase == DrumPhase::Primed)
        {
            // Time shapes the pulse. The path applies it to the cylinder about its local Z.
            const float t = std::clamp(drum.phaseElapsed / kDrumPrimeSeconds, 0.0f, 1.0f);
            const float pulse = t * t * (3.0f - 2.0f * t);
            visual.halfExtents *= 1.0f + 0.16f * pulse;
            tilt = std::sin(glm::two_pi<float>() * t) * 0.13f;
        }
        else if (!drum.solid())
        {
            visual.halfExtents *= glm::vec3{1.08f, 0.52f, 1.08f};
            const float t = std::clamp(drum.phaseElapsed / kDrumBlastSeconds, 0.0f, 1.0f);
            const float remaining = 1.0f - t;
            visual.center.y = visual.halfExtents.y + 0.24f * remaining * remaining;
            tilt = std::cos(10.0f * t) * 0.28f * remaining * remaining;
        }

        visual.axes *= glm::mat3(glm::rotate(glm::mat4{1.0f}, tilt, glm::vec3{0.0f, 0.0f, 1.0f}));
        frame.boxes.push_back({makeOBBDrawMatrix(visual),
            drum.solid() ? glm::vec3{0.92f, 0.56f, 0.34f} : glm::vec3{0.58f, 0.44f, 0.34f},
            false, false, false, visual.center, glm::length(visual.halfExtents),
            drum.solid() ? shared::BoxModelKind::BarrelIntact : shared::BoxModelKind::BarrelDamaged});
    }
    const OBB barricadeOBB = barricade_.toOBB(alpha);
    frame.boxes.push_back({makeOBBDrawMatrix(floorBox_), glm::vec3{0.22f, 0.25f, 0.29f}, false, false, true, floorBox_.center, 0.0f});
    frame.boxes.push_back({makeOBBDrawMatrix(rampDeckBox_), glm::vec3{0.76f, 0.56f, 0.22f}, false, false, false, rampDeckBox_.center, glm::length(rampDeckBox_.halfExtents)});
    frame.boxes.push_back({makeOBBDrawMatrix(rampSupportBox_), glm::vec3{0.50f, 0.37f, 0.16f}, false, false, false, rampSupportBox_.center, glm::length(rampSupportBox_.halfExtents)});
    frame.boxes.push_back({makeOBBDrawMatrix(barricadeOBB), glm::vec3{0.52f, 0.55f, 0.60f}, false, false, false, barricadeOBB.center, glm::length(barricadeOBB.halfExtents)});

    if (debugOverlay_)
    {
        frame.boxes.push_back({makeOBBDrawMatrix(rampDeckBox_), glm::vec3{1.0f, 0.85f, 0.35f}, true, false, false, rampDeckBox_.center, glm::length(rampDeckBox_.halfExtents)});
        frame.boxes.push_back({makeOBBDrawMatrix(barricadeOBB), glm::vec3{0.85f, 0.88f, 0.92f}, true, false, false, barricadeOBB.center, glm::length(barricadeOBB.halfExtents)});

        for (int g = -45; g <= 45; g += 5)
        {
            const float c = static_cast<float>(g);
            const glm::vec3 gridColor = (g == 0)
                ? glm::vec3{0.38f, 0.42f, 0.48f}
                : glm::vec3{0.28f, 0.31f, 0.36f};
            frame.lines.push_back({glm::vec3{-kFloorHalfWidth, 0.01f, c}, glm::vec3{kFloorHalfWidth, 0.01f, c}, gridColor});
            frame.lines.push_back({glm::vec3{c, 0.01f, -kFloorHalfWidth}, glm::vec3{c, 0.01f, kFloorHalfWidth}, gridColor});
        }
    }

    appendTankPreview(
        frame,
        player_.evaluatePose(alpha, &ramp_),
        glm::vec3{0.24f, 0.62f, 0.36f},
        debugOverlay_,
        true,
        false,
        false,
        glm::vec3{1.0f},
        shared::TankModelKind::SandTank);

    for (const EnemyEntity& enemy : enemies_)
    {
        const float hpRatio = (enemy.tank.maxHp() > 0)
            ? static_cast<float>(enemy.tank.hp()) / static_cast<float>(enemy.tank.maxHp())
            : 0.0f;
        const glm::vec3 enemyBoxColor = enemy.tank.alive()
            ? glm::mix(glm::vec3{0.95f, 0.55f, 0.18f}, glm::vec3{0.82f, 0.24f, 0.24f}, hpRatio)
            : glm::vec3{0.32f, 0.32f, 0.34f};
        const glm::vec3 enemyModelTint = enemy.tank.alive()
            ? glm::mix(glm::vec3{1.35f, 0.58f, 0.36f}, glm::vec3{1.0f, 1.0f, 1.0f}, hpRatio)
            : glm::vec3{0.35f, 0.35f, 0.38f};
        const bool isSelected = enemy.tank.alive() && (enemy.id == trickshot_.selectedTargetId());

        appendTankPreview(
            frame,
            enemy.tank.evaluatePose(alpha, &ramp_),
            enemyBoxColor,
            debugOverlay_ && enemy.tank.alive(),
            false,
            isSelected,
            isSelected,
            enemyModelTint,
            shared::TankModelKind::HoverEnemy);

        if (isSelected && debugOverlay_)
        {
            appendGroundCircle(
                frame.lines,
                enemy.tank.position(),
                trickshot_.config().maxRadiusR,
                glm::vec3{0.18f, 0.90f, 0.95f});
        }
    }

    for (const ExplosionBurst& burst : explosionBursts_)
    {
        const float p = std::clamp(burst.elapsed / burst.duration, 0.0f, 1.0f);
        const float radius = 0.7f + p * 3.4f;
        const float coreScale = std::max(0.25f, (1.0f - p) * 2.2f);
        const glm::vec3 burstColor = glm::mix(glm::vec3{1.0f, 0.92f, 0.30f}, glm::vec3{1.0f, 0.32f, 0.08f}, p);

        const glm::mat4 coreDraw =
            glm::translate(glm::mat4{1.0f}, burst.origin + glm::vec3{0.0f, coreScale * 0.4f, 0.0f}) *
            glm::scale(glm::mat4{1.0f}, glm::vec3{coreScale});
        frame.boxes.push_back({coreDraw, burstColor, false, false, true, burst.origin, coreScale});
        appendGroundCircle(frame.lines, burst.origin, radius, burstColor, 20);
    }

    const float t = std::clamp(alpha, 0.0f, 1.0f);
    for (const Projectile& proj : projectiles_)
    {
        const glm::vec3 renderPos = glm::mix(proj.prevPos, proj.pos, t);
        frame.shells.push_back({renderPos, proj.velocity});
        const glm::mat4 projDraw =
            glm::translate(glm::mat4{1.0f}, renderPos) *
            glm::scale(glm::mat4{1.0f}, glm::vec3{0.30f});
        frame.boxes.push_back({
            projDraw,
            glm::vec3{0.96f, 0.14f, 0.12f},
            false,
            false,
            true,
            renderPos,
            0.30f,
            shared::BoxModelKind::ProjectileFallback});
    }

    return frame;
}

void runCp01UnitChecks()
{
    std::println("=== [CP01 QA Unit Checks] ===");

    {
        TimeManager tm{};
        InputBuffer input{};
        input.reset();
        tm.reset();

        input.onMouseButton(0, 1);
        tm.beginFrame(1.0f / 240.0f, 1.0f);
        int frame1Ticks = 0;
        int fireCount = 0;
        while (tm.consumeStep())
        {
            ++frame1Ticks;
            if (input.peekCommand().fireRequested)
                ++fireCount;
            input.consumeOneShot();
        }
        const bool retainedAfterZeroTick = input.peekCommand().fireRequested;

        tm.beginFrame(3.0f / 240.0f, 1.0f);
        int frame2Ticks = 0;
        while (tm.consumeStep())
        {
            ++frame2Ticks;
            if (input.peekCommand().fireRequested)
                ++fireCount;
            input.consumeOneShot();
        }

        const bool pass = (frame1Ticks == 0) && retainedAfterZeroTick && (frame2Ticks == 2) && (fireCount == 1);
        std::println(
            "[QA-02] {} | frame1Ticks={} retained={} frame2Ticks={} totalFireRequests={}",
            pass ? "PASS" : "FAIL",
            frame1Ticks,
            retainedAfterZeroTick,
            frame2Ticks,
            fireCount);
    }

    {
        const auto countTicks = [](int frames, float scale)
        {
            TimeManager tm{};
            tm.reset();
            int ticks = 0;
            const float dt = 1.0f / static_cast<float>(frames);
            for (int i = 0; i < frames; ++i)
            {
                tm.beginFrame(dt, scale);
                while (tm.consumeStep())
                    ++ticks;
            }
            return ticks;
        };

        const int n30 = countTicks(30, 1.0f);
        const int n60 = countTicks(60, 1.0f);
        const int n120 = countTicks(120, 1.0f);
        const int s30 = countTicks(30, 0.25f);
        const int s60 = countTicks(60, 0.25f);
        const int s120 = countTicks(120, 0.25f);

        const auto nearTick = [](int actual, int expected) { return std::abs(actual - expected) <= 1; };
        const bool pass = nearTick(n30, 120) && nearTick(n60, 120) && nearTick(n120, 120) &&
                          nearTick(s30, 30) && nearTick(s60, 30) && nearTick(s120, 30);
        std::println(
            "[QA-03] {} | 1.0x=({}, {}, {}) [exp 120] | 0.25x=({}, {}, {}) [exp 30]",
            pass ? "PASS" : "FAIL",
            n30,
            n60,
            n120,
            s30,
            s60,
            s120);
    }

    {
        TraceCollider front{};
        front.ownerId = 10;
        front.part = PartKind::Body;
        front.box = OBB{glm::vec3{0.0f, 1.0f, -3.0f}, glm::mat3{1.0f}, glm::vec3{0.6f, 0.6f, 0.1f}};

        TraceCollider back{};
        back.ownerId = 11;
        back.part = PartKind::Body;
        back.box = OBB{glm::vec3{0.0f, 1.0f, -6.0f}, glm::mat3{1.0f}, glm::vec3{0.6f, 0.6f, 0.1f}};

        const TraceCollider targets[2]{front, back};
        int frontHits = 0;
        int backHits = 0;

        const SegmentHit hit = Physics::traceSegment(
            glm::vec3{0.0f, 1.0f, 0.0f},
            glm::vec3{0.0f, 1.0f, -10.0f},
            targets,
            1);
        if (hit.hit && hit.entityId == front.ownerId)
            ++frontHits;
        if (hit.hit && hit.entityId == back.ownerId)
            ++backHits;

        const bool pass = (frontHits == 1) && (backHits == 0);
        std::println(
            "[QA-06] {} | hitId={} frontHits={} backHits={}",
            pass ? "PASS" : "FAIL",
            hit.entityId,
            frontHits,
            backHits);
    }
}

void runCp02UnitChecks()
{
    std::println("=== [CP02 QA Unit Checks] ===");

    {
        TrickshotController ctrl{};
        TrickshotConfig cfg{};
        cfg.minHeightH = 2.0f;
        cfg.maxRadiusR = 10.0f;
        ctrl.reset(cfg);
        ctrl.setSelectedTargetForTest(2);

        const glm::vec3 targetPos{0.0f, 0.0f, 0.0f};
        const bool atBoundary = ctrl.canEnter(true, cfg.minHeightH, true, glm::vec3{cfg.maxRadiusR, cfg.minHeightH, 0.0f}, targetPos);
        const bool outsideRadius = ctrl.canEnter(true, cfg.minHeightH, true, glm::vec3{cfg.maxRadiusR + 0.01f, cfg.minHeightH, 0.0f}, targetPos);
        const bool belowHeight = ctrl.canEnter(true, cfg.minHeightH - 0.01f, true, glm::vec3{cfg.maxRadiusR, cfg.minHeightH - 0.01f, 0.0f}, targetPos);

        const bool pass = atBoundary && !outsideRadius && !belowHeight;
        std::println(
            "[QA-09] {} | (H,R)={} (H,R+eps)={} (H-eps,R)={}",
            pass ? "PASS" : "FAIL",
            atBoundary,
            outsideRadius,
            belowHeight);
    }
}

void runCp04UnitChecks()
{
    std::println("=== [CP04 QA Unit Checks] ===");

    {
        OBB box{};
        box.center = glm::vec3{0.0f, 0.5f, 0.0f};
        box.axes = glm::mat3{1.0f};
        box.halfExtents = glm::vec3{1.1f, 0.45f, 1.5f};

        const glm::vec3 impulse{0.0f, 0.0f, -8.0f};
        glm::vec3 centerVel{0.0f}, centerAng{0.0f};
        glm::vec3 cornerVel{0.0f}, cornerAng{0.0f};

        Physics::applyImpulseAt(box, 1.0f, box.center, impulse, centerVel, centerAng);
        Physics::applyImpulseAt(box, 1.0f, box.center + glm::vec3{0.9f, 0.0f, 0.0f}, impulse, cornerVel, cornerAng);

        const bool sameLin = glm::distance(centerVel, cornerVel) < 1e-5f;
        const bool centerZeroSpin = glm::length(centerAng) < 1e-5f;
        const bool cornerSpinsYaw = cornerAng.y > 0.1f;
        const bool pass = sameLin && centerZeroSpin && cornerSpinsYaw;
        std::println(
            "[QA-15] {} | sameLin={} centerSpin={:.4f} cornerYawSpin={:.3f}",
            pass ? "PASS" : "FAIL",
            sameLin,
            glm::length(centerAng),
            cornerAng.y);
    }

    {
        const glm::mat3 rotA = glm::mat3(glm::rotate(glm::mat4{1.0f}, 0.42f, glm::vec3{0.0f, 1.0f, 0.0f}));
        const glm::mat3 rotB = glm::mat3(glm::rotate(glm::mat4{1.0f}, -0.31f, glm::vec3{0.0f, 1.0f, 0.0f}));
        const OBB boxA{glm::vec3{0.0f, 0.6f, 0.0f}, rotA, glm::vec3{1.0f, 0.5f, 1.2f}};
        const OBB boxFar{glm::vec3{4.0f, 0.6f, 0.0f}, rotB, glm::vec3{0.8f, 0.5f, 0.8f}};
        const OBB boxOverlap{glm::vec3{1.2f, 0.6f, 0.2f}, rotB, glm::vec3{0.8f, 0.5f, 0.8f}};

        glm::vec3 n1{}, n2{};
        float d1 = 0.0f, d2 = 0.0f;
        const bool separated = !Physics::contactOBB(boxA, boxFar, n1, d1);
        const bool overlapped = Physics::contactOBB(boxA, boxOverlap, n2, d2) && std::isfinite(d2) && d2 > 0.0f;

        ArenaScene testScene{};
        testScene.reset();
        int firstDrumExplosions = 0;
        if (!testScene.drums_.empty())
        {
            const EntityId firstId = testScene.drums_.front().id;
            testScene.primeDrum(testScene.drums_.front());
            testScene.primeDrum(testScene.drums_.front());
            testScene.updateDrums(kDrumPrimeSeconds);
            testScene.updateDrums(kDrumPrimeSeconds);
            for (const shared::FXEvent& fx : testScene.consumeEffects())
            {
                if (fx.kind == shared::FXKind::Explosion && fx.sourceId == firstId)
                    ++firstDrumExplosions;
            }
        }

        const bool pass = separated && overlapped && (firstDrumExplosions == 1);
        std::println(
            "[QA-17] {} | separated={} overlapped={} depth={:.3f} drumExplosions={}",
            pass ? "PASS" : "FAIL",
            separated,
            overlapped,
            d2,
            firstDrumExplosions);
    }
}

void runCp05UnitChecks()
{
    std::println("=== [CP05 QA Unit Checks] ===");

    EnemyEntity enemy{};
    enemy.id = 20;
    TankSpec spec = makeSandTankSpec();
    enemy.tank.reset(enemy.id, glm::vec3{0.0f, 0.0f, -10.0f}, glm::pi<float>(), spec);
    enemy.patrolWaypoints = {glm::vec3{-6.0f, 0.0f, -10.0f}, glm::vec3{6.0f, 0.0f, -10.0f}};

    // 1) Airborne / hit recovery -> must halt driving & never fire.
    enemy.tank.applyHitImpulse(glm::vec3{0.0f, 0.6f, -10.0f}, glm::vec3{0.0f, 0.0f, -1.0f});
    const EnemyBrainCommand recCmd = enemy.tickBrain(1.0f / 120.0f, {true, glm::vec3{0.0f, 0.0f, 6.0f}, {}, {}});
    const bool recoveryOk = (recCmd.mode == EnemyAiMode::Recovery) && !recCmd.fireRequested &&
                            (glm::length(recCmd.worldMoveDirXZ) < 1e-4f);

    // Reset grounded upright for remaining priority checks.
    enemy.tank.reset(enemy.id, glm::vec3{0.0f, 0.0f, -10.0f}, glm::pi<float>(), spec);
    enemy.recoveryHoldSec = 0.0f;

    // 2) Hazard drum near player -> prioritize drum over direct player aim.
    const std::pair<EntityId, OBB> drumItem{
        99,
        OBB{glm::vec3{0.0f, 0.85f, 4.0f}, glm::mat3{1.0f}, glm::vec3{0.62f, 0.85f, 0.62f}}};
    const TraceCollider drumCol{99, PartKind::Prop, drumItem.second};
    enemy.tank.aimAt(drumItem.second.center, true);
    const EnemyBrainCommand hazCmd = enemy.tickBrain(
        1.0f / 120.0f,
        {true, glm::vec3{1.5f, 0.0f, 5.5f}, std::span{&drumCol, 1}, std::span{&drumItem, 1}});
    const bool hazardOk = (hazCmd.mode == EnemyAiMode::HazardShot) && hazCmd.fireRequested;

    // 3) Clear sight & range without nearby drum -> ranged combat.
    enemy.tank.aimAt(glm::vec3{0.0f, 0.85f, 6.0f}, true);
    const EnemyBrainCommand combatCmd = enemy.tickBrain(
        1.0f / 120.0f,
        {true, glm::vec3{0.0f, 0.0f, 6.0f}, {}, {}});
    const bool combatOk = (combatCmd.mode == EnemyAiMode::RangedCombat) && combatCmd.fireRequested;

    // 4) Occluded after sensing player -> chase last known position.
    const TraceCollider wallCol{
        50,
        PartKind::Prop,
        OBB{glm::vec3{0.0f, 1.0f, -2.0f}, glm::mat3{1.0f}, glm::vec3{4.0f, 2.0f, 0.5f}}};
    const EnemyBrainCommand chaseCmd = enemy.tickBrain(
        1.0f / 120.0f,
        {true, glm::vec3{0.0f, 0.0f, 6.0f}, std::span{&wallCol, 1}, {}});
    const bool chaseOk = (chaseCmd.mode == EnemyAiMode::Chase) && !chaseCmd.fireRequested &&
                         (glm::length(chaseCmd.worldMoveDirXZ) > 0.1f);

    // 5) Unaware state -> patrol waypoints.
    enemy.hasLastKnownPlayerPos = false;
    enemy.memoryRemainingSec = 0.0f;
    const EnemyBrainCommand patrolCmd = enemy.tickBrain(
        1.0f / 120.0f,
        {true, glm::vec3{0.0f, 0.0f, 6.0f}, std::span{&wallCol, 1}, {}});
    const bool patrolOk = (patrolCmd.mode == EnemyAiMode::Patrol) && !patrolCmd.fireRequested &&
                          (glm::length(patrolCmd.worldMoveDirXZ) > 0.1f);

    const bool pass = recoveryOk && hazardOk && combatOk && chaseOk && patrolOk;
    std::println(
        "[QA-19] {} | recovery={} hazard={} combat={} chase={} patrol={}",
        pass ? "PASS" : "FAIL",
        recoveryOk,
        hazardOk,
        combatOk,
        chaseOk,
        patrolOk);
}
} // namespace game
