#pragma once

#include "shared/RenderBridge.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <span>

namespace game
{
using EntityId = std::uint32_t;
inline constexpr EntityId kInvalidEntityId = 0;

enum class PartKind : std::uint8_t
{
    None = 0,
    Terrain,
    Prop,
    Body,
    Turret,
    Barrel,
    Wall,
};

using shared::OBB;

struct TraceCollider
{
    EntityId ownerId{kInvalidEntityId};
    PartKind part{PartKind::None};
    OBB box{};
};

struct SegmentHit
{
    bool hit{false};
    float fraction{1.0f};
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    EntityId entityId{kInvalidEntityId};
    PartKind part{PartKind::None};
};

namespace Physics
{
// Normal points from the obstacle toward the moving box.
bool contactOBB(const OBB& moving, const OBB& obstacle, glm::vec3& normal, float& depth);
struct ContactMotion
{
    glm::vec3 velocity{0.0f};
    glm::vec3 worldAngularVelocity{0.0f};
    float inverseMass{0.0f};
};

struct ContactResponse
{
    glm::vec3 normal{0.0f};
    glm::vec3 point{0.0f};
    glm::vec3 impulse{0.0f};
    float depth{0.0f};
    float closingSpeed{0.0f};
    bool applyTorque{false};
};

// Normal and impulse point toward the first body. The second body receives the negated impulse.
bool computeContactResponse(const OBB& first, const ContactMotion& firstMotion,
    const OBB& second, const ContactMotion& secondMotion, float restitution, ContactResponse& response,
    bool verticalWall = false);
void resolveSolidContacts(OBB moving, glm::vec3& position, glm::vec3& velocity,
    std::span<const OBB> obstacles, float restitution);
void applyImpulseAt(const OBB& body, float mass, const glm::vec3& point, const glm::vec3& impulse,
    glm::vec3& worldVelocity, glm::vec3& localAngularVelocity);

bool intersectSegmentOBB(
    const glm::vec3& start,
    const glm::vec3& end,
    const OBB& obb,
    float& outFraction,
    glm::vec3& outNormal);

SegmentHit traceSegment(
    const glm::vec3& start,
    const glm::vec3& end,
    std::span<const TraceCollider> colliders,
    EntityId ignoreOwnerId = kInvalidEntityId);
} // namespace Physics
} // namespace game
