#pragma once
// Live-tunable gameplay values. Defaults match the committed tuning; the live editor overrides them at runtime.
#include <algorithm>
#include <array>

namespace game
{
// Optional time-easing spline sent by the live editor (tuning.json "curves"). Keys are (u, y) with u in [0, 1];
// the first key is pinned to (0, 0) and the last to (1, 1). Evaluated as a cubic Hermite spline with
// Catmull-Rom tangents, or Fritsch-Carlson style limited tangents (`monotone`) that never overshoot.
// The editor (tools/editor) includes this header and uses the same evaluate() for its preview.
struct EaseSpline
{
    static constexpr int kMaxPoints = 16;
    std::array<float, kMaxPoints> xs{};
    std::array<float, kMaxPoints> ys{};
    int count{0};         // fewer than 2 keys: inactive, callers use their built-in curve
    bool monotone{false};

    bool active() const { return count >= 2; }
    void clear() { count = 0; }

    float evaluate(float u) const
    {
        if (!active())
            return u;
        u = std::clamp(u, 0.0f, 1.0f);
        if (u <= xs[0])
            return ys[0];
        if (u >= xs[count - 1])
            return ys[count - 1];
        int k = 0;
        while (k + 2 < count && u >= xs[k + 1])
            ++k;
        const float h = std::max(xs[k + 1] - xs[k], 1e-6f);
        const float t = (u - xs[k]) / h;
        const float m0 = tangent(k);
        const float m1 = tangent(k + 1);
        const float t2 = t * t;
        const float t3 = t2 * t;
        return (2.0f * t3 - 3.0f * t2 + 1.0f) * ys[k] + (t3 - 2.0f * t2 + t) * h * m0
            + (-2.0f * t3 + 3.0f * t2) * ys[k + 1] + (t3 - t2) * h * m1;
    }

private:
    float secant(int i) const { return (ys[i + 1] - ys[i]) / std::max(xs[i + 1] - xs[i], 1e-6f); }
    float tangent(int i) const
    {
        if (i == 0)
            return secant(0);
        if (i == count - 1)
            return secant(count - 2);
        const float d0 = secant(i - 1);
        const float d1 = secant(i);
        if (!monotone)
            return (ys[i + 1] - ys[i - 1]) / std::max(xs[i + 1] - xs[i - 1], 1e-6f);
        if (d0 * d1 <= 0.0f)
            return 0.0f;
        return 2.0f / (1.0f / d0 + 1.0f / d1); // harmonic mean keeps each span monotone
    }
};

// Returns the editor spline value when one is active, otherwise `fallback` (the built-in curve).
inline float easeOr(const EaseSpline& spline, float u, float fallback)
{
    return spline.active() ? spline.evaluate(u) : fallback;
}

struct LiveTuning
{
    struct Camera
    {
        float radius{12.0f};          // orbit radius when stopped
        float radiusSpread{1.0f};     // extra radius at full planar speed
        float pivotHeight{2.4f};
        float maxEyeHeight{7.2f};     // keep the default eye below the 8 m outer wall
        float sideOffset{0.6f};
        float angleFollowRate{8.0f};  // 1-exp(-k dt) toward the aim yaw/pitch
        float yawRateDeg{240.0f};
        float pitchRateDeg{120.0f};
        float airBlendRate{2.5f};
        float armReturnRate{2.2f};    // arm recovery after an obstacle clears (wide view)
        float zoomArmReturnRate{6.0f};
    } camera;

    struct Flip
    {
        float alignDuration{0.80f};   // R hull alignment
        float settleDuration{0.85f};  // landing recovery
        float maxSpin{6.0f};          // rad/s budget for free and corrective rotation
        float lockUpY{0.35f};         // drive input locks at or below this hull up.y
        float unlockUpY{0.70f};
        float descentRate{3.0f};      // in-air upright correction 1-exp(-k a dt)
        float descentDamping{4.0f};
        float descentMaxRate{2.5f};   // rad/s
        EaseSpline alignEase;         // optional editor spline for the R alignment progress (flip.align)
        EaseSpline settleEase;        // optional editor spline for the landing recovery progress (flip.settle)
    } flip;

    struct Motion
    {
        float boostInRate{11.0f};
        float boostOutRate{5.0f};
        float pitchRate{7.0f};
        float hullFollowRate{8.0f};
    } motion;

    struct Sim
    {
        float editorTimeScale{1.0f};  // multiplied into the frame delta
    } sim;
};

inline LiveTuning& liveTuning()
{
    static LiveTuning tuning;
    return tuning;
}
} // namespace game
