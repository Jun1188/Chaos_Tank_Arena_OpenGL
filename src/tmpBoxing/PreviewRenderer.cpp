#include "tmpBoxing/PreviewRenderer.h"

#include "tmpBoxing/AssetPath.h"
#include "tmpBoxing/SandTankModel.h"
#include "render/ShadowMap.h" // [render:shadow]

#include <Model.h>
#include <Shader.h>
#include <gl/glew.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <iterator>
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

// Maps a Meshy prop (bottom-center origin, size `dims` after its root node) onto the unit cube.
glm::mat4 unitCubeFromProp(const glm::vec3& dims)
{
    return glm::scale(glm::mat4{1.0f}, 1.0f / dims) * glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.5f * dims.y, 0.0f});
}

// Maps a center-pivoted Meshy prop (size `dims` after its root node) onto the unit cube.
glm::mat4 unitCubeFromCenteredProp(const glm::vec3& dims)
{
    return glm::scale(glm::mat4{1.0f}, 1.0f / dims);
}

// Places the bottom-center heavy enemy mesh on the ground below bodyOBB while following body tilt and turret aim yaw.
glm::mat4 heavyHoverWorld(const shared::TankPose& pose)
{
    glm::mat4 world = pose.turretWorld;
    const glm::vec3 bottomCenter = pose.bodyOBB.center - pose.bodyOBB.axes[1] * pose.bodyOBB.halfExtents.y;
    world[3] = glm::vec4{bottomCenter, 1.0f};
    return world;
}

// Root-node size of assets/props/floor-tile-desert.glb (square tile, bottom-center origin).
constexpr glm::vec3 kFloorTileDims{1.0f, 0.1578f, 0.9616f};
// Root-node sizes of assets/vfx meshes (bottom-center origin; shock-ring after laying flat in XZ).
constexpr glm::vec3 kFireballDims{1.0f, 0.9739f, 0.9484f};
constexpr glm::vec3 kShockRingDims{1.0f, 0.45f, 0.8072f};

bool isWallKind(shared::BoxModelKind kind)
{
    return kind == shared::BoxModelKind::WallFort || kind == shared::BoxModelKind::WallCover;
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

    // Meshy map props (sizes from assets/props/README.md). Missing files keep the box fallback.
    const auto loadProp = [&](std::unique_ptr<SandTankModel>& slot, std::string_view file, const glm::mat4& normalize) {
        const std::string path = resolveRepoPathString(file);
        if (!std::filesystem::exists(path))
        {
            std::println(std::cerr, "[tmpBoxing] prop missing, box fallback: {}", path);
            return;
        }
        slot = std::make_unique<SandTankModel>();
        slot->loadStaticProp(path, tankVsPath, tankFsPath, normalize);
    };
    const glm::mat4 rotateY90 = glm::rotate(glm::mat4{1.0f}, glm::half_pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 rotateY180 = glm::rotate(glm::mat4{1.0f}, glm::pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f});
    loadProp(wallFortModel_, "assets/props/wall-fort-module.glb", unitCubeFromProp({1.0f, 0.642f, 0.494f}));
    loadProp(wallCoverModel_, "assets/props/wall-cover-module.glb", unitCubeFromProp({1.0f, 0.467f, 0.765f}));
    loadProp(barricadeModel_, "assets/props/barricade-desert.glb", unitCubeFromProp({1.0f, 0.41f, 0.375f}));
    // Ramp model rises toward +X; the game ramp rises toward -Z (unit-cube X = width, Z = run).
    // ramp-desert.glb is not a straight wedge (its crest sits ~1 m below the collision lip), so it is
    // not loaded: the deck/support boxes stay visible and match RampSurface exactly.
    (void)rotateY90;
    // Chevron points +Z in the file; the lane marks point -Z.
    loadProp(laneMarkerModel_, "assets/props/lane-marker-chevron.glb", rotateY180 * unitCubeFromProp({0.833f, 0.153f, 1.0f}));
    loadProp(floorTileModel_, "assets/props/floor-tile-desert.glb", unitCubeFromProp(kFloorTileDims));
    if (floorTileModel_)
        floorTileModel_->setParallaxEnabled(true);
    // Temporary VFX meshes until the render module loads assets/vfx itself.
    loadProp(explosionCoreModel_, "assets/vfx/explosion-fireball.glb", unitCubeFromProp(kFireballDims));
    // shock-ring.glb stands upright in XY (1.0 x 0.8072 x 0.45, bottom y=0); lay flat in XZ with bottom y=0 before unit-cube mapping.
    const glm::mat4 shockRingLayFlat =
        glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.5f * kShockRingDims.y, 0.0f}) *
        glm::rotate(glm::mat4{1.0f}, -glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f}) *
        glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.5f * kShockRingDims.z, 0.0f});
    loadProp(shockRingModel_, "assets/vfx/shock-ring.glb", unitCubeFromProp(kShockRingDims) * shockRingLayFlat);
    loadProp(debrisWoodModel_, "assets/props/debris-wood.glb", unitCubeFromCenteredProp({1.0f, 0.191f, 0.35f}));
    loadProp(debrisConcreteModel_, "assets/props/debris-concrete.glb", unitCubeFromCenteredProp({1.0f, 0.706f, 0.824f}));
    loadProp(debrisMetalModel_, "assets/props/debris-metal.glb", unitCubeFromCenteredProp({1.0f, 1.0f, 0.153f}));
    // Heavy enemy: barrel points -X; rotate -90 deg around Y to match -Z forward and scale to the grounded heavy footprint.
    constexpr float kHeavyHoverScale = 4.6f;
    const glm::mat4 rotateYNeg90 = glm::rotate(glm::mat4{1.0f}, -glm::half_pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f});
    loadProp(hoverEnemyHeavyModel_, "assets/props/hover-enemy-heavy.glb",
        rotateYNeg90 * glm::scale(glm::mat4{1.0f}, glm::vec3{kHeavyHoverScale}));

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

SandTankModel* PreviewRenderer::propModelFor(shared::BoxModelKind kind) const
{
    const auto ready = [](const std::unique_ptr<SandTankModel>& model) { return model && model->ready() ? model.get() : nullptr; };
    switch (kind)
    {
    case shared::BoxModelKind::BarrelIntact: return ready(barrelIntactModel_);
    case shared::BoxModelKind::BarrelDamaged: return ready(barrelDamagedModel_);
    case shared::BoxModelKind::WallFort: return ready(wallFortModel_);
    case shared::BoxModelKind::WallCover: return ready(wallCoverModel_);
    case shared::BoxModelKind::Barricade: return ready(barricadeModel_);
    case shared::BoxModelKind::Ramp: return ready(rampModel_);
    case shared::BoxModelKind::LaneMarker: return ready(laneMarkerModel_);
    case shared::BoxModelKind::FloorTile: return ready(floorTileModel_);
    case shared::BoxModelKind::ExplosionCore: return ready(explosionCoreModel_);
    case shared::BoxModelKind::ShockRing: return ready(shockRingModel_);
    case shared::BoxModelKind::DebrisWood: return ready(debrisWoodModel_);
    case shared::BoxModelKind::DebrisConcrete: return ready(debrisConcreteModel_);
    case shared::BoxModelKind::DebrisMetal: return ready(debrisMetalModel_);
    default: return nullptr;
    }
}

bool PreviewRenderer::drawPropItem(
    const game::PreviewBoxItem& box, const glm::mat4& view, const glm::mat4& projection, float alpha) const
{
    SandTankModel* model = propModelFor(box.modelKind);
    if (!model)
        return false;
    if (box.modelKind == shared::BoxModelKind::FloorTile)
    {
        // Lay ~8 m tiles over the slab's top face; each tile is a thin layer flush with y = top.
        const float width = glm::length(glm::vec3{box.worldMatrix[0]});
        const float slab = glm::length(glm::vec3{box.worldMatrix[1]});
        const float depth = glm::length(glm::vec3{box.worldMatrix[2]});
        constexpr float kTileSize = 8.0f;
        constexpr float kTileThickness = 0.35f;
        const int countX = std::max(1, static_cast<int>(std::lround(width / kTileSize)));
        const int countZ = std::max(1, static_cast<int>(std::lround(depth / kTileSize)));
        const float layer = std::min(1.0f, kTileThickness / std::max(slab, 1e-3f));
        for (int ix = 0; ix < countX; ++ix)
            for (int iz = 0; iz < countZ; ++iz)
            {
                const glm::vec3 offset{-0.5f + (ix + 0.5f) / countX, 0.5f - 0.5f * layer, -0.5f + (iz + 0.5f) / countZ};
                const glm::mat4 local = glm::translate(glm::mat4{1.0f}, offset)
                    * glm::scale(glm::mat4{1.0f}, glm::vec3{1.0f / countX, layer, 1.0f / countZ});
                model->drawStatic(box.worldMatrix * local, glm::vec3{1.0f}, view, projection, alpha);
            }
        return true;
    }
    if (!isWallKind(box.modelKind))
    {
        model->drawStatic(box.worldMatrix, glm::vec3{1.0f}, view, projection, alpha);
        return true;
    }

    // Tile wall modules along the long horizontal axis so they keep their proportions.
    const float lengthX = glm::length(glm::vec3{box.worldMatrix[0]});
    const float lengthZ = glm::length(glm::vec3{box.worldMatrix[2]});
    const float height = glm::length(glm::vec3{box.worldMatrix[1]});
    const bool alongZ = lengthZ > lengthX;
    const float length = alongZ ? lengthZ : lengthX;
    const float segment = std::clamp(height * (box.modelKind == shared::BoxModelKind::WallFort ? 0.75f : 1.1f), 2.4f, 6.0f);
    const int count = std::max(1, static_cast<int>(std::lround(length / segment)));
    const glm::mat4 turn = alongZ
        ? glm::rotate(glm::mat4{1.0f}, glm::half_pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f}) : glm::mat4{1.0f};
    for (int i = 0; i < count; ++i)
    {
        const float offset = -0.5f + (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const float shrink = 1.0f / static_cast<float>(count);
        const glm::mat4 local = glm::translate(glm::mat4{1.0f}, alongZ ? glm::vec3{0.0f, 0.0f, offset} : glm::vec3{offset, 0.0f, 0.0f})
            * glm::scale(glm::mat4{1.0f}, alongZ ? glm::vec3{1.0f, 1.0f, shrink} : glm::vec3{shrink, 1.0f, 1.0f})
            * turn;
        model->drawStatic(box.worldMatrix * local, glm::vec3{1.0f}, view, projection, alpha);
    }
    return true;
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
    // Dash (Shift) keeps the afterimage at full strength even while steering input eases off.
    const float target = std::clamp(std::max(frame.playerDriveInput, frame.boostRatio), 0.0f, 1.0f);
    const float rate = target > controlBlend_ ? 12.0f : 6.0f;
    controlBlend_ += (target - controlBlend_) * (1.0f - std::exp(-rate * dt));
    if (!playerMotion_.empty() && motionTime_ - playerMotion_.back().time < 0.008f)
        return;
    playerMotion_.push_back({player->pose, motionTime_});
    while (playerMotion_.size() > 40 || motionTime_ - playerMotion_.front().time > 0.26f)
        playerMotion_.pop_front();
}

void PreviewRenderer::draw(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection)
{
    if (!initialized_ || !shader_ || !cubeModel_)
        return;

    const bool ghostPassActive = transparentShader_ && frame.hasZoomSubject && frame.zoomAlphaFade > 0.01f;
    const float ghostAlpha = glm::mix(1.0f, 0.14f, glm::clamp(frame.zoomAlphaFade, 0.0f, 1.0f));
    const bool tankGlbReady = (tankModel_ && tankModel_->ready());
    const bool hoverGlbReady = (hoverEnemyModel_ && hoverEnemyModel_->ready());
    const bool hoverHeavyGlbReady = (hoverEnemyHeavyModel_ && hoverEnemyHeavyModel_->ready());
    const bool projectileGlbReady = (projectileModel_ && projectileModel_->ready());
    auto& meshes = cubeModel_->Meshes();

    const auto resolveRigModel = [&](const game::PreviewTankItem& tank) -> SandTankModel*
    {
        if (tank.modelKind == shared::TankModelKind::HoverEnemyHeavy && hoverHeavyGlbReady)
            return hoverEnemyHeavyModel_.get();
        if (tank.modelKind == shared::TankModelKind::HoverEnemy && hoverGlbReady)
            return hoverEnemyModel_.get();
        if (tankGlbReady)
            return tankModel_.get();
        return nullptr;
    };

    const auto resolvePropModel = [&](shared::BoxModelKind kind) { return propModelFor(kind); };
    const bool rampModelReady = rampModel_ && rampModel_->ready();
    // Items that must not fall back to the plain box: the ramp footprint (only meaningful as a model)
    // and the deck/support boxes once the ramp model replaces them.
    const auto hiddenWithoutModel = [&](const game::PreviewBoxItem& box) {
        return (box.modelKind == shared::BoxModelKind::ShockRing && !propModelFor(box.modelKind))
            || (box.modelKind == shared::BoxModelKind::Ramp && !rampModelReady)
            || (box.modelKind == shared::BoxModelKind::RampPart && rampModelReady);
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
        const bool hasTankRig = tankGlbReady
            || (hoverGlbReady && box.fallbackTankKind == shared::TankModelKind::HoverEnemy)
            || (hoverHeavyGlbReady && box.fallbackTankKind == shared::TankModelKind::HoverEnemyHeavy);
        return (box.tankFallback && hasTankRig)
            || (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady)
            || hiddenWithoutModel(box);
    };

    // Pass 1: Opaque geometry (barrel, zoom target, floor, projectiles, and anything behind target depth).
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    for (const game::PreviewTankItem& tank : frame.tanks)
    {
        SandTankModel* rig = resolveRigModel(tank);
        if (!rig)
            continue;
        if (rig == hoverEnemyHeavyModel_.get())
        {
            if (!hullOccludes(tank))
                rig->drawStatic(heavyHoverWorld(tank.pose), tank.tint, view, projection, 1.0f, tank.redOverlayAlpha);
            continue;
        }
        const auto filter = hullOccludes(tank) ? TankRenderFilter::UpperOnly : TankRenderFilter::All;
        rig->draw(tank.pose, tank.tint, view, projection, 1.0f, filter, tank.redOverlayAlpha);
    }

    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe)
            continue;
        if (!resolvePropModel(box.modelKind))
            continue;
        if (!boxOccludes(box))
            drawPropItem(box, view, projection, 1.0f);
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
        if (isReplacedByModel(box) || (!box.wireframe && resolvePropModel(box.modelKind)))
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
        const float dash = std::clamp(frame.boostRatio, 0.0f, 1.0f);
        const glm::vec3 driveTint = glm::mix(glm::vec3{0.84f, 0.94f, 1.10f}, glm::vec3{0.55f, 1.05f, 1.55f}, dash);
        const glm::vec3 motionTint = glm::mix(driveTint, glm::vec3{1.35f, 0.28f, 0.23f}, lock);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        // Oldest first so nearer copies draw over the faint tail. Dash adds three longer echoes.
        static constexpr float kAges[]{0.200f, 0.160f, 0.122f, 0.090f, 0.058f, 0.030f};
        const std::size_t firstAge = dash > 0.15f ? 0 : 3;
        for (std::size_t ageIndex = firstAge; ageIndex < std::size(kAges); ++ageIndex)
        {
            const float age = kAges[ageIndex];
            auto past = std::lower_bound(playerMotion_.begin(), playerMotion_.end(), motionTime_ - age,
                [](const auto& sample, float time) { return sample.time < time; });
            if (past == playerMotion_.end() || std::abs((motionTime_ - past->time) - age) > 0.021f)
                continue;
            const float shift = glm::distance(glm::vec3{past->pose.bodyWorld[3]}, glm::vec3{now.bodyWorld[3]});
            const float turn = 1.0f - glm::dot(glm::vec3{past->pose.bodyWorld[2]}, glm::vec3{now.bodyWorld[2]});
            const float roll = 1.0f - glm::dot(glm::vec3{past->pose.bodyWorld[1]}, glm::vec3{now.bodyWorld[1]});
            const float strength = controlBlend_
                * std::clamp((shift - 0.13f) * 0.68f + (turn + roll) * 2.6f, 0.0f, 1.0f);
            const float baseAlpha = glm::mix(0.22f - age * 1.55f, 0.42f - age * 1.6f, dash);
            if (strength > 0.03f && baseAlpha > 0.0f)
                tankModel_->draw(past->pose, motionTint, view, projection,
                    baseAlpha * strength, TankRenderFilter::All, lock * 0.34f);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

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
                SandTankModel* rig = resolveRigModel(tank);
                if (rig == hoverEnemyHeavyModel_.get())
                    rig->drawStatic(heavyHoverWorld(tank.pose), tank.tint, view, projection,
                        ghostAlpha, tank.redOverlayAlpha);
                else
                    rig->draw(tank.pose, tank.tint, view, projection,
                        ghostAlpha, TankRenderFilter::HullOnly, tank.redOverlayAlpha);
            }
            else if (drawPropItem(*ghost.box, view, projection, ghostAlpha))
                continue;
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
    const bool hoverHeavyGlbReady = (hoverEnemyHeavyModel_ && hoverEnemyHeavyModel_->ready());
    const bool projectileGlbReady = (projectileModel_ && projectileModel_->ready());

    for (const game::PreviewTankItem& tank : frame.tanks)
    {
        if (tank.modelKind == shared::TankModelKind::HoverEnemyHeavy && hoverHeavyGlbReady)
            hoverEnemyHeavyModel_->drawStatic(heavyHoverWorld(tank.pose), tank.tint, lightView, lightProjection, 1.0f);
        else if (tank.modelKind == shared::TankModelKind::HoverEnemy && hoverGlbReady)
            hoverEnemyModel_->draw(tank.pose, tank.tint, lightView, lightProjection, 1.0f, TankRenderFilter::All);
        else if (tankGlbReady)
            tankModel_->draw(tank.pose, tank.tint, lightView, lightProjection, 1.0f, TankRenderFilter::All);
    }

    const bool rampModelReady = rampModel_ && rampModel_->ready();
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        const bool skipShadow = box.modelKind == shared::BoxModelKind::ExplosionCore
            || box.modelKind == shared::BoxModelKind::ShockRing;
        if (!box.wireframe && !skipShadow)
            drawPropItem(box, lightView, lightProjection, 1.0f);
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
        const bool tankRigReady = tankGlbReady
            || (hoverGlbReady && box.fallbackTankKind == shared::TankModelKind::HoverEnemy)
            || (hoverHeavyGlbReady && box.fallbackTankKind == shared::TankModelKind::HoverEnemyHeavy);
        if (box.wireframe || (box.tankFallback && tankRigReady))
            continue;
        if (propModelFor(box.modelKind) ||
            (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady) ||
            (box.modelKind == shared::BoxModelKind::Ramp && !rampModelReady) ||
            box.modelKind == shared::BoxModelKind::ShockRing ||
            box.modelKind == shared::BoxModelKind::ExplosionCore ||
            (box.modelKind == shared::BoxModelKind::RampPart && rampModelReady))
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
    debrisMetalModel_.reset();
    debrisConcreteModel_.reset();
    debrisWoodModel_.reset();
    shockRingModel_.reset();
    explosionCoreModel_.reset();
    floorTileModel_.reset();
    laneMarkerModel_.reset();
    rampModel_.reset();
    barricadeModel_.reset();
    wallCoverModel_.reset();
    wallFortModel_.reset();
    projectileModel_.reset();
    barrelDamagedModel_.reset();
    barrelIntactModel_.reset();
    hoverEnemyHeavyModel_.reset();
    hoverEnemyModel_.reset();
    tankModel_.reset();
    cubeModel_.reset();
    transparentShader_.reset();
    shadowBoxShader_.reset(); // [render:shadow]
    shader_.reset();
    initialized_ = false;
}
} // namespace tmpBoxing
