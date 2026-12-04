#pragma once

#include "game/ArenaScene.h"

#include <glm/glm.hpp>
#include <deque>
#include <memory>

class Model;
class Shader;

namespace render
{
class PropModels;
class PropDebris;
}

namespace tmpBoxing
{
class SandTankModel;

// Jump motion blur for the player tank (temporal supersampling: past poses drawn as faint copies).
// Starts on the player's Takeoff FX event and ends after landing. Tweak freely; applies next frame.
struct JumpBlurSettings
{
    bool enabled{true};
    int samples{7};                 // Faint copies per frame (more = smoother smear, more draw calls).
    float shutterSec{0.085f};       // How far back in time the smear reaches (real seconds).
    float sampleAlpha{0.30f};       // Opacity of the newest copy; older copies fade linearly.
    float fullSpeed{7.0f};          // Hull speed (m/s, real time) where the blur reaches full strength.
    float minStrength{0.25f};       // Blur strength floor while jumping (apex still smears a little).
    float fadeInRate{18.0f};        // 1/s, how fast the blur appears after takeoff.
    float fadeOutRate{7.0f};        // 1/s, how fast it fades after landing.
    glm::vec3 tint{0.92f, 0.96f, 1.05f};
};

class PreviewRenderer
{
public:
    PreviewRenderer();
    ~PreviewRenderer();

    PreviewRenderer(const PreviewRenderer&) = delete;
    PreviewRenderer& operator=(const PreviewRenderer&) = delete;

    bool init();
    void recordPlayerMotion(const game::PreviewFrame& frame, float dt);
    void clearPlayerMotion()
    {
        playerMotion_.clear();
        motionTime_ = 0.0f;
        controlBlend_ = 0.0f;
        jumpLatched_ = false;
        jumpBlend_ = 0.0f;
    }
    // Call when the player's explosion jump starts (FXKind::Takeoff from the player).
    void notifyPlayerTakeoff() { jumpLatched_ = true; jumpLatchTime_ = 0.0f; }
    JumpBlurSettings& jumpBlurSettings() { return jumpBlur_; }
    // [render:props] Flying Meshy debris owned by the caller; drawn in the colour and shadow passes.
    void setPropDebris(const render::PropDebris* debris) { propDebris_ = debris; }
    void draw(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection);
    // [render:shadow] depth-only pass: draws opaque tanks/boxes from the light
    void drawShadowCasters(const game::PreviewFrame& frame, const glm::mat4& lightView, const glm::mat4& lightProjection);
    void shutdown();

private:
    struct MotionPose { shared::TankPose pose; float time; };
    std::deque<MotionPose> playerMotion_{};
    float motionTime_{};
    float controlBlend_{}; // eased player drive input that scales the afterimage
    JumpBlurSettings jumpBlur_{};
    bool jumpLatched_{};   // true from Takeoff until the player is grounded again
    float jumpLatchTime_{};
    float jumpBlend_{};    // eased 0..1 jump blur weight
    bool samplePlayerPose(float age, shared::TankPose& out) const;
    void drawJumpBlur(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection);
    std::unique_ptr<Shader> shader_{};
    std::unique_ptr<Shader> transparentShader_{};
    std::unique_ptr<Shader> shadowBoxShader_{}; // [render:shadow]
    std::unique_ptr<Model> cubeModel_{};
    std::unique_ptr<SandTankModel> tankModel_{};
    std::unique_ptr<SandTankModel> hoverEnemyModel_{};
    std::unique_ptr<SandTankModel> barrelIntactModel_{};
    std::unique_ptr<SandTankModel> barrelDamagedModel_{};
    std::unique_ptr<SandTankModel> projectileModel_{};
    std::unique_ptr<render::PropModels> props_{}; // [render:props] Meshy map props (walls, ramp, barricade, lane marks, debris)
    const render::PropDebris* propDebris_{};
    bool drawMeshyProp(const game::PreviewBoxItem& box, const glm::mat4& view, const glm::mat4& projection, float alpha);
    bool hasMeshyProp(const game::PreviewBoxItem& box) const;
    unsigned int lineVao_{0};
    unsigned int lineVbo_{0};
    bool initialized_{false};
};
} // namespace tmpBoxing
