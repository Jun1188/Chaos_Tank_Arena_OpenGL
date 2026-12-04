#pragma once

#include "game/ArenaScene.h"

#include <glm/glm.hpp>
#include <deque>
#include <memory>

class Model;
class Shader;

namespace tmpBoxing
{
class SandTankModel;

class PreviewRenderer
{
public:
    PreviewRenderer();
    ~PreviewRenderer();

    PreviewRenderer(const PreviewRenderer&) = delete;
    PreviewRenderer& operator=(const PreviewRenderer&) = delete;

    bool init();
    void recordPlayerMotion(const game::PreviewFrame& frame, float dt);
    void clearPlayerMotion() { playerMotion_.clear(); motionTime_ = 0.0f; controlBlend_ = 0.0f; }
    void draw(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection);
    // [render:shadow] depth-only pass: draws opaque tanks/boxes from the light
    void drawShadowCasters(const game::PreviewFrame& frame, const glm::mat4& lightView, const glm::mat4& lightProjection);
    void shutdown();

private:
    struct MotionPose { shared::TankPose pose; float time; };
    std::deque<MotionPose> playerMotion_{};
    float motionTime_{};
    float controlBlend_{}; // eased player drive input that scales the afterimage
    std::unique_ptr<Shader> shader_{};
    std::unique_ptr<Shader> transparentShader_{};
    std::unique_ptr<Shader> shadowBoxShader_{}; // [render:shadow]
    std::unique_ptr<Model> cubeModel_{};
    std::unique_ptr<SandTankModel> tankModel_{};
    std::unique_ptr<SandTankModel> hoverEnemyModel_{};
    std::unique_ptr<SandTankModel> hoverEnemyHeavyModel_{};
    std::unique_ptr<SandTankModel> barrelIntactModel_{};
    std::unique_ptr<SandTankModel> barrelDamagedModel_{};
    std::unique_ptr<SandTankModel> projectileModel_{};
    // Meshy map props (assets/props). Each is normalized to the unit cube at load time.
    std::unique_ptr<SandTankModel> wallFortModel_{};
    std::unique_ptr<SandTankModel> wallCoverModel_{};
    std::unique_ptr<SandTankModel> barricadeModel_{};
    std::unique_ptr<SandTankModel> rampModel_{};
    std::unique_ptr<SandTankModel> laneMarkerModel_{};
    std::unique_ptr<SandTankModel> floorTileModel_{};
    std::unique_ptr<SandTankModel> explosionCoreModel_{}; // temporary VFX meshes (assets/vfx)
    std::unique_ptr<SandTankModel> shockRingModel_{};
    std::unique_ptr<SandTankModel> debrisWoodModel_{};
    std::unique_ptr<SandTankModel> debrisConcreteModel_{};
    std::unique_ptr<SandTankModel> debrisMetalModel_{};
    SandTankModel* propModelFor(shared::BoxModelKind kind) const;
    // Draws a box item with its Meshy model (walls tile along their long axis). False if no model.
    bool drawPropItem(const game::PreviewBoxItem& box, const glm::mat4& view, const glm::mat4& projection, float alpha) const;
    unsigned int lineVao_{0};
    unsigned int lineVbo_{0};
    bool initialized_{false};
};
} // namespace tmpBoxing
