#pragma once
// Live-tunable gameplay values. Defaults match the committed tuning; the live editor overrides them at runtime.
namespace game
{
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
