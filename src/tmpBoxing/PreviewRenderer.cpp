#include "tmpBoxing/PreviewRenderer.h"

#include "tmpBoxing/AssetPath.h"
#include "tmpBoxing/SandTankModel.h"
#include "render/ShadowMap.h" // [render:shadow]
#include "render/PropDebris.h" // [render:props]
#include "render/PropModels.h" // [render:props]

#include <Model.h>
#include <Shader.h>
#include <gl/glew.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <print>
#include <string>

namespace tmpBoxing
{
namespace
{
glm::mat4 makeShellWorldMatrix(const glm::vec3& pos, const glm::vec3& velocity)
{
    const float speed = glm::length(velocity);
    const glm::vec3 fwd = (speed > 1e-4f) ? (velocity / speed) : glm::vec3{0.0f, 0.0f, -1.0f};
    const glm::vec3 upRef = (std::abs(fwd.y) > 0.96f) ? glm::vec3{1.0f, 0.0f, 0.0f} : glm::vec3{0.0f, 1.0f, 0.0f};
    const glm::vec3 right = glm::normalize(glm::cross(fwd, upRef));
    const glm::vec3 up = glm::normalize(glm::cross(right, fwd));

    glm::mat4 world{1.0f};
    world[0] = glm::vec4{right, 0.0f};
    world[1] = glm::vec4{up, 0.0f};
    world[2] = glm::vec4{-fwd, 0.0f};
    world[3] = glm::vec4{pos, 1.0f};
    return world;
}

// Linear blend of two nearby poses (samples are ~8-16 ms apart, so matrix lerp is close enough for blur).
shared::TankPose lerpPose(const shared::TankPose& a, const shared::TankPose& b, float t)
{
    const auto mixMat = [t](const glm::mat4& x, const glm::mat4& y) { return x + (y - x) * t; };
    shared::TankPose out = b;
    out.bodyWorld = mixMat(a.bodyWorld, b.bodyWorld);
    out.turretWorld = mixMat(a.turretWorld, b.turretWorld);
    out.barrelWorld = mixMat(a.barrelWorld, b.barrelWorld);
    out.wheelSpinRad = glm::mix(a.wheelSpinRad, b.wheelSpinRad, t);
    return out;
}
} // namespace

// [render:props] Neutral Meshy textures get a light wash of the gameplay colour (wall height bands, ramp ochre).
static glm::vec3 propTint(const glm::vec3& boxColor)
{
    const float peak = std::max({boxColor.r, boxColor.g, boxColor.b, 1e-3f});
    return glm::mix(glm::vec3{1.0f}, boxColor / peak, 0.35f);
}

bool PreviewRenderer::hasMeshyProp(const game::PreviewBoxItem& box) const
{
    if (!props_ || box.wireframe)
        return false;
    switch (box.modelKind)
    {
    case shared::BoxModelKind::Wall: return props_->AnyWallReady();
    case shared::BoxModelKind::RampDeck: return props_->Ready(render::PropMesh::Ramp);
    case shared::BoxModelKind::Barricade: return props_->Ready(render::PropMesh::Barricade);
    case shared::BoxModelKind::LaneMarker: return props_->Ready(render::PropMesh::LaneMarker);
    default: return false;
    }
}

bool PreviewRenderer::drawMeshyProp(const game::PreviewBoxItem& box, const glm::mat4& view, const glm::mat4& projection, float alpha)
{
    if (!hasMeshyProp(box))
        return false;
    props_->SetCamera(view, projection);
    const glm::vec3 tint = propTint(box.color);
    switch (box.modelKind)
    {
    case shared::BoxModelKind::Wall: props_->DrawWall(box.worldMatrix, tint, alpha); break;
    case shared::BoxModelKind::RampDeck: props_->DrawRamp(box.worldMatrix, tint, alpha); break;
    case shared::BoxModelKind::Barricade: props_->DrawFitted(render::PropMesh::Barricade, box.worldMatrix, tint, alpha); break;
    case shared::BoxModelKind::LaneMarker: props_->DrawFitted(render::PropMesh::LaneMarker, box.worldMatrix, glm::vec3{1.0f}, alpha); break;
    default: return false;
    }
    return true;
}

PreviewRenderer::PreviewRenderer() = default;
PreviewRenderer::~PreviewRenderer() = default;

bool PreviewRenderer::init()
{
    if (initialized_)
        return true;

    glEnable(GL_DEPTH_TEST);

    const auto resolveBasicShader = [](std::string_view frameworkPath, std::string_view packagedFallback)
    {
        const std::string primary = resolveRepoPathString(frameworkPath);
        if (std::filesystem::exists(primary))
            return primary;
        return resolveRepoPathString(packagedFallback);
    };

    const std::string vsPath = resolveBasicShader(
        "framework/local/ComputerGraphics/ComputerGraphics/shaders/1_opengl_basics/projectionView.vs",
        "assets/shaders/basics/projectionView.vs");
    const std::string fsPath = resolveBasicShader(
        "framework/local/ComputerGraphics/ComputerGraphics/shaders/1_opengl_basics/uniformColor.fs",
        "assets/shaders/basics/uniformColor.fs");
    const std::string transparentFsPath = resolveBasicShader(
        "framework/local/ComputerGraphics/ComputerGraphics/shaders/1_opengl_basics/transparentColor.fs",
        "assets/shaders/basics/transparentColor.fs");
    const std::string cubePath = resolveRepoPathString("assets/boxing/cube.obj");

    shader_ = std::make_unique<Shader>(vsPath, fsPath);
    transparentShader_ = std::make_unique<Shader>(vsPath, transparentFsPath);
    cubeModel_ = std::make_unique<Model>(cubePath);

    // [render:shadow] shadow receiver for opaque boxes (falls back to shader_ if files are missing)
    const std::string shadowBoxVs = resolveRepoPathString("assets/shaders/shadow/shadowReceiverBox.vs");
    const std::string shadowBoxFs = resolveRepoPathString("assets/shaders/shadow/shadowReceiverBox.fs");
    if (std::filesystem::exists(shadowBoxVs) && std::filesystem::exists(shadowBoxFs))
        shadowBoxShader_ = std::make_unique<Shader>(shadowBoxVs, shadowBoxFs);

    const std::string tankVsPath = resolveRepoPathString("assets/tanks/tank.vs");
    const std::string tankFsPath = resolveRepoPathString("assets/tanks/tank.fs");

    tankModel_ = std::make_unique<SandTankModel>();
    tankModel_->load(resolveRepoPathString("assets/tanks/sand-tank.glb"), tankVsPath, tankFsPath);

    hoverEnemyModel_ = std::make_unique<SandTankModel>();
    hoverEnemyModel_->loadHoverEnemy(
        resolveRepoPathString("assets/enemies/hover-enemy-v4.glb"),
        tankVsPath,
        tankFsPath);

    const glm::mat4 barrelUnitNormalize =
        glm::scale(glm::mat4{1.0f}, glm::vec3{1.0f / 0.706f, 1.0f / 0.96f, 1.0f / 0.706f}) *
        glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.48f, 0.0f});
    barrelIntactModel_ = std::make_unique<SandTankModel>();
    barrelIntactModel_->loadStaticProp(
        resolveRepoPathString("assets/props/barrel-intact.glb"),
        tankVsPath,
        tankFsPath,
        barrelUnitNormalize);

    barrelDamagedModel_ = std::make_unique<SandTankModel>();
    barrelDamagedModel_->loadStaticProp(
        resolveRepoPathString("assets/props/barrel-damaged.glb"),
        tankVsPath,
        tankFsPath,
        barrelUnitNormalize);

    const glm::mat4 projectileNormalize =
        glm::rotate(glm::mat4{1.0f}, -glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f}) *
        glm::scale(glm::mat4{1.0f}, glm::vec3{2.4f, 2.0f, 2.4f}) *
        glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.17f, 0.0f});
    projectileModel_ = std::make_unique<SandTankModel>();
    projectileModel_->loadStaticProp(
        resolveRepoPathString("assets/props/projectile-prop.glb"),
        tankVsPath,
        tankFsPath,
        projectileNormalize);

    // [render:props] Meshy map props through render::TexturedModel. Missing files fall back to boxes.
    props_ = std::make_unique<render::PropModels>();
    props_->Init([](std::string_view repoRelative) { return resolveRepoPath(repoRelative); });

    glGenVertexArrays(1, &lineVao_);
    glGenBuffers(1, &lineVbo_);
    glBindVertexArray(lineVao_);
    glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(glm::vec3) * 2, nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
    glDisableVertexAttribArray(1);
    glVertexAttrib3f(1, 1.0f, 1.0f, 1.0f);
    glBindVertexArray(0);

    initialized_ = !cubeModel_->Meshes().empty();
    if (initialized_)
    {
        std::println("[tmpBoxing] PreviewRenderer ready | mesh={} ({} submesh)", cubePath, cubeModel_->Meshes().size());
    }
    else
    {
        std::println(std::cerr, "[tmpBoxing] PreviewRenderer failed to load boxing mesh: {}", cubePath);
    }
    return initialized_;
}

void PreviewRenderer::recordPlayerMotion(const game::PreviewFrame& frame, float dt)
{
    if (frame.matchOutcome != shared::MatchOutcome::Playing || !frame.playerHp)
    {
        clearPlayerMotion();
        return;
    }

    const auto player = std::find_if(frame.tanks.begin(), frame.tanks.end(), [](const auto& tank) { return tank.isPlayer; });
    if (player == frame.tanks.end())
        return;
    motionTime_ += dt;
    // Fade in quickly when the player drives, fade out more slowly when input stops (no pop).
    const float target = std::clamp(frame.playerDriveInput, 0.0f, 1.0f);
    const float rate = target > controlBlend_ ? 12.0f : 6.0f;
    controlBlend_ += (target - controlBlend_) * (1.0f - std::exp(-rate * dt));

    // Jump blur latch: on from Takeoff, off once grounded (grace period covers the takeoff tick).
    if (jumpLatched_)
    {
        jumpLatchTime_ += dt;
        if (!frame.playerAirborne && jumpLatchTime_ > 0.12f)
            jumpLatched_ = false;
    }
    const float jumpTarget = (jumpLatched_ && jumpBlur_.enabled) ? 1.0f : 0.0f;
    const float jumpRate = jumpTarget > jumpBlend_ ? jumpBlur_.fadeInRate : jumpBlur_.fadeOutRate;
    jumpBlend_ += (jumpTarget - jumpBlend_) * (1.0f - std::exp(-jumpRate * dt));
    if (!playerMotion_.empty() && motionTime_ - playerMotion_.back().time < 0.008f)
        return;
    playerMotion_.push_back({player->pose, motionTime_});
    while (playerMotion_.size() > 32 || motionTime_ - playerMotion_.front().time > 0.16f)
        playerMotion_.pop_front();
}

bool PreviewRenderer::samplePlayerPose(float age, shared::TankPose& out) const
{
    if (playerMotion_.empty())
        return false;
    const float time = motionTime_ - age;
    if (time >= playerMotion_.back().time)
    {
        out = playerMotion_.back().pose;
        return true;
    }
    const auto next = std::lower_bound(playerMotion_.begin(), playerMotion_.end(), time,
        [](const MotionPose& sample, float t) { return sample.time < t; });
    if (next == playerMotion_.begin() || next == playerMotion_.end())
        return false; // Not enough history yet.
    const auto prev = std::prev(next);
    const float span = std::max(next->time - prev->time, 1e-5f);
    out = lerpPose(prev->pose, next->pose, std::clamp((time - prev->time) / span, 0.0f, 1.0f));
    return true;
}

void PreviewRenderer::drawJumpBlur(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection)
{
    const bool tankGlbReady = tankModel_ && tankModel_->ready();
    if (!tankGlbReady || jumpBlend_ < 0.02f || playerMotion_.size() < 2
        || frame.matchOutcome != shared::MatchOutcome::Playing)
        return;

    const int samples = std::clamp(jumpBlur_.samples, 1, 16);
    const float shutter = std::max(jumpBlur_.shutterSec, 0.01f);
    shared::TankPose oldest{};
    if (!samplePlayerPose(shutter, oldest))
        return;
    const shared::TankPose& now = playerMotion_.back().pose;

    // Strength follows how far the hull travelled/rotated during the shutter window.
    const float speed = glm::distance(glm::vec3{oldest.bodyWorld[3]}, glm::vec3{now.bodyWorld[3]}) / shutter;
    const float spin = (2.0f - glm::dot(glm::vec3{oldest.bodyWorld[1]}, glm::vec3{now.bodyWorld[1]})
        - glm::dot(glm::vec3{oldest.bodyWorld[2]}, glm::vec3{now.bodyWorld[2]})) * 4.0f;
    const float strength = jumpBlend_
        * std::clamp(jumpBlur_.minStrength + speed / std::max(jumpBlur_.fullSpeed, 0.1f) + spin, 0.0f, 1.0f);
    if (strength < 0.02f)
        return;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    // Oldest first so newer copies sit on top. k = 0 is the oldest, samples-1 the newest.
    for (int k = 0; k < samples; ++k)
    {
        const float u = (static_cast<float>(k) + 1.0f) / static_cast<float>(samples); // (0, 1]
        const float age = shutter * (1.0f - u) + shutter * 0.12f * u; // skip the live pose itself
        shared::TankPose pose{};
        if (!samplePlayerPose(age, pose))
            continue;
        const float alpha = jumpBlur_.sampleAlpha * strength * u;
        if (alpha > 0.005f)
            tankModel_->draw(pose, jumpBlur_.tint, view, projection, alpha, TankRenderFilter::All, 0.0f);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void PreviewRenderer::draw(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection)
{
    if (!initialized_ || !shader_ || !cubeModel_)
        return;

    const bool ghostPassActive = transparentShader_ && frame.hasZoomSubject && frame.zoomAlphaFade > 0.01f;
    const float ghostAlpha = glm::mix(1.0f, 0.14f, glm::clamp(frame.zoomAlphaFade, 0.0f, 1.0f));
    const bool tankGlbReady = (tankModel_ && tankModel_->ready());
    const bool hoverGlbReady = (hoverEnemyModel_ && hoverEnemyModel_->ready());
    const bool barrelIntactReady = (barrelIntactModel_ && barrelIntactModel_->ready());
    const bool barrelDamagedReady = (barrelDamagedModel_ && barrelDamagedModel_->ready());
    const bool projectileGlbReady = (projectileModel_ && projectileModel_->ready());
    auto& meshes = cubeModel_->Meshes();

    const auto resolveRigModel = [&](const game::PreviewTankItem& tank) -> SandTankModel*
    {
        if (tank.modelKind == shared::TankModelKind::HoverEnemy && hoverGlbReady)
            return hoverEnemyModel_.get();
        if (tankGlbReady)
            return tankModel_.get();
        return nullptr;
    };

    const auto resolvePropModel = [&](shared::BoxModelKind kind) -> SandTankModel*
    {
        if (kind == shared::BoxModelKind::BarrelIntact && barrelIntactReady)
            return barrelIntactModel_.get();
        if (kind == shared::BoxModelKind::BarrelDamaged && barrelDamagedReady)
            return barrelDamagedModel_.get();
        return nullptr;
    };

    const glm::vec3 camPos{glm::inverse(view)[3]};
    const auto occludesTarget = [&](const shared::OBB& box)
    {
        if (!ghostPassActive)
            return false;
        float fraction{};
        glm::vec3 normal{};
        return game::Physics::intersectSegmentOBB(camPos, frame.zoomTargetPos, box, fraction, normal)
            && fraction < 0.995f;
    };
    const auto boxOccludes = [&](const game::PreviewBoxItem& box)
    {
        if (box.wireframe || box.keepOpaqueInZoom || !ghostPassActive)
            return false;
        shared::OBB bounds{};
        bounds.center = glm::vec3{box.worldMatrix[3]};
        for (int axis = 0; axis < 3; ++axis)
        {
            const glm::vec3 edge{box.worldMatrix[axis]};
            const float length = glm::length(edge);
            if (length < 1e-5f)
                return false;
            bounds.axes[axis] = edge / length;
            bounds.halfExtents[axis] = length * 0.5f;
        }
        return occludesTarget(bounds);
    };
    const auto hullOccludes = [&](const game::PreviewTankItem& tank) {
        return !tank.isZoomTarget && occludesTarget(tank.pose.bodyOBB);
    };
    const auto isReplacedByModel = [&](const game::PreviewBoxItem& box) {
        const bool hasTankRig = tankGlbReady ||
            (hoverGlbReady && box.fallbackTankKind == shared::TankModelKind::HoverEnemy);
        return (box.tankFallback && hasTankRig)
            || (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady);
    };

    // Pass 1: Opaque geometry (barrel, zoom target, floor, projectiles, and anything behind target depth).
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    for (const game::PreviewTankItem& tank : frame.tanks)
    {
        SandTankModel* rig = resolveRigModel(tank);
        if (!rig)
            continue;
        const auto filter = hullOccludes(tank) ? TankRenderFilter::UpperOnly : TankRenderFilter::All;
        rig->draw(tank.pose, tank.tint, view, projection, 1.0f, filter, tank.redOverlayAlpha);
    }

    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe)
            continue;
        SandTankModel* prop = resolvePropModel(box.modelKind);
        if (!prop)
            continue;
        const bool occludes = boxOccludes(box);
        if (!occludes)
            prop->drawStatic(box.worldMatrix, glm::vec3{1.0f}, view, projection, 1.0f);
    }

    // [render:props] Meshy walls, ramp, barricade and lane marks in place of their boxes.
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (hasMeshyProp(box) && !boxOccludes(box))
            drawMeshyProp(box, view, projection, 1.0f);
    }
    if (props_ && propDebris_)
        propDebris_->Draw(*props_, view, projection);

    if (projectileGlbReady)
    {
        for (const shared::ShellView& shell : frame.shells)
            projectileModel_->drawStatic(makeShellWorldMatrix(shell.position, shell.velocity), glm::vec3{1.0f}, view, projection, 1.0f);
    }

    // [render:shadow] opaque boxes use the shadow receiver shader (same uniforms as uniformColor)
    Shader& opaqueBoxShader = shadowBoxShader_ ? *shadowBoxShader_ : *shader_;
    opaqueBoxShader.Bind();
    opaqueBoxShader.SetUniform("view", view);
    opaqueBoxShader.SetUniform("projection", projection);
    render::MainLightShadow().ApplyUniforms();

    bool wireActive = false;
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (isReplacedByModel(box) || (!box.wireframe && resolvePropModel(box.modelKind)) || hasMeshyProp(box))
            continue;
        const bool occludes = boxOccludes(box);
        if (occludes)
            continue;

        if (box.wireframe != wireActive)
        {
            glPolygonMode(GL_FRONT_AND_BACK, box.wireframe ? GL_LINE : GL_FILL);
            wireActive = box.wireframe;
        }

        opaqueBoxShader.SetUniform("model", box.worldMatrix); // [render:shadow]
        opaqueBoxShader.SetUniform("objectColor", box.color); // [render:shadow]

        for (Mesh& mesh : meshes)
        {
            mesh.Bind();
            glDrawElements(
                GL_TRIANGLES,
                static_cast<GLsizei>(mesh.m_Indices.size()),
                GL_UNSIGNED_INT,
                nullptr);
        }
    }

    if (wireActive)
    {
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        wireActive = false;
    }

    // Blend into the existing Bloom HDR scene. Depth rejects hidden samples and the HUD comes later.
    if (tankGlbReady && playerMotion_.size() > 1 && controlBlend_ > 0.02f
        && frame.matchOutcome == shared::MatchOutcome::Playing)
    {
        const auto& now = playerMotion_.back().pose;
        const float lock = frame.hasZoomSubject ? frame.zoomAlphaFade : 0.0f;
        const glm::vec3 motionTint = glm::mix(
            glm::vec3{0.84f, 0.94f, 1.10f}, glm::vec3{1.35f, 0.28f, 0.23f}, lock);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (const float age : {0.090f, 0.058f, 0.030f})
        {
            auto past = std::lower_bound(playerMotion_.begin(), playerMotion_.end(), motionTime_ - age,
                [](const auto& sample, float time) { return sample.time < time; });
            if (past == playerMotion_.end() || std::abs((motionTime_ - past->time) - age) > 0.021f)
                continue;
            const float shift = glm::distance(glm::vec3{past->pose.bodyWorld[3]}, glm::vec3{now.bodyWorld[3]});
            const float turn = 1.0f - glm::dot(glm::vec3{past->pose.bodyWorld[2]}, glm::vec3{now.bodyWorld[2]});
            const float roll = 1.0f - glm::dot(glm::vec3{past->pose.bodyWorld[1]}, glm::vec3{now.bodyWorld[1]});
            const float strength = controlBlend_
                * std::clamp((shift - 0.13f) * 0.68f + (turn + roll) * 2.6f, 0.0f, 1.0f);
            if (strength > 0.03f)
                tankModel_->draw(past->pose, motionTint, view, projection,
                    (0.22f - age * 1.55f) * strength, TankRenderFilter::All, lock * 0.34f);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    drawJumpBlur(frame, view, projection);

    // Pass 2: Only ray occluders blend, far to near, with depth testing and no depth writes.
    if (ghostPassActive && transparentShader_)
    {
        struct Ghost { float depth; const game::PreviewTankItem* tank; const game::PreviewBoxItem* box; };
        const auto depth = [&](const glm::vec3& position) { return -(view * glm::vec4{position, 1.0f}).z; };
        std::vector<Ghost> ghosts;
        for (const game::PreviewTankItem& tank : frame.tanks)
            if (resolveRigModel(tank) && hullOccludes(tank))
                ghosts.push_back({depth(tank.pose.bodyOBB.center), &tank, nullptr});
        for (const game::PreviewBoxItem& box : frame.boxes)
            if (!isReplacedByModel(box) && boxOccludes(box))
                ghosts.push_back({depth(box.worldCenter), nullptr, &box});
        std::stable_sort(ghosts.begin(), ghosts.end(),
            [](const Ghost& a, const Ghost& b) { return a.depth > b.depth; });

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (const Ghost& ghost : ghosts)
        {
            if (ghost.tank)
            {
                const auto& tank = *ghost.tank;
                resolveRigModel(tank)->draw(tank.pose, tank.tint, view, projection,
                    ghostAlpha, TankRenderFilter::HullOnly, tank.redOverlayAlpha);
            }
            else if (auto* prop = resolvePropModel(ghost.box->modelKind))
                prop->drawStatic(ghost.box->worldMatrix, glm::vec3{1.0f}, view, projection, ghostAlpha);
            else if (drawMeshyProp(*ghost.box, view, projection, ghostAlpha)) // [render:props]
            {
            }
            else
            {
                transparentShader_->Bind();
                transparentShader_->SetUniform("view", view);
                transparentShader_->SetUniform("projection", projection);
                transparentShader_->SetUniform("model", ghost.box->worldMatrix);
                transparentShader_->SetUniform("a_Color", glm::vec4{ghost.box->color, ghostAlpha});
                for (Mesh& mesh : meshes)
                {
                    mesh.Bind();
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.m_Indices.size()),
                        GL_UNSIGNED_INT, nullptr);
                }
            }
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // Pass 3: 3D debug/aim lines (2D orthographic HUD renders after Bloom::EndFrame).
    if (lineVao_ != 0 && !frame.lines.empty())
    {
        shader_->Bind();
        shader_->SetUniform("view", view);
        shader_->SetUniform("projection", projection);
        shader_->SetUniform("model", glm::mat4{1.0f});

        glBindVertexArray(lineVao_);
        glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
        for (const game::PreviewLineItem& line : frame.lines)
        {
            const glm::vec3 pts[2]{line.a, line.b};
            shader_->SetUniform("objectColor", line.color);
            glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(pts), pts);
            glDrawArrays(GL_LINES, 0, 2);
        }
        glBindVertexArray(0);
    }
}

// [render:shadow] begin: shadow casters for render::ShadowMap::RenderDepthPass
void PreviewRenderer::drawShadowCasters(const game::PreviewFrame& frame, const glm::mat4& lightView, const glm::mat4& lightProjection)
{
    if (!initialized_ || !shader_ || !cubeModel_)
        return;

    const bool tankGlbReady = (tankModel_ && tankModel_->ready());
    const bool hoverGlbReady = (hoverEnemyModel_ && hoverEnemyModel_->ready());
    const bool barrelIntactReady = (barrelIntactModel_ && barrelIntactModel_->ready());
    const bool barrelDamagedReady = (barrelDamagedModel_ && barrelDamagedModel_->ready());
    const bool projectileGlbReady = (projectileModel_ && projectileModel_->ready());

    for (const game::PreviewTankItem& tank : frame.tanks)
    {
        if (tank.modelKind == shared::TankModelKind::HoverEnemy && hoverGlbReady)
            hoverEnemyModel_->draw(tank.pose, tank.tint, lightView, lightProjection, 1.0f, TankRenderFilter::All);
        else if (tankGlbReady)
            tankModel_->draw(tank.pose, tank.tint, lightView, lightProjection, 1.0f, TankRenderFilter::All);
    }

    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe)
            continue;
        if (box.modelKind == shared::BoxModelKind::BarrelIntact && barrelIntactReady)
            barrelIntactModel_->drawStatic(box.worldMatrix, glm::vec3{1.0f}, lightView, lightProjection, 1.0f);
        else if (box.modelKind == shared::BoxModelKind::BarrelDamaged && barrelDamagedReady)
            barrelDamagedModel_->drawStatic(box.worldMatrix, glm::vec3{1.0f}, lightView, lightProjection, 1.0f);
    }

    if (projectileGlbReady)
    {
        for (const shared::ShellView& shell : frame.shells)
            projectileModel_->drawStatic(makeShellWorldMatrix(shell.position, shell.velocity), glm::vec3{1.0f}, lightView, lightProjection, 1.0f);
    }

    // [render:props] Meshy props cast shadows too (lane marks are flat paint, skipped).
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.modelKind != shared::BoxModelKind::LaneMarker)
            drawMeshyProp(box, lightView, lightProjection, 1.0f);
    }
    if (props_ && propDebris_)
        propDebris_->Draw(*props_, lightView, lightProjection);

    shader_->Bind();
    shader_->SetUniform("view", lightView);
    shader_->SetUniform("projection", lightProjection);
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        const bool tankRigReady = tankGlbReady ||
            (hoverGlbReady && box.fallbackTankKind == shared::TankModelKind::HoverEnemy);
        if (box.wireframe || (box.tankFallback && tankRigReady) || hasMeshyProp(box)
            || box.modelKind == shared::BoxModelKind::LaneMarker)
            continue;
        if ((box.modelKind == shared::BoxModelKind::BarrelIntact && barrelIntactReady) ||
            (box.modelKind == shared::BoxModelKind::BarrelDamaged && barrelDamagedReady) ||
            (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady))
            continue;
        shader_->SetUniform("model", box.worldMatrix);
        for (Mesh& mesh : cubeModel_->Meshes())
        {
            mesh.Bind();
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
        }
    }
}
// [render:shadow] end

void PreviewRenderer::shutdown()
{
    if (lineVbo_ != 0)
    {
        glDeleteBuffers(1, &lineVbo_);
        lineVbo_ = 0;
    }
    if (lineVao_ != 0)
    {
        glDeleteVertexArrays(1, &lineVao_);
        lineVao_ = 0;
    }
    if (props_)
        props_->Shutdown(); // [render:props]
    props_.reset();
    projectileModel_.reset();
    barrelDamagedModel_.reset();
    barrelIntactModel_.reset();
    hoverEnemyModel_.reset();
    tankModel_.reset();
    cubeModel_.reset();
    transparentShader_.reset();
    shadowBoxShader_.reset(); // [render:shadow]
    shader_.reset();
    initialized_ = false;
}
} // namespace tmpBoxing
