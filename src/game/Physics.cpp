#include "game/Physics.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace game::Physics
{
namespace
{
glm::vec3 localInverseInertia(const OBB& body, float inverseMass)
{
    const glm::vec3 h = body.halfExtents * body.halfExtents;
    return glm::vec3{7.5f * inverseMass}
        / glm::max(glm::vec3{h.y + h.z, h.x + h.z, h.x + h.y}, glm::vec3{0.001f});
}

// World-axis half size of the box's bounding AABB.
glm::vec3 worldHalfExtents(const OBB& box)
{
    glm::vec3 r{0.0f};
    for (int i = 0; i < 3; ++i)
        r += box.halfExtents[i] * glm::abs(box.axes[i]);
    return r;
}
} // namespace

bool contactOBB(const OBB& a, const OBB& b, glm::vec3& normal, float& depth)
{
    // Broad phase: world X/Y/Z are valid separating axes, so a gap here is a definite miss
    // and skips the 15-axis SAT below for far-apart pairs.
    const glm::vec3 gap = glm::abs(a.center - b.center) - (worldHalfExtents(a) + worldHalfExtents(b));
    if (gap.x >= 0.0f || gap.y >= 0.0f || gap.z >= 0.0f)
        return false;
    depth = std::numeric_limits<float>::max();
    const glm::vec3 offset = a.center - b.center;
    auto overlaps = [&](glm::vec3 axis) {
        const float length = glm::length(axis);
        if (length < 1e-5f)
            return true;
        axis /= length;
        float radius = 0.0f;
        for (int i = 0; i < 3; ++i)
            radius += a.halfExtents[i] * std::abs(glm::dot(a.axes[i], axis)) +
                      b.halfExtents[i] * std::abs(glm::dot(b.axes[i], axis));
        const float distance = glm::dot(offset, axis);
        const float penetration = radius - std::abs(distance);
        if (penetration <= 0.0f)
            return false;
        if (penetration < depth)
        {
            depth = penetration;
            normal = distance < 0.0f ? -axis : axis;
        }
        return true;
    };
    for (int i = 0; i < 3; ++i)
    {
        if (!overlaps(a.axes[i]) || !overlaps(b.axes[i]))
            return false;
        for (int j = 0; j < 3; ++j)
            if (!overlaps(glm::cross(a.axes[i], b.axes[j])))
                return false;
    }
    return true;
}

void applyImpulseAt(const OBB& body, float mass, const glm::vec3& point, const glm::vec3& impulse,
    glm::vec3& worldVelocity, glm::vec3& localAngularVelocity)
{
    if (mass <= 0.0f)
        return;
    const float inverseMass = 1.0f / mass;
    worldVelocity += impulse * inverseMass;
    localAngularVelocity += (glm::transpose(body.axes) * glm::cross(point - body.center, impulse))
        * localInverseInertia(body, inverseMass);
    const float speed = glm::length(worldVelocity);
    const float spin = glm::length(localAngularVelocity);
    if (speed > 38.0f) worldVelocity *= 38.0f / speed;
    if (spin > 26.0f) localAngularVelocity *= 26.0f / spin;
}

bool computeContactResponse(const OBB& first, const ContactMotion& firstMotion,
    const OBB& second, const ContactMotion& secondMotion, float restitution, ContactResponse& response,
    bool verticalWall)
{
    const float inverseMassSum = firstMotion.inverseMass + secondMotion.inverseMass;
    if (inverseMassSum <= 0.0f || !contactOBB(first, second, response.normal, response.depth))
        return false;

    if (verticalWall && std::abs(response.normal.y) < 0.70710678f) // cos(45 degrees)
    {
        response.normal.y = 0.0f;
        const float planarLength = glm::length(response.normal);
        response.normal /= planarLength;
        response.depth /= planarLength;
    }

    const auto nearestPoint = [](const OBB& box, const glm::vec3& point) {
        glm::vec3 result = box.center;
        const glm::vec3 offset = point - box.center;
        for (int axis = 0; axis < 3; ++axis)
        {
            const float distance = glm::dot(offset, box.axes[axis]);
            result += box.axes[axis] * std::clamp(distance, -box.halfExtents[axis], box.halfExtents[axis]);
        }
        return result;
    };

    response.point = (nearestPoint(first, second.center) + nearestPoint(second, first.center)) * 0.5f;
    const glm::vec3 armA = response.point - first.center;
    const glm::vec3 armB = response.point - second.center;
    const glm::vec3 velocityA = firstMotion.velocity + glm::cross(firstMotion.worldAngularVelocity, armA);
    const glm::vec3 velocityB = secondMotion.velocity + glm::cross(secondMotion.worldAngularVelocity, armB);
    response.closingSpeed = std::max(0.0f, -glm::dot(velocityA - velocityB, response.normal));
    response.applyTorque = response.closingSpeed >= 3.0f;
    const float bounce = response.closingSpeed >= 1.5f ? restitution : 0.0f;

    float inverseEffectiveMass = inverseMassSum;
    if (response.applyTorque)
    {
        const glm::vec3 torqueA = glm::transpose(first.axes) * glm::cross(armA, response.normal);
        const glm::vec3 torqueB = glm::transpose(second.axes) * glm::cross(armB, response.normal);
        inverseEffectiveMass += glm::dot(torqueA, torqueA * localInverseInertia(first, firstMotion.inverseMass))
            + glm::dot(torqueB, torqueB * localInverseInertia(second, secondMotion.inverseMass));
    }
    response.impulse = response.normal * ((1.0f + bounce) * response.closingSpeed / inverseEffectiveMass);
    return true;
}

void resolveSolidContacts(OBB moving, glm::vec3& position, glm::vec3& velocity,
    std::span<const OBB> obstacles, float restitution)
{
    for (int pass = 0; pass < 2; ++pass)
    {
        for (const OBB& obstacle : obstacles)
        {
            glm::vec3 normal{};
            float depth{};
            if (!contactOBB(moving, obstacle, normal, depth))
                continue;

            const glm::vec3 correction = normal * depth;
            moving.center += correction;
            position += correction;
            const float incomingSpeed = glm::dot(velocity, normal);
            if (incomingSpeed < 0.0f)
                velocity -= (1.0f + restitution) * incomingSpeed * normal;
        }
    }
}

bool intersectSegmentOBB(
    const glm::vec3& start,
    const glm::vec3& end,
    const OBB& obb,
    float& outFraction,
    glm::vec3& outNormal)
{
    constexpr float kParallelEps = 1e-8f;

    const glm::vec3 delta = end - start;
    const glm::vec3 relStart = start - obb.center;

    float tMin = -std::numeric_limits<float>::infinity();
    float tMax = std::numeric_limits<float>::infinity();
    glm::vec3 enterNormal{0.0f, 1.0f, 0.0f};
    bool hasEnterAxis = false;

    for (int axisIdx = 0; axisIdx < 3; ++axisIdx)
    {
        const glm::vec3 axis = obb.axes[axisIdx];
        const float s0 = glm::dot(relStart, axis);
        const float sd = glm::dot(delta, axis);
        const float extent = obb.halfExtents[axisIdx];

        if (std::abs(sd) < kParallelEps)
        {
            if (std::abs(s0) > extent)
                return false;
            continue;
        }

        float t1 = (-extent - s0) / sd;
        float t2 = (extent - s0) / sd;
        glm::vec3 candidateNormal = (sd > 0.0f) ? -axis : axis;

        if (t1 > t2)
            std::swap(t1, t2);

        if (t1 > tMin)
        {
            tMin = t1;
            enterNormal = candidateNormal;
            hasEnterAxis = true;
        }
        tMax = std::min(tMax, t2);

        if (tMin > tMax)
            return false;
    }

    if (tMax < 0.0f || tMin > 1.0f)
        return false;

    if (tMin >= 0.0f)
    {
        outFraction = tMin;
        outNormal = hasEnterAxis ? enterNormal : glm::vec3{0.0f, 1.0f, 0.0f};
    }
    else
    {
        outFraction = 0.0f;
        const float lenSq = glm::dot(delta, delta);
        outNormal = (lenSq > kParallelEps) ? -glm::normalize(delta) : glm::vec3{0.0f, 1.0f, 0.0f};
    }
    return true;
}

SegmentHit traceSegment(
    const glm::vec3& start,
    const glm::vec3& end,
    std::span<const TraceCollider> colliders,
    EntityId ignoreOwnerId)
{
    SegmentHit best{};
    best.fraction = std::numeric_limits<float>::infinity();
    const glm::vec3 segMin = glm::min(start, end);
    const glm::vec3 segMax = glm::max(start, end);

    for (const TraceCollider& collider : colliders)
    {
        if (ignoreOwnerId != kInvalidEntityId && collider.ownerId == ignoreOwnerId)
            continue;
        // Broad phase: skip boxes whose world AABB misses the segment's AABB.
        const glm::vec3 boxHalf = worldHalfExtents(collider.box);
        if (glm::any(glm::lessThan(collider.box.center + boxHalf, segMin))
            || glm::any(glm::greaterThan(collider.box.center - boxHalf, segMax)))
            continue;

        float fraction = 1.0f;
        glm::vec3 normal{0.0f, 1.0f, 0.0f};
        if (!intersectSegmentOBB(start, end, collider.box, fraction, normal))
            continue;

        const bool nearTie = best.hit && std::abs(fraction - best.fraction) <= 1e-5f;
        if (nearTie && best.part == PartKind::Wall && collider.part != PartKind::Wall)
            continue;
        if (fraction < best.fraction || (nearTie && collider.part == PartKind::Wall))
        {
            best.hit = true;
            best.fraction = fraction;
            best.point = glm::mix(start, end, fraction);
            best.normal = normal;
            best.entityId = collider.ownerId;
            best.part = collider.part;
        }
    }

    if (!best.hit)
        best.fraction = 1.0f;

    return best;
}
} // namespace game::Physics
