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
    std::unique_ptr<SandTankModel> barrelIntactModel_{};
    std::unique_ptr<SandTankModel> barrelDamagedModel_{};
    std::unique_ptr<SandTankModel> projectileModel_{};
    unsigned int lineVao_{0};
    unsigned int lineVbo_{0};
    bool initialized_{false};
};
} // namespace tmpBoxing
