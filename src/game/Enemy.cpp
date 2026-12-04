#include "game/Enemy.h"
#include "game/EnemyBt.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace game
{
const char* enemyTypeName(EnemyType type)
{
    switch (type)
    {
    case EnemyType::Red: return "red";
    case EnemyType::Heavy: return "heavy";
    case EnemyType::Hover: return "hover";
    }
    return "red";
}

std::optional<EnemyType> parseEnemyType(std::string_view text)
{
    if (text.empty())
        return std::nullopt;
    std::string lower;
    lower.reserve(text.size());
    for (unsigned char c : text)
        lower.push_back(static_cast<char>(std::tolower(c)));
    if (lower == "red")
        return EnemyType::Red;
    if (lower == "heavy")
        return EnemyType::Heavy;
    if (lower == "hover")
        return EnemyType::Hover;
    return std::nullopt;
}

EnemyType defaultEnemyTypeForIndex(std::size_t index)
{
    switch (index % 3)
    {
    case 0: return EnemyType::Red;
    case 1: return EnemyType::Heavy;
    default: return EnemyType::Hover;
    }
}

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

void Enemy::init(
    EntityId enemyId,
    const glm::vec3& groundPos,
    float bodyYawRad,
    std::vector<glm::vec3> waypoints,
    float initialStrafePhase)
{
    id = enemyId;
    tank.reset(enemyId, groundPos, bodyYawRad, spec());
    patrolWaypoints = std::move(waypoints);
    if (patrolWaypoints.empty())
    {
        // Default beat when the map gives no route: a small loop ahead of the spawn, repeated forever.
        const glm::vec3 fwd{-std::sin(bodyYawRad), 0.0f, -std::cos(bodyYawRad)};
        const glm::vec3 right{-fwd.z, 0.0f, fwd.x};
        constexpr float kLoopHalf = 5.0f;
        const glm::vec3 center = glm::vec3{groundPos.x, 0.0f, groundPos.z} + fwd * kLoopHalf;
        patrolWaypoints = {center - fwd * kLoopHalf - right * kLoopHalf, center + fwd * kLoopHalf - right * kLoopHalf,
            center + fwd * kLoopHalf + right * kLoopHalf, center - fwd * kLoopHalf + right * kLoopHalf};
    }
    patrolIndex = 0;
    lastKnownPlayerPos = glm::vec3{0.0f};
    memoryRemainingSec = 0.0f;
    recoveryHoldSec = 0.0f;
    strafePhase = initialStrafePhase;
    hitFlashRemaining = 0.0f;
    hasLastKnownPlayerPos = false;
    lastMode = EnemyAiMode::Patrol;
    lastNodePath.clear();
}

EnemyBrainCommand Enemy::tickBrain(float dt, const EnemyBrainContext& ctx)
{
    EnemyBrainCommand out{};
    const TankPose pose = tank.evaluatePose();
    out.aimTarget = pose.muzzleOrigin + pose.muzzleForward * 12.0f;
    if (!tank.alive())
        return out;

    const EnemyAiProfile profile = aiProfile();
    const bt::Tree& tree = bt::enemyTree();
    strafePhase += dt * tree.globals.strafeRate * profile.strafeRateScale;
    if (memoryRemainingSec > 0.0f)
        memoryRemainingSec = std::max(0.0f, memoryRemainingSec - dt);
    // Getting shot alerts the enemy: it learns where the player is even without seeing it.
    if (ctx.playerAlive && hitFlashRemaining > 0.15f)
    {
        lastKnownPlayerPos = ctx.playerPos;
        hasLastKnownPlayerPos = true;
        memoryRemainingSec = std::max(memoryRemainingSec, 4.0f);
    }
    const bool alerted = hasLastKnownPlayerPos && memoryRemainingSec > 0.0f;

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

        const glm::vec3 probeStart = tank.position() + glm::vec3{0.0f, profile.obstacleProbeHeight, 0.0f};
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
            // Vision: range + view cone around the turret (eye) direction + line of sight (walls block).
            // Once alerted the cone opens to `alert_fov_deg` so a strafing player is not lost at once.
            if (!ctx.playerAlive)
                return false;
            const glm::vec3 toPlayer{ctx.playerPos.x - tank.position().x, 0.0f, ctx.playerPos.z - tank.position().z};
            const float distance = glm::length(toPlayer);
            const float range = n.param("range", 30.0f) * (alerted ? n.param("alert_range_scale", 1.35f) : 1.0f);
            if (distance > range)
                return false;
            if (distance > n.param("near_sense", 3.5f))
            {
                glm::vec3 eyeFwd{pose.muzzleForward.x, 0.0f, pose.muzzleForward.z};
                const float eyeLen = glm::length(eyeFwd);
                eyeFwd = eyeLen > 1e-4f ? eyeFwd / eyeLen : tank.interpolatedForwardXZ(1.0f);
                const float fovDeg = alerted ? n.param("alert_fov_deg", 200.0f) : n.param("fov_deg", 90.0f);
                const float cosHalf = std::cos(glm::radians(std::clamp(fovDeg, 1.0f, 360.0f) * 0.5f));
                if (glm::dot(eyeFwd, toPlayer / distance) < cosHalf)
                    return false;
            }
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
            // Only an alerted enemy knows where the player is (no wall-hack via the drum shot).
            if (!ctx.playerAlive || !alerted)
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
            const float farDist = n.param("far", 26.0f) * profile.rangeScale;
            const float nearDist = n.param("near", 14.0f) * profile.rangeScale;
            const float radialDrive = (distToPlayer > farDist) ? n.param("approach", 0.85f)
                : (distToPlayer < nearDist ? n.param("retreat", -0.65f) : 0.0f);
            const float strafeDrive = std::sin(strafePhase) * n.param("strafe", 0.65f) * profile.strafeAmpScale;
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
                // Smoothed (spline) paths are densely sampled, so skip every waypoint already inside the
                // arrival radius; the target then stays ahead on the curve instead of stalling per sample.
                const float arriveDist = n.param("arrive_dist", 2.0f);
                for (std::size_t skipped = 0; glm::length(toWpXZ) < arriveDist && patrolWaypoints.size() > 1
                     && skipped < patrolWaypoints.size(); ++skipped)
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

// A non-white tint on a SandTank hull is drawn as luminance x tint (tmpBoxing), i.e. the player's hull painted red.
glm::vec3 RedTankEnemy::modelTint(bool alive, float hpRatio) const
{
    return alive ? glm::mix(baseColor() * 0.72f, baseColor(), hpRatio) : glm::vec3{0.30f, 0.30f, 0.32f};
}

glm::vec3 HeavyTankEnemy::modelTint(bool alive, float hpRatio) const
{
    return alive ? glm::mix(baseColor() * 0.72f, baseColor(), hpRatio) : glm::vec3{0.30f, 0.30f, 0.32f};
}

EnemyAiProfile HeavyTankEnemy::aiProfile() const
{
    return EnemyAiProfile{0.72f, 0.65f, 0.85f, 1.00f};
}

TankSpec HoverEnemy::spec() const
{
    TankSpec s = makeHoverEnemySpec();
    s.moveSpeed = 6.8f;
    return s;
}

glm::vec3 HoverEnemy::modelTint(bool alive, float /*hpRatio*/) const
{
    return alive ? glm::vec3{1.0f} : glm::vec3{0.32f, 0.32f, 0.34f};
}

EnemyAiProfile HoverEnemy::aiProfile() const
{
    return EnemyAiProfile{1.35f, 1.25f, 1.15f, 1.85f};
}

std::unique_ptr<Enemy> createEnemy(EnemyType type)
{
    switch (type)
    {
    case EnemyType::Red:
        return std::make_unique<RedTankEnemy>();
    case EnemyType::Heavy:
        return std::make_unique<HeavyTankEnemy>();
    case EnemyType::Hover:
        return std::make_unique<HoverEnemy>();
    }
    return std::make_unique<RedTankEnemy>();
}
} // namespace game
