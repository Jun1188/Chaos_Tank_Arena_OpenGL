#include "game/ArenaScene.h"
#include "game/DrumFx.h"
#include "game/EnemyBt.h"
#include "game/LiveTuning.h"
#include "game/ArenaMap.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <print>
#include <string_view>

namespace game
{
namespace
{
constexpr float kFloorHalfThickness = 0.25f;
constexpr float kDrumPrimeSeconds = 0.13f;
constexpr float kDrumBlastSeconds = 0.36f;
const glm::vec3 kDrumHalfExtents{0.62f, 0.85f, 0.62f};
constexpr glm::vec3 kEnemyHullColor{0.78f, 0.16f, 0.12f};
constexpr float kHeavyEnemyScale = 1.35f;

TankSpec makeArenaEnemySpec()
{
    TankSpec spec = makeSandTankSpec();
    spec.comicManeuvers = false;
    spec.moveSpeed = 6.2f;
    spec.turnSpeedRad = 7.8f;
    spec.projectileSpeed = 26.0f;
    spec.maxHp = 75;
    spec.projectileDamage = 10;
    spec.fireCooldownSec = 2.4f;
    return spec;
}

TankSpec makeArenaHeavyEnemySpec()
{
    constexpr float kScale = kHeavyEnemyScale;
    TankSpec spec = makeSandTankSpec();
    spec.bodyHalfExtents *= kScale;
    spec.bodyLocalOffset *= kScale;
    spec.bodyLocalOffset.y = spec.bodyHalfExtents.y;
    spec.turretMount *= kScale;
    spec.turretHalfExtents *= kScale;
    spec.turretLocalOffset *= kScale;
    spec.barrelHinge *= kScale;
    spec.barrelHalfExtents *= kScale;
    spec.barrelLocalOffset *= kScale;
    spec.muzzleOffset *= kScale;
    spec.roadWheelRadius *= kScale;
    spec.trackHalfSpacing *= kScale;
    spec.comicManeuvers = false;
    spec.moveSpeed = 5.0f;
    spec.maxHp = 110;
    spec.projectileDamage = 14;
    spec.fireCooldownSec = 2.8f;
    return spec;
}

std::string_view partName(PartKind part)
{
    switch (part)
    {
    case PartKind::Wall:
        return "Wall";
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

    frame.boxes.push_back({pose.bodyDraw, baseColor, false, true, isZoomTarget, pose.bodyOBB.center,
        glm::length(pose.bodyOBB.halfExtents), shared::BoxModelKind::Box, modelKind});
    frame.boxes.push_back({pose.turretDraw, baseColor * 1.18f, false, true, true, pose.turretOBB.center,
        glm::length(pose.turretOBB.halfExtents), shared::BoxModelKind::Box, modelKind});
    frame.boxes.push_back({pose.barrelDraw, baseColor * 0.82f, false, true, true, pose.barrelOBB.center,
        glm::length(pose.barrelOBB.halfExtents), shared::BoxModelKind::Box, modelKind});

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
    glm::vec2 arenaHalfExtents,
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

    pos.x = std::clamp(pos.x, -arenaHalfExtents.x, arenaHalfExtents.x);
    pos.z = std::clamp(pos.z, -arenaHalfExtents.y, arenaHalfExtents.y);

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

    const bt::Tree& tree = bt::enemyTree();
    strafePhase += dt * tree.globals.strafeRate;
    if (memoryRemainingSec > 0.0f)
        memoryRemainingSec = std::max(0.0f, memoryRemainingSec - dt);

    const bool tiltedHard = pose.bodyOBB.axes[1].y < tree.globals.recoverUpYMin;
    if (tank.isAirborne() || tank.isRollingFromContact() || tiltedHard)
        recoveryHoldSec = std::max(recoveryHoldSec, tree.globals.recoverHoldSec);
    else if (recoveryHoldSec > 0.0f)
        recoveryHoldSec = std::max(0.0f, recoveryHoldSec - dt);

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

    // ---- leaves (docs/editor/LIVE_PROTOCOL.md BT section). Return true on success. ----
    const auto check = [&](const bt::Node& n) -> bool
    {
        if (n.key == "tilted_or_airborne")
        {
            const bool tilted = pose.bodyOBB.axes[1].y < n.param("up_y_min", tree.globals.recoverUpYMin);
            return tank.isAirborne() || tank.isRollingFromContact() || tilted || recoveryHoldSec > 0.0f;
        }
        if (n.key == "target_alive")
            return ctx.playerAlive;
        if (n.key == "target_visible")
        {
            if (!ctx.playerAlive || glm::distance(tank.position(), ctx.playerPos) > n.param("range", 58.0f))
                return false;
            const glm::vec3 eyePos = pose.turretOBB.center + glm::vec3{0.0f, 0.35f, 0.0f};
            const SegmentHit los = Physics::traceSegment(eyePos, ctx.playerPos + glm::vec3{0.0f, 0.85f, 0.0f}, ctx.colliders, id);
            if (los.hit && !(ctx.playerId != kInvalidEntityId && los.entityId == ctx.playerId))
                return false;
            lastKnownPlayerPos = ctx.playerPos;
            hasLastKnownPlayerPos = true;
            memoryRemainingSec = n.param("memory_sec", 7.5f);
            return true;
        }
        return false; // unknown check
    };

    const auto act = [&](const bt::Node& n) -> bool
    {
        if (n.key == "halt")
        {
            out.mode = EnemyAiMode::Recovery;
            return true;
        }
        if (n.key == "hazard_shot")
        {
            // Detonate an explosive drum near the player when a clean line of fire exists.
            if (!ctx.playerAlive)
                return false;
            for (const auto& [drumId, drumBox] : ctx.activeDrums)
            {
                if (glm::distance(drumBox.center, ctx.playerPos) > n.param("trigger_radius", 8.0f))
                    continue;
                const SegmentHit sight = Physics::traceSegment(pose.muzzleOrigin, drumBox.center, ctx.colliders, id);
                if (sight.hit && sight.entityId != drumId)
                    continue;
                out.mode = EnemyAiMode::HazardShot;
                out.aimTarget = drumBox.center;
                const glm::vec3 toDrum = glm::normalize(drumBox.center - pose.muzzleOrigin);
                out.fireRequested = (tank.cooldownRemaining() <= 0.0f)
                    && (glm::dot(pose.muzzleForward, toDrum) > n.param("aim_dot", 0.955f));
                return true;
            }
            return false;
        }
        if (n.key == "strafe_and_fire")
        {
            if (!ctx.playerAlive)
                return false;
            const glm::vec3 playerCenter = ctx.playerPos + glm::vec3{0.0f, 0.85f, 0.0f};
            const float distToPlayer = glm::distance(tank.position(), ctx.playerPos);
            out.mode = EnemyAiMode::RangedCombat;
            out.aimTarget = playerCenter;
            glm::vec3 toPlayerXZ{ctx.playerPos.x - tank.position().x, 0.0f, ctx.playerPos.z - tank.position().z};
            const float horizLen = glm::length(toPlayerXZ);
            toPlayerXZ = (horizLen > 1e-4f) ? (toPlayerXZ / horizLen) : glm::vec3{0.0f, 0.0f, 1.0f};
            const glm::vec3 strafeRight{-toPlayerXZ.z, 0.0f, toPlayerXZ.x};
            const float radialDrive = (distToPlayer > n.param("far", 26.0f)) ? n.param("approach", 0.85f)
                : (distToPlayer < n.param("near", 14.0f) ? n.param("retreat", -0.65f) : 0.0f);
            const float strafeDrive = std::sin(strafePhase) * n.param("strafe", 0.65f);
            out.worldMoveDirXZ = steerAroundObstacle(toPlayerXZ * radialDrive + strafeRight * strafeDrive);
            const glm::vec3 muzzleToTarget = glm::normalize(playerCenter - pose.muzzleOrigin);
            out.fireRequested = (tank.cooldownRemaining() <= 0.0f)
                && (glm::dot(pose.muzzleForward, muzzleToTarget) > n.param("aim_dot", 0.965f));
            return true;
        }
        if (n.key == "chase")
        {
            // Chase the last sensed player position before falling back to patrol.
            if (!ctx.playerAlive || !hasLastKnownPlayerPos || memoryRemainingSec <= 0.0f)
                return false;
            const glm::vec3 toLastXZ{lastKnownPlayerPos.x - tank.position().x, 0.0f, lastKnownPlayerPos.z - tank.position().z};
            if (glm::length(toLastXZ) <= n.param("arrive_dist", 2.4f))
            {
                hasLastKnownPlayerPos = false;
                return false;
            }
            out.mode = EnemyAiMode::Chase;
            out.worldMoveDirXZ = steerAroundObstacle(toLastXZ);
            out.aimTarget = lastKnownPlayerPos + glm::vec3{0.0f, 0.85f, 0.0f};
            return true;
        }
        if (n.key == "patrol")
        {
            out.mode = EnemyAiMode::Patrol;
            if (!patrolWaypoints.empty())
            {
                patrolIndex %= patrolWaypoints.size();
                glm::vec3 wp = patrolWaypoints[patrolIndex];
                glm::vec3 toWpXZ{wp.x - tank.position().x, 0.0f, wp.z - tank.position().z};
                if (glm::length(toWpXZ) < n.param("arrive_dist", 2.0f) && patrolWaypoints.size() > 1)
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
                                scanFwd * 12.0f + scanRight * (std::sin(strafePhase * 0.8f) * n.param("scan_amp", 3.2f));
            }
            return true;
        }
        return false; // unknown action
    };

    // ---- tree walk: success/failure only, re-evaluated every tick ----
    std::string activePath;
    struct Walker
    {
        const decltype(check)& check;
        const decltype(act)& act;
        std::string& activePath;
        bool run(const bt::Node& n, const std::string& parent) const
        {
            if (!n.enabled)
                return false;
            const std::string path = n.segment().empty() ? parent
                : (parent.empty() ? n.segment() : parent + "/" + n.segment());
            switch (n.type)
            {
            case bt::NodeType::Selector:
                for (const bt::Node& c : n.children)
                    if (run(c, path))
                        return true;
                return false;
            case bt::NodeType::Sequence:
                for (const bt::Node& c : n.children)
                    if (!run(c, path))
                        return false;
                return true;
            case bt::NodeType::Inverter:
                return !run(n.children.front(), path);
            case bt::NodeType::Condition:
                return check(n);
            case bt::NodeType::Action:
                if (!act(n))
                    return false;
                activePath = path;
                return true;
            }
            return false;
        }
    };
    if (!Walker{check, act, activePath}.run(tree.root, {}))
    {
        out = EnemyBrainCommand{};
        out.aimTarget = pose.muzzleOrigin + pose.muzzleForward * 12.0f;
        out.mode = EnemyAiMode::Patrol;
        activePath.clear();
    }
    lastMode = out.mode;
    lastNodePath = std::move(activePath);
    return out;
}

EntityId ArenaScene::spawnEnemy(
    const TankSpec& spec,
    const glm::vec3& groundPos,
    float bodyYawRad,
    std::vector<glm::vec3> patrolWaypoints,
    bool heavy)
{
    EnemyEntity enemy{};
    enemy.id = nextEntityId_++;
    enemy.heavy = heavy;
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
    floorBox_.halfExtents = glm::vec3{map_.width * 0.5f, kFloorHalfThickness, map_.depth * 0.5f};

    ramps_.clear();
    for (const auto& source : map_.ramps)
    {
        RampGeometry geometry{};
        auto& ramp = geometry.surface;
        ramp = {source.x - source.width * 0.5f, source.x + source.width * 0.5f,
            source.z + source.length * 0.5f, source.z - source.length * 0.5f, source.height};
        const float run = ramp.startZ - ramp.endZ;
        const float rise = ramp.topHeight;
        const float deckLength = std::sqrt(run * run + rise * rise);
        const float slope = ramp.slopePitchRad();
        const glm::mat4 deckRot = glm::rotate(glm::mat4{1.0f}, slope, glm::vec3{1.0f, 0.0f, 0.0f});
        const glm::mat3 deckAxes = glm::mat3(deckRot);
        const float halfThick = 0.14f;
        const glm::vec3 topMid{
            (ramp.minX + ramp.maxX) * 0.5f,
            rise * 0.5f,
            (ramp.startZ + ramp.endZ) * 0.5f};

        geometry.deck.center = topMid - deckAxes[1] * halfThick;
        geometry.deck.axes = deckAxes;
        geometry.deck.halfExtents = glm::vec3{(ramp.maxX - ramp.minX) * 0.5f, halfThick, deckLength * 0.5f};

        geometry.support.center = glm::vec3{(ramp.minX + ramp.maxX) * 0.5f, rise * 0.42f, ramp.endZ + std::min(0.85f, run * 0.35f)};
        geometry.support.axes = glm::mat3{1.0f};
        geometry.support.halfExtents = glm::vec3{(ramp.maxX - ramp.minX) * 0.48f, rise * 0.42f, std::min(0.85f, run * 0.35f)};
        ramps_.push_back(geometry);
    }

    // South staging yard -> staggered gates -> north yard. The east ramp crosses the low side gate.
    walls_.clear();
    for (const auto& wall : map_.walls)
        walls_.push_back({{wall.x, wall.height * 0.5f, wall.z}, glm::mat3{1.0f},
            {wall.width * 0.5f, wall.height * 0.5f, wall.depth * 0.5f}});

    nextEntityId_ = 1;
    const EntityId playerId = nextEntityId_++;
    const auto spawnPosition = [this](float x, float z) {
        const glm::vec3 point{x, 0.0f, z};
        return glm::vec3{x, surfaceHeight(point), z};
    };
    const auto& start = map_.player;
    player_.reset(playerId, spawnPosition(start.x, start.z), glm::radians(start.degrees), makeSandTankSpec());

    enemies_.clear();
    const TankSpec enemySpec = makeArenaEnemySpec();
    const TankSpec heavyEnemySpec = makeArenaHeavyEnemySpec();
    for (const auto& record : map_.enemies)
    {
        std::vector<glm::vec3> patrol;
        for (const auto& waypoint : record.patrol)
            patrol.push_back({waypoint.x, 0.0f, waypoint.z});
        const auto& enemy = record.spawn;
        const bool isHeavy = (enemies_.size() % 2 == 1);
        spawnEnemy(isHeavy ? heavyEnemySpec : enemySpec, spawnPosition(enemy.x, enemy.z),
            glm::radians(enemy.degrees), std::move(patrol), isHeavy);
    }

    // Movable cover has the same footprint here and in the editor.
    const auto& cover = map_.barricade;
    const glm::vec3 coverGround = spawnPosition(cover.x, cover.z);
    barricade_.reset(nextEntityId_++, coverGround + glm::vec3{0.0f, cover.height * 0.5f, 0.0f},
        {cover.width * 0.5f, cover.height * 0.5f, cover.depth * 0.5f});
    drums_.clear();
    for (const auto& position : map_.barrels)
    {
        const glm::vec3 center = spawnPosition(position.x, position.z) + glm::vec3{0.0f, 0.85f, 0.0f};
        drums_.push_back({nextEntityId_++, {center, glm::mat3{1.0f}, kDrumHalfExtents}});
    }
    projectiles_.clear();
    effects_.clear();
    frameHits_.clear();
    explosionBursts_.clear();
    debris_.clear();
    trickshot_.reset();
    queuedZoomPick_.reset();
    hoveredEnemyId_ = kInvalidEntityId;
    worldAimPoint_ = player_.position() + player_.interpolatedForwardXZ(1.0f) * 20.0f
        + glm::vec3{0.0f, 1.35f, 0.0f};
    player_.aimAt(worldAimPoint_, true);
    totalTargetHits_ = 0;
    playerDriveInput_ = 0.0f;
    editorSelectedId_ = kInvalidEntityId;
    ++stateRevision_;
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
    float mainCamFovDeg)
{
    ++stateRevision_;
    const float clampedDt = std::clamp(rawDt, 0.0f, 0.1f);
    for (ExplosionBurst& burst : explosionBursts_)
        burst.elapsed += clampedDt * trickshot_.timeScale();
    std::erase_if(explosionBursts_, [](const ExplosionBurst& b) { return b.elapsed >= b.duration; });

    for (EnemyEntity& enemy : enemies_)
        enemy.hitFlashRemaining = std::max(0.0f, enemy.hitFlashRemaining - clampedDt);

    const bool allowCombatZoom = (matchOutcome_ == shared::MatchOutcome::Playing) && player_.alive();
    const EnemyEntity* selected = findAliveEnemy(trickshot_.selectedTargetId());
    const bool targetAlive = (selected != nullptr);
    const glm::vec3 playerRenderPos = player_.interpolatedPosition(renderAlpha);
    const glm::vec3 targetRenderPos = targetAlive ? trickshot_.selectedAnchor(selected->tank.evaluatePose(renderAlpha, rampNear(selected->tank.position()))) : glm::vec3{0.0f};
    const TankPose playerPose = player_.evaluatePose(renderAlpha, rampNear(player_.position()));

    trickshot_.update(
        clampedDt,
        rawMouseDelta,
        allowCombatZoom && rmbHeld,
        allowCombatZoom && lmbHeld,
        allowCombatZoom && player_.isAirborne() && !player_.isInRecoilHop(),
        targetAlive,
        mainCamFovDeg,
        playerRenderPos,
        playerPose.muzzleForward,
        targetRenderPos);

    if (allowCombatZoom && trickshot_.isZoomActive())
    {
        const glm::vec3 aimOrigin = playerRenderPos + glm::vec3{0.0f, 1.35f, 0.0f};
        const glm::vec3 targetCenter = targetRenderPos;
        const glm::vec3 zoomedAim = trickshot_.computeAimWorldTarget(aimOrigin, targetAlive, targetCenter);
        player_.aimAt(zoomedAim, true);
        worldAimPoint_ = zoomedAim;
    }
}

const RampSurface* ArenaScene::rampNear(const glm::vec3& position) const
{
    const RampSurface* nearest = nullptr;
    float nearestDistance = 2.5f;
    for (const auto& ramp : ramps_)
    {
        const auto& surface = ramp.surface;
        const float x = std::clamp(position.x, surface.minX, surface.maxX);
        const float z = std::clamp(position.z, surface.endZ, surface.startZ);
        const float distance = glm::length(glm::vec2{position.x - x, position.z - z});
        if (distance < nearestDistance)
        {
            nearestDistance = distance;
            nearest = &surface;
        }
    }
    return nearest;
}

float ArenaScene::surfaceHeight(const glm::vec3& position) const
{
    const RampSurface* surface = rampNear(position);
    return surface ? surface->heightAt(position.x, position.z) : 0.0f;
}

glm::vec3 ArenaScene::boundFollowEye(glm::vec3 eye, const glm::vec3& playerPos) const
{
    // The outermost wall centers on each axis enclose the arena in arena.json.
    const auto& walls = map_.walls;
    if (walls.empty())
        return eye;
    const auto [west, east] = std::minmax_element(walls.begin(), walls.end(),
        [](const auto& a, const auto& b) { return a.x < b.x; });
    const auto [north, south] = std::minmax_element(walls.begin(), walls.end(),
        [](const auto& a, const auto& b) { return a.z < b.z; });
    constexpr float margin = 0.42f + 0.08f;
    eye.x = std::clamp(eye.x, std::min(playerPos.x, west->x + west->width * 0.5f + margin),
        std::max(playerPos.x, east->x - east->width * 0.5f - margin));
    eye.z = std::clamp(eye.z, std::min(playerPos.z, north->z + north->depth * 0.5f + margin),
        std::max(playerPos.z, south->z - south->depth * 0.5f - margin));
    return eye;
}

glm::vec3 ArenaScene::fitCamera(
    const glm::vec3& anchor, const glm::vec3& desired, float& armLength, float dt, float wideWeight) const
{
    constexpr float radius = 0.42f;
    const glm::vec2 arena = mapHalfExtents() - glm::vec2{radius};
    const auto bound = [&](glm::vec3 point) {
        point.x = std::clamp(point.x, -arena.x, arena.x);
        point.z = std::clamp(point.z, -arena.y, arena.y);
        point.y = std::max(point.y, surfaceHeight(point) + radius);
        return point;
    };

    // Camera blockers only change with scene state; reuse them across the several fits per frame.
    if (cameraBlockersRevision_ != stateRevision_)
    {
        cameraBlockers_ = walls_;
        const TankPose playerPose = player_.evaluatePose();
        cameraBlockers_.push_back(playerPose.bodyOBB);
        cameraBlockers_.push_back(playerPose.turretOBB);
        for (const auto& ramp : ramps_)
        {
            cameraBlockers_.push_back(ramp.deck);
            cameraBlockers_.push_back(ramp.support);
        }
        cameraBlockers_.push_back(barricade_.toOBB());
        for (const Drum& drum : drums_)
            if (drum.solid()) cameraBlockers_.push_back(drum.box);
        for (const EnemyEntity& enemy : enemies_)
        {
            if (!enemy.tank.alive())
                continue;
            const auto pose = enemy.tank.evaluatePose();
            cameraBlockers_.push_back(pose.bodyOBB);
            cameraBlockers_.push_back(pose.turretOBB);
            cameraBlockers_.push_back(pose.barrelOBB);
        }
        for (auto& box : cameraBlockers_)
            box.halfExtents += glm::vec3{radius};
        cameraBlockersRevision_ = stateRevision_;
    }
    const std::vector<OBB>& blockers = cameraBlockers_;

    const auto blocked = [&](const glm::vec3& point) {
        return std::any_of(blockers.begin(), blockers.end(), [&](const OBB& box) {
            const glm::vec3 local = glm::abs(glm::transpose(box.axes) * (point - box.center));
            return local.x <= box.halfExtents.x && local.y <= box.halfExtents.y && local.z <= box.halfExtents.z;
        });
    };

    // When an impulse puts the anchor inside geometry, lift to the closest clear height.
    glm::vec3 pivot = bound(anchor);
    for (std::size_t pass = 0; pass < blockers.size() && blocked(pivot); ++pass)
    {
        const glm::vec3 above = pivot + glm::vec3{0.0f, 32.0f, 0.0f};
        float clearY = pivot.y;
        for (const OBB& obstacle : blockers)
        {
            const glm::vec3 local = glm::abs(glm::transpose(obstacle.axes) * (pivot - obstacle.center));
            if (local.x > obstacle.halfExtents.x || local.y > obstacle.halfExtents.y || local.z > obstacle.halfExtents.z)
                continue;

            float fraction{};
            glm::vec3 normal{};
            if (Physics::intersectSegmentOBB(above, pivot, obstacle, fraction, normal))
                clearY = std::max(clearY, glm::mix(above.y, pivot.y, fraction) + 0.06f);
        }
        pivot.y = std::max(clearY, pivot.y + 0.06f);
    }

    const glm::vec3 travel = bound(desired) - pivot;
    const float length = glm::length(travel);
    if (length < 1e-4f)
        return pivot;

    float safeDistance = length;
    for (const OBB& obstacle : blockers)
    {
        float fraction{};
        glm::vec3 normal{};
        if (Physics::intersectSegmentOBB(pivot, pivot + travel, obstacle, fraction, normal))
            safeDistance = std::min(safeDistance, std::max(0.0f, fraction * length - 0.08f));
    }

    // Compress immediately; recover the camera arm with a smooth, collision-checked fade.
    if (armLength < 0.0f || safeDistance < armLength)
        armLength = safeDistance;
    else if (safeDistance == length || safeDistance - armLength > 0.20f)
    {
        const float recovery = glm::mix(liveTuning().camera.zoomArmReturnRate, liveTuning().camera.armReturnRate, wideWeight);
        armLength = glm::mix(armLength, safeDistance, 1.0f - std::exp(-recovery * dt));
    }
    return pivot + travel * (armLength / length);
}

glm::vec3 ArenaScene::constrainCameraLook(
    const glm::vec3& eye, const glm::vec3& target, const glm::vec3& fallback) const
{
    const glm::vec2 limit = mapHalfExtents() - glm::vec2{0.85f};
    glm::vec3 bounded{std::clamp(target.x, -limit.x, limit.x), target.y, std::clamp(target.z, -limit.y, limit.y)};
    const glm::vec2 flat{bounded.x - eye.x, bounded.z - eye.z};
    if (glm::dot(flat, flat) < 0.16f)
    {
        const glm::vec2 direction{fallback.x - eye.x, fallback.z - eye.z};
        const glm::vec2 inward = glm::dot(direction, direction) >= 0.16f ? direction : glm::vec2{-eye.x, -eye.z};
        const glm::vec2 safe = glm::dot(inward, inward) < 0.16f ? glm::vec2{0.0f, -1.0f} : inward;
        bounded = eye + glm::vec3{safe.x, std::clamp(bounded.y - eye.y, -1.0f, 1.0f), safe.y};
    }
    return bounded;
}

AimCameraContext ArenaScene::cameraAimContext(float alpha) const
{
    AimCameraContext ctx{};
    ctx.playerPos = player_.interpolatedPosition(alpha);
    const glm::vec3 vel = player_.velocity();
    ctx.planarSpeed = glm::length(glm::vec2{vel.x, vel.z});
    ctx.airborne = player_.isAirborne();
    const float surfaceY = surfaceHeight(ctx.playerPos);
    ctx.heightAboveGround = std::max(0.0f, ctx.playerPos.y - surfaceY);

    if (const EnemyEntity* selected = findAliveEnemy(trickshot_.selectedTargetId()))
    {
        ctx.aimPoint = selected->tank.evaluatePose(alpha, rampNear(selected->tank.position())).turretOBB.center;
        ctx.hasTargetFocus = true;
        return ctx;
    }

    if (const EnemyEntity* hovered = findAliveEnemy(hoveredEnemyId_))
    {
        ctx.aimPoint = hovered->tank.evaluatePose(alpha, rampNear(hovered->tank.position())).turretOBB.center;
        ctx.hasTargetFocus = true;
        return ctx;
    }

    ctx.aimPoint = worldAimPoint_;
    ctx.hasTargetFocus = false;
    return ctx;
}

SegmentHit ArenaScene::traceWallAcrossBreech(const TankPose& pose) const
{
    const glm::vec3 start{pose.turretWorld[3]};
    SegmentHit closest{};
    for (const auto& wall : walls_)
    {
        float fraction{};
        glm::vec3 normal{};
        if (Physics::intersectSegmentOBB(start, pose.barrelHingeWorld, wall, fraction, normal)
            && fraction <= closest.fraction)
        {
            closest = {true, fraction, glm::mix(start, pose.barrelHingeWorld, fraction), normal,
                kInvalidEntityId, PartKind::Wall};
        }
    }
    return closest;
}

void ArenaScene::queueShot(const TankEntity& tank, Projectile& projectile, float effectScale)
{
    const TankPose pose = tank.evaluatePose();
    const glm::vec3 direction = glm::normalize(projectile.velocity);
    const SegmentHit breechBlock = traceWallAcrossBreech(pose);
    if (breechBlock.hit)
    {
        projectile.prevPos = projectile.pos = breechBlock.point;
        effects_.push_back({shared::FXKind::Fired, breechBlock.point, direction, effectScale, tank.id()});
        effects_.push_back({shared::FXKind::Impact, breechBlock.point, breechBlock.normal, effectScale, tank.id()});
        return;
    }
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

void ArenaScene::queueZoomPick(const PresentedView& view)
{
    queuedZoomPick_ = TrickshotController::pick(view.windowSize * 0.5f, view, displayedColliders_, player_.id());
}

bool ArenaScene::fixedUpdate(float dt, const TickCommand& cmd, const PresentedView& view)
{
    ++stateRevision_;
    if (pendingRestartNotice_)
    {
        // The scene was already rebuilt by reloadMap; report it once so the caller resets input, time and camera.
        pendingRestartNotice_ = false;
        return true;
    }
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
        const ZoomPick pick = queuedZoomPick_ ? *queuedZoomPick_
            : TrickshotController::pick(pickPosition, view, displayedColliders_, player_.id());
        queuedZoomPick_.reset();
        trickshot_.select(pick);
        const glm::vec3 fromMuzzle = pick.contact.point - player_.evaluatePose().muzzleOrigin;
        const bool usePoint = pick.contact.hit && glm::dot(fromMuzzle, pick.direction) > 0.1f;
        trickshot_.beginZoom(ZoomTriggerSource::RightMouse, usePoint ? fromMuzzle : pick.direction);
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
        const glm::vec3 targetCenter = targetAlive ? trickshot_.selectedAnchor(selectedTarget->tank.evaluatePose()) : glm::vec3{0.0f};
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

    const bool canDrive = playerCanAct && !player_.updateDriveTiltLock();
    const float driveForward = canDrive ? cmd.moveForward : 0.0f;
    const float driveRight = canDrive ? cmd.moveRight : 0.0f;
    playerDriveInput_ = player_.isAirborne()
        ? 0.0f
        : std::clamp(std::sqrt(driveForward * driveForward + driveRight * driveRight), 0.0f, 1.0f);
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
            glm::vec3 jumpDir = aimForwardXZ * driveForward + aimRightXZ * driveRight;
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

    barricade_.step(dt, rampNear(barricade_.pos), driveBounds());

    const float descentSpeed = -player_.velocity().y;
    const bool wasAirborne = player_.isAirborne() && !player_.isInRecoilHop();
    player_.applyDrive(
        driveForward, driveRight, canDrive && cmd.boostActive,
        dt,
        rampNear(player_.position()),
        {},
        driveBounds(),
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
            rampNear(enemy.tank.position()),
            {},
            driveBounds());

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
        const glm::vec3 targetCenter = targetAlive ? trickshot_.selectedAnchor(selectedTarget->tank.evaluatePose()) : glm::vec3{0.0f};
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
    stepDebris(dt);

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

void ArenaScene::gatherCollidersInto(std::vector<TraceCollider>& colliders, bool interpolated, float alpha) const
{
    colliders.clear();
    colliders.reserve(4 + ramps_.size() * 2 + walls_.size() + drums_.size() + (1 + enemies_.size()) * 3);

    colliders.push_back({kInvalidEntityId, PartKind::Terrain, floorBox_});
    for (const auto& ramp : ramps_)
    {
        colliders.push_back({kInvalidEntityId, PartKind::Terrain, ramp.deck});
        colliders.push_back({kInvalidEntityId, PartKind::Terrain, ramp.support});
    }
    colliders.push_back({barricade_.id, PartKind::Prop, barricade_.toOBB(interpolated ? alpha : 1.0f)});

    for (const OBB& wall : walls_)
        colliders.push_back({kInvalidEntityId, PartKind::Wall, wall});
    for (const Drum& drum : drums_)
        if (drum.solid()) colliders.push_back({drum.id, PartKind::Prop, drum.box});

    if (player_.alive())
    {
        const TankPose p = interpolated ? player_.evaluatePose(alpha, rampNear(player_.position())) : player_.evaluatePose();
        colliders.push_back({player_.id(), PartKind::Body, p.bodyOBB});
        colliders.push_back({player_.id(), PartKind::Turret, p.turretOBB});
        colliders.push_back({player_.id(), PartKind::Barrel, p.barrelOBB});
    }

    for (const EnemyEntity& enemy : enemies_)
    {
        if (!enemy.tank.alive())
            continue;

        const TankPose e = interpolated ? enemy.tank.evaluatePose(alpha, rampNear(enemy.tank.position())) : enemy.tank.evaluatePose();
        colliders.push_back({enemy.id, PartKind::Body, e.bodyOBB});
        colliders.push_back({enemy.id, PartKind::Turret, e.turretOBB});
        colliders.push_back({enemy.id, PartKind::Barrel, e.barrelOBB});
    }
}

std::vector<TraceCollider> ArenaScene::gatherColliders(bool interpolated, float alpha) const
{
    std::vector<TraceCollider> colliders{};
    gatherCollidersInto(colliders, interpolated, alpha);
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
    fx::appendDrumExplosionFx(effects_, center, center.y - drum.box.halfExtents.y, drum.id);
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
        if (&tank == &player_)
        {
            // Player gets the exaggerated cartoon launch: even the rim of the blast throws it clear.
            const float punch = 0.55f + 0.45f * strength;
            tank.applyComicLaunch(glm::vec3{away.x, 0.0f, away.y}, 19.0f * punch, 17.0f * punch, 4.6f * punch, 0.9f);
            tank.applyDamage(static_cast<int>(45.0f * strength));
            return;
        }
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

    constexpr std::size_t kMaxDebrisPieces = 48;
    std::uniform_int_distribution<int> countDist(6, 8);
    std::uniform_int_distribution<int> kindDist(0, 9);
    std::uniform_real_distribution<float> angleDist(0.0f, glm::two_pi<float>());
    std::uniform_real_distribution<float> horizDist(4.0f, 9.0f);
    std::uniform_real_distribution<float> upDist(5.0f, 10.0f);
    std::uniform_real_distribution<float> spinDist(-9.0f, 9.0f);
    std::uniform_real_distribution<float> sizeDist(0.35f, 0.70f);
    std::uniform_real_distribution<float> offsetDist(-0.18f, 0.18f);
    std::uniform_real_distribution<float> rotAxisDist(-1.0f, 1.0f);
    const int spawnCount = countDist(rng_);
    for (int i = 0; i < spawnCount; ++i)
    {
        const int pick = kindDist(rng_);
        const shared::BoxModelKind kind = (pick < 4) ? shared::BoxModelKind::DebrisWood
            : (pick < 8 ? shared::BoxModelKind::DebrisMetal : shared::BoxModelKind::DebrisConcrete);
        const glm::vec3 aspect = (kind == shared::BoxModelKind::DebrisWood) ? glm::vec3{1.0f, 0.191f, 0.35f}
            : (kind == shared::BoxModelKind::DebrisConcrete ? glm::vec3{1.0f, 0.706f, 0.824f}
                                                            : glm::vec3{1.0f, 1.0f, 0.153f});
        const float yaw = angleDist(rng_);
        const float horiz = horizDist(rng_);
        glm::vec3 axis{rotAxisDist(rng_), rotAxisDist(rng_), rotAxisDist(rng_)};
        const float axisLen = glm::length(axis);
        axis = (axisLen > 1e-4f) ? (axis / axisLen) : glm::vec3{0.0f, 1.0f, 0.0f};
        const glm::quat initialRot = glm::normalize(glm::angleAxis(angleDist(rng_), axis));
        const glm::vec3 spawnPos = center + glm::vec3{offsetDist(rng_), offsetDist(rng_), offsetDist(rng_)};
        if (debris_.size() >= kMaxDebrisPieces)
            debris_.erase(debris_.begin());
        debris_.push_back({
            spawnPos,
            spawnPos,
            initialRot,
            initialRot,
            glm::vec3{std::cos(yaw) * horiz, upDist(rng_), std::sin(yaw) * horiz},
            glm::vec3{spinDist(rng_), spinDist(rng_), spinDist(rng_)},
            aspect * sizeDist(rng_),
            kind,
            0.0f,
            3.5f});
    }
}

void ArenaScene::stepDebris(float dt)
{
    constexpr float kGravity = 15.5f;
    constexpr float kRestitution = 0.3f;
    for (DebrisPiece& piece : debris_)
    {
        piece.prevPos = piece.pos;
        piece.prevRot = piece.rot;
        piece.age += dt;

        piece.velocity.y -= kGravity * dt;
        piece.pos += piece.velocity * dt;

        const float angSpeed = glm::length(piece.angularVel);
        if (angSpeed > 1e-4f)
        {
            const glm::quat stepRot = glm::angleAxis(angSpeed * dt, piece.angularVel / angSpeed);
            piece.rot = glm::normalize(piece.rot * stepRot);
            piece.angularVel *= std::exp(-0.9f * dt);
        }

        const glm::mat3 axes = glm::mat3_cast(piece.rot);
        const glm::vec3 half = piece.size * 0.5f;
        const float supportHeight =
            std::abs(axes[0].y) * half.x +
            std::abs(axes[1].y) * half.y +
            std::abs(axes[2].y) * half.z;
        const float groundY = surfaceHeight(piece.pos) + supportHeight;
        if (piece.pos.y <= groundY)
        {
            piece.pos.y = groundY;
            if (piece.velocity.y < -1.2f)
            {
                piece.velocity.y = -piece.velocity.y * kRestitution;
                piece.velocity.x *= 0.65f;
                piece.velocity.z *= 0.65f;
                piece.angularVel *= 0.65f;
            }
            else
            {
                piece.velocity.y = 0.0f;
                const float drag = std::exp(-7.5f * dt);
                piece.velocity.x *= drag;
                piece.velocity.z *= drag;
                piece.angularVel *= drag;
            }
        }
    }
    std::erase_if(debris_, [](const DebrisPiece& p) { return p.age >= p.lifetime; });
}

void ArenaScene::resolveArenaContacts()
{
    const glm::vec2 arenaLimit = driveBounds();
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
        barricade_.pos.x = std::clamp(barricade_.pos.x, -arenaLimit.x, arenaLimit.x);
        barricade_.pos.z = std::clamp(barricade_.pos.z, -arenaLimit.y, arenaLimit.y);
        const OBB box = barricade_.toOBB();
        const float extentY = std::abs(box.axes[0].y) * box.halfExtents.x
            + std::abs(box.axes[1].y) * box.halfExtents.y
            + std::abs(box.axes[2].y) * box.halfExtents.z;
        const float floorY = surfaceHeight(box.center);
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
                first.separateContact(halfCorrection, rampNear(first.position()), arenaLimit);
                second.separateContact(-halfCorrection, rampNear(second.position()), arenaLimit);

                // Transfer a blocked share to the other hull, for example after landing on a tank.
                const float required = glm::dot(halfCorrection, contact.normal);
                const float firstMoved = glm::dot(first.position() - firstBefore, contact.normal);
                const float secondMoved = glm::dot(secondBefore - second.position(), contact.normal);
                const float remaining = 2.0f * required - firstMoved - secondMoved;
                if (required > 0.0f && remaining > 0.001f)
                {
                    if (firstMoved < secondMoved)
                        second.separateContact(-contact.normal * remaining, rampNear(second.position()), arenaLimit);
                    else
                        first.separateContact(contact.normal * remaining, rampNear(first.position()), arenaLimit);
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
                first.separateContact(displacement, rampNear(first.position()), arenaLimit);
                separateProp(-displacement * propInverseMass);
            }
        }

        const auto againstFixed = [&](const OBB& obstacle, Drum* drum) {
            for (TankEntity* tank : tanks)
            {
                Physics::ContactResponse contact;
                if (!Physics::computeContactResponse(tank->contactHull(), tank->contactMotion(),
                    obstacle, {}, 0.42f, contact, drum == nullptr))
                    continue;

                if (drum && contact.closingSpeed >= drumImpactSpeed)
                    primeDrum(*drum);
                bounceTank(*tank, contact, 1.0f);
                tank->separateContact(correction(contact), rampNear(tank->position()), arenaLimit);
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

    // A miss changes nothing, so the collider list is rebuilt only after a projectile hits something.
    std::vector<TraceCollider> colliders{};
    bool collidersStale = true;
    for (Projectile& proj : projectiles_)
    {
        if (proj.pendingRemoval)
            continue;

        proj.prevPos = proj.pos;
        const float stepDt = std::min(dt, proj.remainingLife);
        const glm::vec3 nextPos = proj.pos + proj.velocity * stepDt;

        if (collidersStale)
        {
            colliders = gatherColliders(false, 1.0f);
            collidersStale = false;
        }
        const SegmentHit contact = Physics::traceSegment(proj.pos, nextPos, colliders, proj.ownerId);
        if (contact.hit)
            collidersStale = true;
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
                hitEnemy->hitFlashRemaining = 0.22f;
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
    gatherCollidersInto(displayedColliders_, true, alpha);

    PreviewFrame frame{};
    frame.tanks.reserve(1 + enemies_.size());
    frame.boxes.reserve(
        walls_.size() + map_.laneMarks.size() + drums_.size() + ramps_.size() * 3
        + debris_.size() + projectiles_.size() + explosionBursts_.size() * 2
        + (1 + enemies_.size()) * 6 + 4);
    frame.lines.reserve(64 + explosionBursts_.size() * 20);
    frame.shells.reserve(projectiles_.size());
    const auto muzzle = player_.evaluatePose(alpha, rampNear(player_.position()));
    const auto end = muzzle.muzzleOrigin + muzzle.muzzleForward *
        (player_.spec().projectileSpeed * player_.spec().projectileLifetimeSec);
    const auto breechBlock = traceWallAcrossBreech(muzzle);
    const auto aim = breechBlock.hit ? breechBlock
        : Physics::traceSegment(muzzle.barrelHingeWorld, end, displayedColliders_, player_.id());
    frame.hasImpact = aim.hit;
    frame.playerDriveInput = playerDriveInput_;
    frame.impactPoint = aim.hit ? aim.point : end;
    frame.canHitEnemy = aim.hit && findAliveEnemy(aim.entityId);
    frame.aimBlockedByWall = aim.part == PartKind::Wall;
    frame.pickBlockedByWall = trickshot_.pickBlockedByWall();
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
    frame.playerHeight = player_.heightAboveGround(rampNear(player_.position()));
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
    const EnemyEntity* zoomSubject = findAliveEnemy(trickshot_.selectedTargetId());
    frame.hasZoomSubject = zoomSubject != nullptr && frame.zoomAlphaFade > 0.0f;
    frame.zoomTargetPos = frame.hasZoomSubject
        ? trickshot_.selectedAnchor(zoomSubject->tank.evaluatePose(alpha, rampNear(zoomSubject->tank.position()))) : trickshot_.zoomFocusPoint();
    frame.boostRatio = player_.boostBlend();
    frame.chargeProgress = trickshot_.chargeProgress();
    frame.cursorPos = lastCursorPos_;

    for (const OBB& wall : walls_)
    {
        const glm::vec3 tint = wall.halfExtents.y > 3.0f
            ? glm::vec3{0.25f, 0.33f, 0.40f}
            : (wall.halfExtents.y < 1.0f ? glm::vec3{0.66f, 0.42f, 0.16f} : glm::vec3{0.47f, 0.54f, 0.61f});
        frame.boxes.push_back({makeOBBDrawMatrix(wall), tint,
            false, false, false, wall.center, glm::length(wall.halfExtents),
            wall.halfExtents.y > 3.0f ? shared::BoxModelKind::WallFort : shared::BoxModelKind::WallCover});
    }

    const glm::vec3 lanePaint{0.30f, 0.69f, 0.71f};
    for (const auto& position : map_.laneMarks)
    {
        const glm::vec3 ground{position.x, 0.0f, position.z};
        const glm::vec3 mark = ground + glm::vec3{0, surfaceHeight(ground) + 0.03f, 0};
        // Meshy chevron decal (1.6 m wide, points -Z); the renderer falls back to a flat painted box.
        const glm::mat4 markDraw = glm::translate(glm::mat4{1.0f}, mark - glm::vec3{0.0f, 0.0f, 0.4f})
            * glm::scale(glm::mat4{1.0f}, glm::vec3{1.6f, 0.06f, 1.92f});
        frame.boxes.push_back({markDraw, lanePaint, false, false, true, mark, 1.0f,
            shared::BoxModelKind::LaneMarker});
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
            visual.center.y = surfaceHeight(visual.center) + visual.halfExtents.y + 0.24f * remaining * remaining;
            tilt = std::cos(10.0f * t) * 0.28f * remaining * remaining;
        }

        visual.axes *= glm::mat3(glm::rotate(glm::mat4{1.0f}, tilt, glm::vec3{0.0f, 0.0f, 1.0f}));
        frame.boxes.push_back({makeOBBDrawMatrix(visual),
            drum.solid() ? glm::vec3{0.92f, 0.56f, 0.34f} : glm::vec3{0.58f, 0.44f, 0.34f},
            false, false, false, visual.center, glm::length(visual.halfExtents),
            drum.solid() ? shared::BoxModelKind::BarrelIntact : shared::BoxModelKind::BarrelDamaged});
    }
    const OBB barricadeOBB = barricade_.toOBB(alpha);
    frame.boxes.push_back({makeOBBDrawMatrix(floorBox_), glm::vec3{0.22f, 0.25f, 0.29f}, false, false, true, floorBox_.center,
        glm::length(floorBox_.halfExtents), shared::BoxModelKind::FloorTile});
    for (const auto& ramp : ramps_)
    {
        frame.boxes.push_back({makeOBBDrawMatrix(ramp.deck), {0.76f, 0.56f, 0.22f}, false, false, false,
            ramp.deck.center, glm::length(ramp.deck.halfExtents), shared::BoxModelKind::RampPart});
        frame.boxes.push_back({makeOBBDrawMatrix(ramp.support), {0.50f, 0.37f, 0.16f}, false, false, false,
            ramp.support.center, glm::length(ramp.support.halfExtents), shared::BoxModelKind::RampPart});

        // Meshy ramp: rises toward -Z like the deck. Its peak sits ~80% along the model, so the
        // footprint runs a quarter past the launch lip to put the peak on the lip and the back slope behind it.
        const auto& surface = ramp.surface;
        const float run = surface.startZ - surface.endZ;
        const float overhang = run * 0.25f;
        const glm::vec3 rampCenter{(surface.minX + surface.maxX) * 0.5f, surface.topHeight * 0.5f,
            (surface.startZ + surface.endZ - overhang) * 0.5f};
        const glm::mat4 rampDraw = glm::translate(glm::mat4{1.0f}, rampCenter)
            * glm::scale(glm::mat4{1.0f}, glm::vec3{surface.maxX - surface.minX, surface.topHeight, run + overhang});
        frame.boxes.push_back({rampDraw, {0.76f, 0.56f, 0.22f}, false, false, false,
            rampCenter, glm::length(glm::vec3{surface.maxX - surface.minX, surface.topHeight, run + overhang}) * 0.5f,
            shared::BoxModelKind::Ramp});
    }
    frame.boxes.push_back({makeOBBDrawMatrix(barricadeOBB), glm::vec3{0.52f, 0.55f, 0.60f}, false, false, false,
        barricadeOBB.center, glm::length(barricadeOBB.halfExtents), shared::BoxModelKind::Barricade});

    if (debugOverlay_)
    {
        for (const auto& ramp : ramps_)
            frame.boxes.push_back({makeOBBDrawMatrix(ramp.deck), {1.0f, 0.85f, 0.35f}, true, false, false,
                ramp.deck.center, glm::length(ramp.deck.halfExtents)});
        frame.boxes.push_back({makeOBBDrawMatrix(barricadeOBB), glm::vec3{0.85f, 0.88f, 0.92f}, true, false, false, barricadeOBB.center, glm::length(barricadeOBB.halfExtents)});

        const glm::vec2 bounds = mapHalfExtents();
        const glm::vec3 gridColor{0.28f, 0.31f, 0.36f};
        for (float x = -5.0f * std::floor(bounds.x / 5.0f); x <= bounds.x; x += 5.0f)
            frame.lines.push_back({{x, 0.01f, -bounds.y}, {x, 0.01f, bounds.y}, gridColor});
        for (float z = -5.0f * std::floor(bounds.y / 5.0f); z <= bounds.y; z += 5.0f)
            frame.lines.push_back({{-bounds.x, 0.01f, z}, {bounds.x, 0.01f, z}, gridColor});
    }

    appendTankPreview(
        frame,
        player_.evaluatePose(alpha, rampNear(player_.position())),
        glm::vec3{0.24f, 0.62f, 0.36f},
        debugOverlay_,
        true,
        false,
        false,
        glm::vec3{1.0f},
        shared::TankModelKind::SandTank);

    for (const EnemyEntity& enemy : enemies_)
    {
        const shared::TankModelKind enemyModelKind = shared::TankModelKind::SandTank;
        const float hpRatio = (enemy.tank.maxHp() > 0)
            ? static_cast<float>(enemy.tank.hp()) / static_cast<float>(enemy.tank.maxHp())
            : 0.0f;
        const glm::vec3 enemyBoxColor = enemy.tank.alive()
            ? glm::mix(kEnemyHullColor * 0.65f, kEnemyHullColor, hpRatio)
            : glm::vec3{0.32f, 0.32f, 0.34f};
        const glm::vec3 enemyModelTint = enemy.tank.alive()
            ? glm::mix(kEnemyHullColor * 0.65f, kEnemyHullColor, hpRatio)
            : glm::vec3{0.28f, 0.28f, 0.30f};
        const bool isSelected = frame.hasZoomSubject && enemy.id == trickshot_.selectedTargetId();

        const std::size_t firstEnemyBox = frame.boxes.size();
        appendTankPreview(
            frame,
            enemy.tank.evaluatePose(alpha, rampNear(enemy.tank.position())),
            enemyBoxColor,
            debugOverlay_ && enemy.tank.alive(),
            false,
            isSelected,
            isSelected,
            enemyModelTint,
            enemyModelKind);
        const float highlight = std::max(isSelected ? 0.18f : 0.0f, 0.38f * enemy.hitFlashRemaining / 0.22f);
        frame.tanks.back().redOverlayAlpha = highlight;
        frame.tanks.back().modelScale = enemy.heavy ? kHeavyEnemyScale : 1.0f;
        frame.tanks.back().recolorByLuminance = true;
        if (highlight > 0.0f)
        {
            for (std::size_t i = firstEnemyBox; i < frame.boxes.size(); ++i)
                if (frame.boxes[i].tankFallback)
                    frame.boxes[i].color = glm::mix(frame.boxes[i].color, glm::vec3{1.0f, 0.12f, 0.10f}, highlight);
        }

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
        constexpr glm::vec3 burstColor{1.0f, 0.50f, 0.12f};

        const glm::mat4 coreDraw =
            glm::translate(glm::mat4{1.0f}, burst.origin + glm::vec3{0.0f, coreScale * 0.4f, 0.0f}) *
            glm::rotate(glm::mat4{1.0f}, p * 2.4f, glm::vec3{0.0f, 1.0f, 0.0f}) *
            glm::scale(glm::mat4{1.0f}, glm::vec3{coreScale});
        frame.boxes.push_back({coreDraw, burstColor, false, false, true, burst.origin, coreScale,
            shared::BoxModelKind::ExplosionCore});
        // Shock ring mesh grows with the ground circle and flattens as it fades.
        const glm::mat4 ringDraw =
            glm::translate(glm::mat4{1.0f}, burst.origin + glm::vec3{0.0f, 0.06f, 0.0f}) *
            glm::scale(glm::mat4{1.0f}, glm::vec3{radius * 2.0f, 0.35f * (1.0f - p) + 0.05f, radius * 2.0f});
        frame.boxes.push_back({ringDraw, burstColor, false, false, true, burst.origin, radius,
            shared::BoxModelKind::ShockRing});
        appendGroundCircle(frame.lines, burst.origin, radius, burstColor, 20);
    }

    const float t = std::clamp(alpha, 0.0f, 1.0f);
    for (const DebrisPiece& piece : debris_)
    {
        const float remaining = piece.lifetime - piece.age;
        const float shrink = std::clamp(remaining / 0.5f, 0.0f, 1.0f);
        if (shrink <= 0.01f)
            continue;
        const glm::vec3 renderPos = glm::mix(piece.prevPos, piece.pos, t);
        const glm::quat renderRot = glm::normalize(glm::slerp(piece.prevRot, piece.rot, t));
        const glm::vec3 scaledSize = piece.size * shrink;
        const glm::mat4 world =
            glm::translate(glm::mat4{1.0f}, renderPos) *
            glm::mat4_cast(renderRot) *
            glm::scale(glm::mat4{1.0f}, scaledSize);
        const glm::vec3 fallbackColor =
            piece.kind == shared::BoxModelKind::DebrisWood ? glm::vec3{0.58f, 0.38f, 0.22f} :
            piece.kind == shared::BoxModelKind::DebrisConcrete ? glm::vec3{0.62f, 0.60f, 0.57f} :
            glm::vec3{0.40f, 0.44f, 0.48f};
        frame.boxes.push_back({
            world,
            fallbackColor,
            false,
            false,
            true,
            renderPos,
            glm::length(scaledSize) * 0.5f,
            piece.kind});
    }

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

    // Live editor selection: magenta beacon and ground square (visible without the debug overlay).
    glm::vec3 selectedPos{};
    if (editorSelectedId_ != kInvalidEntityId && editorEntityPosition(editorSelectedId_, selectedPos))
    {
        const glm::vec3 color{1.0f, 0.2f, 0.85f};
        const glm::vec3 ground = editorGroundPoint(selectedPos) + glm::vec3{0.0f, 0.03f, 0.0f};
        frame.lines.push_back({ground, ground + glm::vec3{0.0f, 4.0f, 0.0f}, color});
        constexpr float r = 1.6f;
        const glm::vec3 c[4] = {ground + glm::vec3{-r, 0, -r}, ground + glm::vec3{r, 0, -r},
                                ground + glm::vec3{r, 0, r}, ground + glm::vec3{-r, 0, r}};
        for (int i = 0; i < 4; ++i)
            frame.lines.push_back({c[i], c[(i + 1) % 4], color});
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
        // A map may omit drums. Exercise the explosion state independently of its authored layout.
        if (testScene.drums_.empty())
            testScene.drums_.push_back({testScene.nextEntityId_++, OBB{{0.0f, 0.85f, 0.0f}, glm::mat3{1.0f}, {0.62f, 0.85f, 0.62f}}});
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
bool ArenaScene::reloadMap(std::string& message)
{
    MapData next{};
    if (!loadMapFile(next, message))
    {
        message += std::format(", keeping '{}'", map_.source);
        return false;
    }
    map_ = std::move(next);
    reset(matchOutcome_ == shared::MatchOutcome::Title ? shared::MatchOutcome::Title : shared::MatchOutcome::Playing);
    pendingRestartNotice_ = true;
    return true;
}

glm::vec3 ArenaScene::editorGroundPoint(const glm::vec3& pos) const
{
    const glm::vec2 limit = driveBounds();
    glm::vec3 p{std::clamp(pos.x, -limit.x, limit.x), 0.0f, std::clamp(pos.z, -limit.y, limit.y)};
    p.y = surfaceHeight(p);
    return p;
}

bool ArenaScene::editorEntityPosition(EntityId id, glm::vec3& out) const
{
    if (id == player_.id())
    {
        out = player_.position();
        return true;
    }
    for (const EnemyEntity& enemy : enemies_)
        if (enemy.id == id)
        {
            out = enemy.tank.position();
            return true;
        }
    for (const Drum& drum : drums_)
        if (drum.id == id)
        {
            out = drum.box.center;
            return true;
        }
    if (id == barricade_.id)
    {
        out = barricade_.pos;
        return true;
    }
    return false;
}

bool ArenaScene::editorSelect(EntityId id, std::string& message)
{
    glm::vec3 unused{};
    if (id != kInvalidEntityId && !editorEntityPosition(id, unused))
    {
        message = std::format("select_entity: unknown id {}", id);
        return false;
    }
    editorSelectedId_ = id;
    message = std::format("selected {}", id);
    return true;
}

bool ArenaScene::editorMove(EntityId id, const glm::vec3& pos, std::string& message)
{
    const glm::vec3 ground = editorGroundPoint(pos);
    bool moved = false;
    if (id == player_.id())
    {
        player_.teleport(ground);
        moved = true;
    }
    for (EnemyEntity& enemy : enemies_)
        if (!moved && enemy.id == id)
        {
            enemy.tank.teleport(ground);
            moved = true;
        }
    for (Drum& drum : drums_)
        if (!moved && drum.id == id)
        {
            drum.box.center = ground + glm::vec3{0.0f, drum.box.halfExtents.y, 0.0f};
            moved = true;
        }
    if (!moved && id == barricade_.id)
    {
        barricade_.reset(barricade_.id, ground + glm::vec3{0.0f, barricade_.halfExtents.y, 0.0f}, barricade_.halfExtents);
        moved = true;
    }
    if (!moved)
    {
        message = std::format("move_entity: unknown id {}", id);
        return false;
    }
    ++stateRevision_;
    message = std::format("moved {} to ({:.2f}, {:.2f}, {:.2f})", id, ground.x, ground.y, ground.z);
    return true;
}

bool ArenaScene::editorSpawn(std::string_view kind, const glm::vec3& pos, EntityId& outId, std::string& message)
{
    const glm::vec3 ground = editorGroundPoint(pos);
    if (kind == "enemy")
    {
        // A small square patrol around the spawn point keeps the patrol branch meaningful.
        std::vector<glm::vec3> patrol{
            ground + glm::vec3{3.0f, 0.0f, 0.0f}, ground + glm::vec3{0.0f, 0.0f, 3.0f},
            ground + glm::vec3{-3.0f, 0.0f, 0.0f}, ground + glm::vec3{0.0f, 0.0f, -3.0f}};
        for (glm::vec3& wp : patrol)
            wp = editorGroundPoint(wp);
        const glm::vec3 toPlayer = player_.position() - ground;
        const float yaw = std::atan2(-toPlayer.x, -toPlayer.z);
        const bool isHeavy = (enemies_.size() % 2 == 1);
        outId = spawnEnemy(isHeavy ? makeArenaHeavyEnemySpec() : makeArenaEnemySpec(),
            ground, yaw, std::move(patrol), isHeavy);
    }
    else if (kind == "drum")
    {
        outId = nextEntityId_++;
        drums_.push_back({outId, {ground + glm::vec3{0.0f, kDrumHalfExtents.y, 0.0f}, glm::mat3{1.0f}, kDrumHalfExtents}});
    }
    else
    {
        message = std::format("spawn_entity: unsupported kind '{}' (enemy | drum)", kind);
        return false;
    }
    ++stateRevision_;
    editorSelectedId_ = outId;
    message = std::format("spawned {} id {}", kind, outId);
    return true;
}

bool ArenaScene::editorRemove(EntityId id, std::string& message)
{
    if (id == player_.id() || id == barricade_.id)
    {
        message = std::format("remove_entity: id {} cannot be removed (player / barricade)", id);
        return false;
    }
    const auto enemyIt = std::find_if(enemies_.begin(), enemies_.end(), [id](const EnemyEntity& e) { return e.id == id; });
    const auto drumIt = std::find_if(drums_.begin(), drums_.end(), [id](const Drum& d) { return d.id == id; });
    if (enemyIt != enemies_.end())
    {
        if (trickshot_.selectedTargetId() == id)
        {
            trickshot_.endZoom("Editor Remove", player_.isAirborne());
            trickshot_.setSelectedTargetForTest(kInvalidEntityId); // only public way to clear the lock-on
        }
        if (hoveredEnemyId_ == id)
            hoveredEnemyId_ = kInvalidEntityId;
        queuedZoomPick_.reset();
        enemies_.erase(enemyIt);
    }
    else if (drumIt != drums_.end())
        drums_.erase(drumIt);
    else
    {
        message = std::format("remove_entity: unknown id {}", id);
        return false;
    }
    if (editorSelectedId_ == id)
        editorSelectedId_ = kInvalidEntityId;
    ++stateRevision_;
    displayedColliders_ = gatherColliders(false, 0.0f);
    message = std::format("removed {}", id);
    return true;
}

std::vector<ArenaScene::EditorPropInfo> ArenaScene::editorProps() const
{
    std::vector<EditorPropInfo> props;
    props.reserve(drums_.size() + 1);
    for (const Drum& drum : drums_)
    {
        const char* state = drum.phase == DrumPhase::Intact ? "ground"
            : drum.phase == DrumPhase::Primed ? "primed" : "dead";
        props.push_back({drum.id, "drum", drum.box.center, drum.solid(), state});
    }
    props.push_back({barricade_.id, "barricade", barricade_.pos, true, "ground"});
    return props;
}

} // namespace game
