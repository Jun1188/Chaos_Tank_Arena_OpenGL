#include "tmpBoxing/PreviewRenderer.h"

#include "tmpBoxing/AssetPath.h"
#include "tmpBoxing/SandTankModel.h"
#include "render/ShadowMap.h" // [render:shadow]

#include <Model.h>
#include <Shader.h>
#include <gl/glew.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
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
} // namespace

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

void PreviewRenderer::draw(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection)
{
    if (!initialized_ || !shader_ || !cubeModel_)
        return;

    const bool ghostPassActive = (frame.zoomAlphaFade > 0.01f);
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

    // Camera-to-target depth check: only objects closer than the target in view depth become translucent.
    const glm::vec3 camPos = glm::vec3(glm::inverse(view)[3]);
    const glm::vec3 camFwd = glm::normalize(glm::vec3{-view[0][2], -view[1][2], -view[2][2]});
    const float targetDepth = glm::dot(frame.zoomTargetPos - camPos, camFwd);
    const auto isBetweenCamAndTarget = [&](const glm::vec3& center, float radius)
    {
        if (!ghostPassActive)
            return false;
        const float nearestDepth = glm::dot(center - camPos, camFwd) - radius;
        return nearestDepth < (targetDepth - 0.35f);
    };

    // Pass 1: Opaque geometry (barrel, zoom target, floor, projectiles, and anything behind target depth).
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    for (const game::PreviewTankItem& tank : frame.tanks)
    {
        SandTankModel* rig = resolveRigModel(tank);
        if (!rig)
            continue;
        const bool occludes = !tank.isZoomTarget && isBetweenCamAndTarget(tank.worldCenter, tank.boundingRadius);
        if (!occludes)
            rig->draw(tank.pose, tank.tint, view, projection, 1.0f, TankRenderFilter::All);
        else if (tank.isPlayer)
            rig->draw(tank.pose, tank.tint, view, projection, 1.0f, TankRenderFilter::BarrelOnly);
    }

    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe)
            continue;
        SandTankModel* prop = resolvePropModel(box.modelKind);
        if (!prop)
            continue;
        const bool occludes = !box.keepOpaqueInZoom && isBetweenCamAndTarget(box.worldCenter, box.boundingRadius);
        if (!occludes)
            prop->drawStatic(box.worldMatrix, glm::vec3{1.0f}, view, projection, 1.0f);
    }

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
        if (box.tankFallback && (tankGlbReady || hoverGlbReady))
            continue;
        if (!box.wireframe && resolvePropModel(box.modelKind) != nullptr)
            continue;
        if (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady)
            continue;
        const bool occludes = !box.keepOpaqueInZoom && isBetweenCamAndTarget(box.worldCenter, box.boundingRadius);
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

    // Pass 2: Depth-filtered near-transparent alpha-blended pass for parts/props between camera & target.
    if (ghostPassActive)
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);

        for (const game::PreviewTankItem& tank : frame.tanks)
        {
            SandTankModel* rig = resolveRigModel(tank);
            if (!rig)
                continue;
            const bool occludes = !tank.isZoomTarget && isBetweenCamAndTarget(tank.worldCenter, tank.boundingRadius);
            if (!occludes)
                continue;
            if (tank.isPlayer)
                rig->draw(tank.pose, tank.tint, view, projection, ghostAlpha, TankRenderFilter::NonBarrelOnly);
            else
                rig->draw(tank.pose, tank.tint, view, projection, ghostAlpha, TankRenderFilter::All);
        }

        for (const game::PreviewBoxItem& box : frame.boxes)
        {
            if (box.wireframe)
                continue;
            SandTankModel* prop = resolvePropModel(box.modelKind);
            if (!prop)
                continue;
            const bool occludes = !box.keepOpaqueInZoom && isBetweenCamAndTarget(box.worldCenter, box.boundingRadius);
            if (occludes)
                prop->drawStatic(box.worldMatrix, glm::vec3{1.0f}, view, projection, ghostAlpha);
        }

        if (transparentShader_)
        {
            transparentShader_->Bind();
            transparentShader_->SetUniform("view", view);
            transparentShader_->SetUniform("projection", projection);

            for (const game::PreviewBoxItem& box : frame.boxes)
            {
                if (box.tankFallback && (tankGlbReady || hoverGlbReady))
                    continue;
                if (!box.wireframe && resolvePropModel(box.modelKind) != nullptr)
                    continue;
                if (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady)
                    continue;
                const bool occludes = !box.keepOpaqueInZoom && isBetweenCamAndTarget(box.worldCenter, box.boundingRadius);
                if (!occludes)
                    continue;

                if (box.wireframe != wireActive)
                {
                    glPolygonMode(GL_FRONT_AND_BACK, box.wireframe ? GL_LINE : GL_FILL);
                    wireActive = box.wireframe;
                }

                transparentShader_->SetUniform("model", box.worldMatrix);
                transparentShader_->SetUniform("a_Color", glm::vec4{box.color, ghostAlpha});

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
        }

        if (wireActive)
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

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

    shader_->Bind();
    shader_->SetUniform("view", lightView);
    shader_->SetUniform("projection", lightProjection);
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe || (box.tankFallback && (tankGlbReady || hoverGlbReady)))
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
