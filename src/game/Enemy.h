#pragma once

#include "game/Physics.h"
#include "game/TankEntity.h"
#include "shared/RenderBridge.h"

#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace game
{
inline constexpr glm::vec3 kEnemyHullColor{0.78f, 0.16f, 0.12f};
inline constexpr float kHeavyEnemyScale = 1.35f;

enum class EnemyType : std::uint8_t
{
    Red = 0,
    Heavy,
    Hover,
};

const char* enemyTypeName(EnemyType type);
std::optional<EnemyType> parseEnemyType(std::string_view text);
EnemyType defaultEnemyTypeForIndex(std::size_t index);

TankSpec makeArenaEnemySpec();
TankSpec makeArenaHeavyEnemySpec();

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

struct EnemyAiProfile
{
    float strafeRateScale{1.0f};
    float strafeAmpScale{1.0f};
    float rangeScale{1.0f};
    float obstacleProbeHeight{0.75f};
};

class Enemy
{
public:
    virtual ~Enemy() = default;

    virtual EnemyType type() const = 0;
    virtual const char* typeName() const = 0;
    virtual TankSpec spec() const = 0;
    virtual shared::TankModelKind modelKind() const = 0;
    virtual glm::vec3 baseColor() const = 0;
    virtual glm::vec3 modelTint(bool alive, float hpRatio) const = 0;
    virtual float modelScale() const { return 1.0f; }
    virtual EnemyAiProfile aiProfile() const { return {}; }

    void init(
        EntityId enemyId,
        const glm::vec3& groundPos,
        float bodyYawRad,
        std::vector<glm::vec3> waypoints,
        float initialStrafePhase);
    EnemyBrainCommand tickBrain(float dt, const EnemyBrainContext& ctx);

    EntityId id{kInvalidEntityId};
    TankEntity tank{};
    std::vector<glm::vec3> patrolWaypoints{};
    std::size_t patrolIndex{0};
    glm::vec3 lastKnownPlayerPos{0.0f};
    float memoryRemainingSec{0.0f};
    float recoveryHoldSec{0.0f};
    float strafePhase{0.0f};
    float hitFlashRemaining{0.0f};
    // Seconds since this enemy died (-1 while alive). The wreck stays under its smoke for a moment.
    float deathElapsed{-1.0f};
    bool hasLastKnownPlayerPos{false};
    EnemyAiMode lastMode{EnemyAiMode::Patrol};
    std::string lastNodePath{}; // BT path of the action that produced the last command
};

class RedTankEnemy final : public Enemy
{
public:
    EnemyType type() const override { return EnemyType::Red; }
    const char* typeName() const override { return "red"; }
    TankSpec spec() const override { return makeArenaEnemySpec(); }
    shared::TankModelKind modelKind() const override { return shared::TankModelKind::SandTank; }
    glm::vec3 baseColor() const override { return kEnemyHullColor; }
    glm::vec3 modelTint(bool alive, float hpRatio) const override;
};

class HeavyTankEnemy final : public Enemy
{
public:
    EnemyType type() const override { return EnemyType::Heavy; }
    const char* typeName() const override { return "heavy"; }
    TankSpec spec() const override { return makeArenaHeavyEnemySpec(); }
    shared::TankModelKind modelKind() const override { return shared::TankModelKind::SandTank; }
    glm::vec3 baseColor() const override { return kEnemyHullColor * 0.86f; }
    glm::vec3 modelTint(bool alive, float hpRatio) const override;
    float modelScale() const override { return kHeavyEnemyScale; }
    EnemyAiProfile aiProfile() const override;
};

class HoverEnemy final : public Enemy
{
public:
    EnemyType type() const override { return EnemyType::Hover; }
    const char* typeName() const override { return "hover"; }
    TankSpec spec() const override;
    shared::TankModelKind modelKind() const override { return shared::TankModelKind::HoverEnemy; }
    glm::vec3 baseColor() const override { return glm::vec3{0.82f, 0.28f, 0.22f}; }
    glm::vec3 modelTint(bool alive, float hpRatio) const override;
    EnemyAiProfile aiProfile() const override;
};

std::unique_ptr<Enemy> createEnemy(EnemyType type);
} // namespace game
