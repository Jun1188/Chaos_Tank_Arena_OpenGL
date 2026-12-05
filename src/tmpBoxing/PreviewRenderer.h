#pragma once

#include "game/ArenaScene.h"

#include <glm/glm.hpp>
#include <deque>
#include <memory>
#include <string>
#include <vector>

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
    float sampleAlpha{0.20f};       // Opacity of the newest copy; older copies fade linearly.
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
        accelBoost_ = 0.0f;
        hasMotionVelocity_ = false;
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
    struct Frustum
    {
        glm::vec4 planes[6]{};
        static Frustum fromViewProjection(const glm::mat4& vp);
        bool intersectsSphere(const glm::vec3& center, float radius) const;
    };

    // Hides geometry that lies entirely between the camera and the player (view depth) and covers the
    // player on screen. Anything reaching the player's depth or beyond (a ramp under the player) stays.
    struct CameraFocusCull
    {
        bool active{false};
        glm::vec3 camPos{0.0f};
        glm::vec3 focusPos{0.0f};
        float radius{0.0f};
        glm::mat4 view{1.0f};
        glm::mat4 projection{1.0f};

        bool blocksMatrix(const glm::mat4& worldMatrix) const;
        bool blocksBox(const game::PreviewBoxItem& box) const;
    };

    struct BasicShaderUniforms
    {
        int view{-1};
        int projection{-1};
        int model{-1};
        int color{-1};
    };

    struct FloorUniforms
    {
        int projection{-1};
        int view{-1};
        int model{-1};
        int cameraPos{-1};
        int albedoMap{-1};
        int heightMap{-1};
    };

    struct PropDrawEntry
    {
        SandTankModel* model{nullptr};
        const game::PreviewBoxItem* box{nullptr};
    };

    struct GhostEntry
    {
        float depth{0.0f};
        const game::PreviewTankItem* tank{nullptr};
        const game::PreviewBoxItem* box{nullptr};
    };

    struct MotionPose { shared::TankPose pose; float time; };
    std::deque<MotionPose> playerMotion_{};
    float motionTime_{};
    float controlBlend_{}; // eased player drive input that scales the afterimage
    // Afterimage intensity from hull acceleration: rises fast while speed changes, fades slowly.
    float accelBoost_{};
    // Acceleration fed to the blur spline: max(hull acceleration, comic launch, dash acceleration).
    float accelDrive_{};
    glm::vec3 motionLastPos_{0.0f};
    glm::vec3 motionVelocity_{0.0f};
    bool hasMotionVelocity_{false};
    JumpBlurSettings jumpBlur_{};
    bool jumpLatched_{};   // true from Takeoff until the player is grounded again
    float jumpLatchTime_{};
    float jumpBlend_{};    // eased 0..1 jump blur weight
    bool samplePlayerPose(float age, shared::TankPose& out) const;
    void drawJumpBlur(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection);
    // Trickshot mega shell: faint copies trailing along its flight path.
    void drawMegaShellBlur(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection);
    std::unique_ptr<Shader> shader_{};
    std::unique_ptr<Shader> transparentShader_{};
    std::unique_ptr<Shader> shadowBoxShader_{}; // [render:shadow]
    BasicShaderUniforms basicUniforms_{};
    BasicShaderUniforms transparentUniforms_{};
    BasicShaderUniforms shadowBoxUniforms_{};
    std::unique_ptr<Model> cubeModel_{};
    std::unique_ptr<SandTankModel> tankModel_{};
    std::unique_ptr<SandTankModel> hoverEnemyModel_{};
    std::unique_ptr<SandTankModel> barrelIntactModel_{};
    std::unique_ptr<SandTankModel> barrelDamagedModel_{};
    std::unique_ptr<SandTankModel> projectileModel_{};
    // Meshy map props (assets/props). Each is normalized to the unit cube at load time.
    std::unique_ptr<SandTankModel> wallFortModel_{};
    std::unique_ptr<SandTankModel> wallCoverModel_{};
    std::unique_ptr<SandTankModel> barricadeModel_{};
    std::unique_ptr<SandTankModel> rampModel_{};
    std::unique_ptr<SandTankModel> laneMarkerModel_{};
    std::unique_ptr<SandTankModel> explosionCoreModel_{}; // temporary VFX meshes (assets/vfx)
    std::unique_ptr<SandTankModel> shockRingModel_{};
    std::unique_ptr<SandTankModel> debrisWoodModel_{};
    std::unique_ptr<SandTankModel> debrisConcreteModel_{};
    std::unique_ptr<SandTankModel> debrisMetalModel_{};

    // Dedicated arena sand floor plane + POM shader/textures.
    unsigned int floorProgram_{0};
    FloorUniforms floorUniforms_{};
    unsigned int floorVao_{0};
    unsigned int floorVbo_{0};
    unsigned int floorAlbedoTex_{0};
    unsigned int floorHeightTex_{0};
    std::string floorVsPath_{};
    std::string floorFsPath_{};
    bool floorShaderLinked_{false};
    glm::ivec2 floorAlbedoSize_{0};
    glm::ivec2 floorHeightSize_{0};
    mutable bool floorDiagLogged_{false};

    // Reusable per-frame scratch queues (avoid heap reallocations).
    mutable std::vector<PropDrawEntry> propQueue_{};
    mutable std::vector<GhostEntry> ghosts_{};

    bool floorReady() const
    {
        return floorProgram_ != 0 && floorVao_ != 0 && floorAlbedoTex_ != 0 && floorHeightTex_ != 0;
    }
    void initFloorResources();
    void drawFloorPlane(
        const game::PreviewBoxItem& box,
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& camPos) const;
    SandTankModel* propModelFor(shared::BoxModelKind kind) const;
    // Draws a box item inside an active SandTankModel batch (walls tile along their long axis with per-segment culling).
    void drawPropItemInBatch(
        SandTankModel& model,
        const game::PreviewBoxItem& box,
        const Frustum& frustum,
        const CameraFocusCull& focusCull) const;

    // [render:props] Debris meshes for render::PropDebris (map props stay on the SandTankModel path above).
    std::unique_ptr<render::PropModels> props_{};
    const render::PropDebris* propDebris_{};
    unsigned int lineVao_{0};
    unsigned int lineVbo_{0};
    std::size_t lineCapacity_{0};          // vertices the line VBO can hold before it is regrown
    std::vector<std::size_t> lineOrder_{}; // per-frame scratch: line indices grouped by color
    std::vector<glm::vec3> linePoints_{};  // per-frame scratch: grouped endpoints, uploaded once
    bool initialized_{false};
};
} // namespace tmpBoxing
