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
#include <glm/gtc/type_ptr.hpp>
#include <stb/stb_image.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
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

constexpr float kMegaShellScale = 2.6f; // mega shell model size vs a normal shell

// Motion-blur strength spline. x = acceleration 0..1 (hull acceleration, comic launch, dash charge,
// Shift+Space shove). The low end stays faint so plain driving barely smears; the top end ramps hard.
// Cubic Hermite through the points with Catmull-Rom tangents (one-sided at the ends).
float motionBlurCurve(float x)
{
    static constexpr float kX[]{0.0f, 0.3f, 0.65f, 1.0f};
    static constexpr float kY[]{0.12f, 0.30f, 0.95f, 1.70f};
    x = std::clamp(x, 0.0f, 1.0f);
    const int i = x < kX[1] ? 0 : (x < kX[2] ? 1 : 2);
    const auto slope = [](int k) {
        const int a = std::max(k - 1, 0);
        const int b = std::min(k + 1, 3);
        return (kY[b] - kY[a]) / (kX[b] - kX[a]);
    };
    const float h = kX[i + 1] - kX[i];
    const float t = (x - kX[i]) / h;
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * kY[i] + (t3 - 2.0f * t2 + t) * slope(i) * h
        + (-2.0f * t3 + 3.0f * t2) * kY[i + 1] + (t3 - t2) * slope(i + 1) * h;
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

// Root-node sizes of assets/vfx meshes (bottom-center origin; shock-ring after laying flat in XZ).
constexpr glm::vec3 kFireballDims{1.0f, 0.9739f, 0.9484f};
constexpr glm::vec3 kShockRingDims{1.0f, 0.45f, 0.8072f};

bool isWallKind(shared::BoxModelKind kind)
{
    return kind == shared::BoxModelKind::WallFort || kind == shared::BoxModelKind::WallCover;
}

// Default TankSpec bodyHalfExtents.x (src/game/TankEntity.h).
constexpr float kSandTankBaseHalfWidth = 1.10f;

float sandTankScaleFor(const game::PreviewTankItem& tank)
{
    if (tank.modelKind != shared::TankModelKind::SandTank)
        return 1.0f;
    const float raw = tank.pose.bodyOBB.halfExtents.x / kSandTankBaseHalfWidth;
    return (std::abs(raw - 1.0f) < 0.02f) ? 1.0f : raw;
}

bool boxMatrixToOBB(const glm::mat4& worldMatrix, shared::OBB& out)
{
    out.center = glm::vec3{worldMatrix[3]};
    for (int axis = 0; axis < 3; ++axis)
    {
        const glm::vec3 edge{worldMatrix[axis]};
        const float length = glm::length(edge);
        if (length < 1e-5f)
            return false;
        out.axes[axis] = edge / length;
        out.halfExtents[axis] = length * 0.5f;
    }
    return true;
}

bool isCameraFocusCullExempt(const game::PreviewBoxItem& box)
{
    if (box.wireframe || box.tankFallback)
        return true;
    switch (box.modelKind)
    {
    case shared::BoxModelKind::FloorTile:
    case shared::BoxModelKind::ExplosionCore:
    case shared::BoxModelKind::ShockRing:
    case shared::BoxModelKind::DebrisWood:
    case shared::BoxModelKind::DebrisConcrete:
    case shared::BoxModelKind::DebrisMetal:
    case shared::BoxModelKind::ProjectileFallback:
    case shared::BoxModelKind::LaneMarker:
        return true;
    default:
        return false;
    }
}

// Exclude floor, VFX, decals, tiny debris and shells from the directional shadow depth pass.
bool isShadowSkipped(shared::BoxModelKind kind)
{
    switch (kind)
    {
    case shared::BoxModelKind::FloorTile:
    case shared::BoxModelKind::LaneMarker:
    case shared::BoxModelKind::DebrisWood:
    case shared::BoxModelKind::DebrisConcrete:
    case shared::BoxModelKind::DebrisMetal:
    case shared::BoxModelKind::ExplosionCore:
    case shared::BoxModelKind::ShockRing:
    case shared::BoxModelKind::ProjectileFallback:
        return true;
    default:
        return false;
    }
}

unsigned int compileFloorShaderStage(GLenum type, const std::string& path)
{
    std::ifstream input{path, std::ios::binary};
    if (!input)
    {
        std::println(std::cerr, "[tmpBoxing] Floor shader missing: {}", path);
        return 0;
    }
    const std::string text{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    // Strip any leading UTF-8 BOM markers before handing GLSL source to OpenGL.
    std::size_t bomOffset = 0;
    while (text.size() - bomOffset >= 3 &&
           text[bomOffset] == '\xEF' && text[bomOffset + 1] == '\xBB' && text[bomOffset + 2] == '\xBF')
    {
        bomOffset += 3;
    }
    const char* source = text.c_str() + bomOffset;
    const unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    int success = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success)
    {
        char log[1024]{};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::println(std::cerr, "[tmpBoxing] Floor shader failed: {} | {}", path, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

unsigned int loadFloorTexture(const std::string& path, bool singleChannel, glm::ivec2& outSize)
{
    outSize = glm::ivec2{0};
    stbi_set_flip_vertically_on_load(0);
    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &ch, singleChannel ? 1 : 4);
    if (!pixels || w <= 0 || h <= 0)
    {
        std::println(std::cerr, "[tmpBoxing] Floor texture load failed: {}", path);
        if (pixels)
            stbi_image_free(pixels);
        return 0;
    }

    unsigned int tex = 0;
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (singleChannel)
    {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, pixels);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    else
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
#ifdef GL_EXT_texture_filter_anisotropic
    if (GLEW_EXT_texture_filter_anisotropic)
    {
        float maxAniso = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(maxAniso, 8.0f));
    }
#endif
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);
    outSize = glm::ivec2{w, h};
    return tex;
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

PreviewRenderer::Frustum PreviewRenderer::Frustum::fromViewProjection(const glm::mat4& vp)
{
    const glm::vec4 row0{vp[0][0], vp[1][0], vp[2][0], vp[3][0]};
    const glm::vec4 row1{vp[0][1], vp[1][1], vp[2][1], vp[3][1]};
    const glm::vec4 row2{vp[0][2], vp[1][2], vp[2][2], vp[3][2]};
    const glm::vec4 row3{vp[0][3], vp[1][3], vp[2][3], vp[3][3]};

    Frustum f{};
    f.planes[0] = row3 + row0; // left
    f.planes[1] = row3 - row0; // right
    f.planes[2] = row3 + row1; // bottom
    f.planes[3] = row3 - row1; // top
    f.planes[4] = row3 + row2; // near
    f.planes[5] = row3 - row2; // far
    for (glm::vec4& p : f.planes)
    {
        const float len = glm::length(glm::vec3{p});
        if (len > 1e-6f)
            p /= len;
    }
    return f;
}

bool PreviewRenderer::Frustum::intersectsSphere(const glm::vec3& center, float radius) const
{
    for (const glm::vec4& p : planes)
    {
        if (glm::dot(glm::vec3{p}, center) + p.w < -radius)
            return false;
    }
    return true;
}

bool PreviewRenderer::CameraFocusCull::blocksMatrix(const glm::mat4& worldMatrix) const
{
    if (!active)
        return false;
    // Keep anything whose far side reaches the player's depth (minus a margin): only geometry fully
    // in front of the player can hide it.
    constexpr float kDepthMargin = 0.35f;
    const glm::vec4 focusView = view * glm::vec4{focusPos, 1.0f};
    const float focusDepth = -focusView.z;
    if (focusDepth <= 0.05f)
        return false;

    const glm::mat4 viewProjection = projection * view;
    float maxDepth = -1e30f;
    glm::vec2 ndcMin{1e30f};
    glm::vec2 ndcMax{-1e30f};
    bool crossesCamera = false;
    for (int i = 0; i < 8; ++i)
    {
        const glm::vec4 local{(i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f, 1.0f};
        const glm::vec4 world = worldMatrix * local;
        maxDepth = std::max(maxDepth, -(view * world).z);
        const glm::vec4 clip = viewProjection * world;
        if (clip.w <= 0.05f)
        {
            crossesCamera = true;
            continue;
        }
        const glm::vec2 ndc = glm::vec2{clip} / clip.w;
        ndcMin = glm::min(ndcMin, ndc);
        ndcMax = glm::max(ndcMax, ndc);
    }
    if (maxDepth >= focusDepth - kDepthMargin)
        return false;
    if (crossesCamera)
        return true; // wraps around the camera while still in front of the player

    // Screen-space overlap with the player's projected circle.
    const glm::vec4 focusClip = projection * focusView;
    const glm::vec2 focusNdc = glm::vec2{focusClip} / focusClip.w;
    const glm::vec2 focusRadiusNdc{radius * projection[0][0] / focusClip.w, radius * projection[1][1] / focusClip.w};
    const glm::vec2 nearest = glm::clamp(focusNdc, ndcMin, ndcMax);
    const glm::vec2 delta = (nearest - focusNdc) / glm::max(focusRadiusNdc, glm::vec2{1e-4f});
    return glm::dot(delta, delta) <= 1.0f;
}

bool PreviewRenderer::CameraFocusCull::blocksBox(const game::PreviewBoxItem& box) const
{
    if (!active || isCameraFocusCullExempt(box))
        return false;
    return blocksMatrix(box.worldMatrix);
}

PreviewRenderer::PreviewRenderer() = default;
PreviewRenderer::~PreviewRenderer() = default;

void PreviewRenderer::initFloorResources()
{
    floorVsPath_ = resolveRepoPathString("assets/tmpBoxing/floor.vs");
    floorFsPath_ = resolveRepoPathString("assets/tmpBoxing/floor.fs");
    floorShaderLinked_ = false;
    floorAlbedoSize_ = glm::ivec2{0};
    floorHeightSize_ = glm::ivec2{0};
    floorDiagLogged_ = false;

    const unsigned int vs = compileFloorShaderStage(GL_VERTEX_SHADER, floorVsPath_);
    const unsigned int fs = compileFloorShaderStage(GL_FRAGMENT_SHADER, floorFsPath_);
    if (vs != 0 && fs != 0)
    {
        floorProgram_ = glCreateProgram();
        glAttachShader(floorProgram_, vs);
        glAttachShader(floorProgram_, fs);
        glLinkProgram(floorProgram_);
        int linked = 0;
        glGetProgramiv(floorProgram_, GL_LINK_STATUS, &linked);
        if (!linked)
        {
            char log[1024]{};
            glGetProgramInfoLog(floorProgram_, sizeof(log), nullptr, log);
            std::println(std::cerr, "[tmpBoxing] Floor shader link failed: {}", log);
            glDeleteProgram(floorProgram_);
            floorProgram_ = 0;
        }
        else
        {
            floorShaderLinked_ = true;
        }
    }
    if (vs != 0)
        glDeleteShader(vs);
    if (fs != 0)
        glDeleteShader(fs);
    if (floorProgram_ == 0)
        return;

    floorUniforms_.projection = glGetUniformLocation(floorProgram_, "projection");
    floorUniforms_.view = glGetUniformLocation(floorProgram_, "view");
    floorUniforms_.model = glGetUniformLocation(floorProgram_, "model");
    floorUniforms_.cameraPos = glGetUniformLocation(floorProgram_, "u_CameraPos");
    floorUniforms_.albedoMap = glGetUniformLocation(floorProgram_, "u_AlbedoMap");
    floorUniforms_.heightMap = glGetUniformLocation(floorProgram_, "u_HeightMap");

    floorAlbedoTex_ = loadFloorTexture(resolveRepoPathString("assets/textures/floor-sand-albedo.jpg"), false, floorAlbedoSize_);
    floorHeightTex_ = loadFloorTexture(resolveRepoPathString("assets/textures/floor-sand-height.jpg"), true, floorHeightSize_);

    // Top face of the unit cube (y = +0.5), CCW winding looking down from +Y.
    constexpr float kFloorQuadVerts[18] = {
        -0.5f, 0.5f, -0.5f,
        -0.5f, 0.5f,  0.5f,
         0.5f, 0.5f,  0.5f,
        -0.5f, 0.5f, -0.5f,
         0.5f, 0.5f,  0.5f,
         0.5f, 0.5f, -0.5f,
    };
    glGenVertexArrays(1, &floorVao_);
    glGenBuffers(1, &floorVbo_);
    glBindVertexArray(floorVao_);
    glBindBuffer(GL_ARRAY_BUFFER, floorVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kFloorQuadVerts), kFloorQuadVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(float) * 3, nullptr);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    if (floorReady())
        std::println("[tmpBoxing] Dedicated sand floor ready (POM plane)");
}

void PreviewRenderer::drawFloorPlane(
    const game::PreviewBoxItem& box,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& camPos) const
{
    if (!floorReady())
        return;

    glUseProgram(floorProgram_);
    render::MainLightShadow().ApplyUniforms(); // [render:shadow]
    if (floorUniforms_.projection >= 0)
        glUniformMatrix4fv(floorUniforms_.projection, 1, GL_FALSE, glm::value_ptr(projection));
    if (floorUniforms_.view >= 0)
        glUniformMatrix4fv(floorUniforms_.view, 1, GL_FALSE, glm::value_ptr(view));
    if (floorUniforms_.model >= 0)
    {
        // POM draws the relief below the plane (depth 0..kFloorParallaxScale * kFloorTexWorldSize in
        // floor.fs = 0.04 * 6 m). Lift the plane by half that depth so the relief's mid height sits on
        // the physics ground (y = 0) and tanks do not look like they float above sunken sand.
        constexpr float kFloorReliefLift = 0.5f * 0.04f * 6.0f;
        const glm::mat4 liftedModel = glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, kFloorReliefLift, 0.0f}) * box.worldMatrix;
        glUniformMatrix4fv(floorUniforms_.model, 1, GL_FALSE, glm::value_ptr(liftedModel));
    }
    if (floorUniforms_.cameraPos >= 0)
        glUniform3fv(floorUniforms_.cameraPos, 1, glm::value_ptr(camPos));
    if (floorUniforms_.albedoMap >= 0)
        glUniform1i(floorUniforms_.albedoMap, 0);
    if (floorUniforms_.heightMap >= 0)
        glUniform1i(floorUniforms_.heightMap, 1);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, floorAlbedoTex_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, floorHeightTex_);

    glBindVertexArray(floorVao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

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

    const auto cacheBasicUniforms = [](Shader& shader, const char* colorName, bool* outLinked = nullptr)
    {
        shader.Bind();
        GLint prog = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
        BasicShaderUniforms u{};
        bool linkedOk = false;
        if (prog != 0)
        {
            const auto id = static_cast<GLuint>(prog);
            GLint linked = 0;
            glGetProgramiv(id, GL_LINK_STATUS, &linked);
            linkedOk = (linked == GL_TRUE);
            if (linkedOk)
            {
                u.view = glGetUniformLocation(id, "view");
                u.projection = glGetUniformLocation(id, "projection");
                u.model = glGetUniformLocation(id, "model");
                u.color = glGetUniformLocation(id, colorName);
            }
        }
        if (outLinked)
            *outLinked = linkedOk;
        return u;
    };
    basicUniforms_ = cacheBasicUniforms(*shader_, "objectColor");
    transparentUniforms_ = cacheBasicUniforms(*transparentShader_, "a_Color");
    if (shadowBoxShader_)
    {
        bool shadowBoxLinked = false;
        shadowBoxUniforms_ = cacheBasicUniforms(*shadowBoxShader_, "objectColor", &shadowBoxLinked);
        if (!shadowBoxLinked)
        {
            std::println(std::cerr, "[tmpBoxing] shadowReceiverBox shader failed to link; falling back to basic box shader.");
            shadowBoxShader_.reset();
            shadowBoxUniforms_ = {};
        }
    }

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
    const glm::mat4 rotateY180 = glm::rotate(glm::mat4{1.0f}, glm::pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f});
    loadProp(wallFortModel_, "assets/props/wall-fort-module.glb", unitCubeFromProp({1.0f, 0.642f, 0.494f}));
    loadProp(wallCoverModel_, "assets/props/wall-cover-module.glb", unitCubeFromProp({1.0f, 0.467f, 0.765f}));
    loadProp(barricadeModel_, "assets/props/barricade-desert.glb", unitCubeFromProp({1.0f, 0.41f, 0.375f}));
    // Chevron points +Z in the file; the lane marks point -Z.
    loadProp(laneMarkerModel_, "assets/props/lane-marker-chevron.glb", rotateY180 * unitCubeFromProp({0.833f, 0.153f, 1.0f}));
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

    initFloorResources();
    propQueue_.reserve(128);
    ghosts_.reserve(32);
    // [render:props] Debris meshes for render::PropDebris. Missing files just skip the debris draw.
    props_ = std::make_unique<render::PropModels>();
    props_->Init([](std::string_view repoRelative) { return resolveRepoPath(repoRelative); });

    glGenVertexArrays(1, &lineVao_);
    glGenBuffers(1, &lineVbo_);
    glBindVertexArray(lineVao_);
    glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    lineCapacity_ = 512;
    glBufferData(GL_ARRAY_BUFFER, sizeof(glm::vec3) * lineCapacity_, nullptr, GL_DYNAMIC_DRAW);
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
    case shared::BoxModelKind::ExplosionCore: return ready(explosionCoreModel_);
    case shared::BoxModelKind::ShockRing: return ready(shockRingModel_);
    case shared::BoxModelKind::DebrisWood: return ready(debrisWoodModel_);
    case shared::BoxModelKind::DebrisConcrete: return ready(debrisConcreteModel_);
    case shared::BoxModelKind::DebrisMetal: return ready(debrisMetalModel_);
    default: return nullptr;
    }
}

void PreviewRenderer::drawPropItemInBatch(
    SandTankModel& model,
    const game::PreviewBoxItem& box,
    const Frustum& frustum,
    const CameraFocusCull& focusCull) const
{
    if (!isWallKind(box.modelKind))
    {
        model.drawStaticInBatch(box.worldMatrix, glm::vec3{1.0f});
        return;
    }

    // Tile wall modules along the long horizontal axis with per-segment frustum and camera-focus culling.
    const glm::vec3 axisX{box.worldMatrix[0]};
    const glm::vec3 axisY{box.worldMatrix[1]};
    const glm::vec3 axisZ{box.worldMatrix[2]};
    const float lengthX = glm::length(axisX);
    const float height = glm::length(axisY);
    const float lengthZ = glm::length(axisZ);
    const bool alongZ = lengthZ > lengthX;
    const float length = alongZ ? lengthZ : lengthX;
    const float segment = std::clamp(height * (box.modelKind == shared::BoxModelKind::WallFort ? 0.75f : 1.1f), 2.4f, 6.0f);
    const int count = std::max(1, static_cast<int>(std::lround(length / segment)));
    const float shrink = 1.0f / static_cast<float>(count);
    const float segX = alongZ ? lengthX : (lengthX * shrink);
    const float segZ = alongZ ? (lengthZ * shrink) : lengthZ;
    const float segRadius = 0.5f * std::sqrt(segX * segX + height * height + segZ * segZ);
    const glm::vec3 boxOrigin{box.worldMatrix[3]};
    const glm::vec3 longAxis = alongZ ? axisZ : axisX;

    const glm::mat4 turn = alongZ
        ? glm::rotate(glm::mat4{1.0f}, glm::half_pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f}) : glm::mat4{1.0f};
    const glm::mat4 segScaleTurn =
        glm::scale(glm::mat4{1.0f}, alongZ ? glm::vec3{1.0f, 1.0f, shrink} : glm::vec3{shrink, 1.0f, 1.0f}) * turn;

    for (int i = 0; i < count; ++i)
    {
        const float offset = -0.5f + (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const glm::vec3 segCenter = boxOrigin + longAxis * offset;
        if (!frustum.intersectsSphere(segCenter, segRadius))
            continue;
        const glm::mat4 local = glm::translate(
            glm::mat4{1.0f},
            alongZ ? glm::vec3{0.0f, 0.0f, offset} : glm::vec3{offset, 0.0f, 0.0f}) * segScaleTurn;
        const glm::mat4 segWorld = box.worldMatrix * local;
        if (focusCull.active && focusCull.blocksMatrix(segWorld))
            continue;
        model.drawStaticInBatch(segWorld, glm::vec3{1.0f});
    }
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
    // A comic knockback also smears the hull (its fast spins are the point of the blur).
    const float target = std::clamp(
        std::max({frame.playerDriveInput, frame.boostRatio, frame.playerComicLaunch, frame.playerAccelBlur}), 0.0f, 1.0f);
    const float rate = target > controlBlend_ ? 12.0f : 6.0f;
    controlBlend_ += (target - controlBlend_) * (1.0f - std::exp(-rate * dt));

    // Hull acceleration (smoothed velocity derivative) thickens the blur; steady cruising stays light.
    const glm::vec3 hullPos{player->pose.bodyWorld[3]};
    if (dt > 1e-4f)
    {
        if (hasMotionVelocity_)
        {
            const glm::vec3 rawVelocity = (hullPos - motionLastPos_) / dt;
            const glm::vec3 smoothed = glm::mix(motionVelocity_, rawVelocity, 1.0f - std::exp(-14.0f * dt));
            const float accel = glm::length(smoothed - motionVelocity_) / dt;
            motionVelocity_ = smoothed;
            const float accelTarget = std::clamp((accel - 3.0f) / 22.0f, 0.0f, 1.0f);
            const float accelRate = accelTarget > accelBoost_ ? 7.0f : 1.6f;
            accelBoost_ += (accelTarget - accelBoost_) * (1.0f - std::exp(-accelRate * dt));
            accelDrive_ = std::max({accelBoost_, std::clamp(frame.playerComicLaunch, 0.0f, 1.0f),
                std::clamp(frame.playerAccelBlur, 0.0f, 1.0f)});
        }
        else
        {
            motionVelocity_ = glm::vec3{0.0f};
            hasMotionVelocity_ = true;
        }
        motionLastPos_ = hullPos;
    }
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
    while (playerMotion_.size() > 40 || motionTime_ - playerMotion_.front().time > 0.26f)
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
    // Acceleration (dash shove, blast launch) scales the jump smear through the same spline.
    const float strength = jumpBlend_ * std::min(1.0f, motionBlurCurve(accelDrive_) * 0.75f + 0.25f)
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

void PreviewRenderer::drawMegaShellBlur(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection)
{
    if (!projectileModel_ || !projectileModel_->ready() || frame.megaShells.empty())
        return;
    // The smear spans the shell's on-screen travel, so it shortens with the trickshot slow but never vanishes.
    constexpr int kEchoes = 6;
    constexpr float kShutterSec = 0.07f;
    const float shutter = kShutterSec * std::max(frame.trickshot.timeScale, 0.35f);
    bool blendOpen = false;
    for (const auto& shell : frame.megaShells)
    {
        if (shell.blur < 0.01f)
            continue;
        if (!blendOpen)
        {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            blendOpen = true;
        }
        // Oldest (farthest back, faintest, slightly swollen) first.
        for (int k = kEchoes; k >= 1; --k)
        {
            const float u = static_cast<float>(k) / static_cast<float>(kEchoes);
            const glm::vec3 position = shell.position - shell.velocity * (shutter * u);
            const float alpha = 0.42f * shell.blur * (1.0f - 0.85f * u);
            const glm::mat4 world = makeShellWorldMatrix(position, shell.velocity)
                * glm::scale(glm::mat4{1.0f}, glm::vec3{kMegaShellScale * (1.0f + 0.25f * u)});
            projectileModel_->drawStatic(world, glm::vec3{0.80f, 0.92f, 1.45f}, view, projection, alpha);
        }
    }
    if (blendOpen)
    {
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
}

void PreviewRenderer::draw(const game::PreviewFrame& frame, const glm::mat4& view, const glm::mat4& projection)
{
    if (!initialized_ || !shader_ || !cubeModel_)
        return;

    const Frustum frustum = Frustum::fromViewProjection(projection * view);
    const bool ghostPassActive = transparentShader_ && frame.hasZoomSubject && frame.zoomAlphaFade > 0.01f;
    const float ghostAlpha = glm::mix(1.0f, 0.14f, glm::clamp(frame.zoomAlphaFade, 0.0f, 1.0f));
    const bool tankGlbReady = (tankModel_ && tankModel_->ready());
    const bool hoverGlbReady = (hoverEnemyModel_ && hoverEnemyModel_->ready());
    const bool projectileGlbReady = (projectileModel_ && projectileModel_->ready());
    const bool hasDedicatedFloor = floorReady();
    auto& meshes = cubeModel_->Meshes();

    const auto resolveRigModel = [&](shared::TankModelKind kind) -> SandTankModel*
    {
        if ((kind == shared::TankModelKind::HoverEnemy || kind == shared::TankModelKind::HoverEnemyHeavy)
            && hoverGlbReady)
            return hoverEnemyModel_.get();
        if (tankGlbReady)
            return tankModel_.get();
        return nullptr;
    };

    const bool rampModelReady = rampModel_ && rampModel_->ready();
    // Items that must not fall back to the plain box: the ramp footprint (only meaningful as a model)
    // and the deck/support boxes once the ramp model replaces them.
    const auto hiddenWithoutModel = [&](const game::PreviewBoxItem& box) {
        return (box.modelKind == shared::BoxModelKind::ShockRing && !propModelFor(box.modelKind))
            || (box.modelKind == shared::BoxModelKind::Ramp && !rampModelReady)
            || (box.modelKind == shared::BoxModelKind::RampPart && rampModelReady);
    };

    const glm::vec3 camPos{glm::inverse(view)[3]};
    const CameraFocusCull focusCull{
        frame.hasCameraFocus,
        camPos,
        frame.cameraFocusPos,
        std::max(frame.cameraFocusRadius, 0.0f),
        view,
        projection};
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
        if (!boxMatrixToOBB(box.worldMatrix, bounds))
            return false;
        return occludesTarget(bounds);
    };
    const auto hullOccludes = [&](const game::PreviewTankItem& tank) {
        return !tank.isZoomTarget && occludesTarget(tank.pose.bodyOBB);
    };
    const auto isReplacedByModel = [&](const game::PreviewBoxItem& box) {
        return (box.tankFallback && resolveRigModel(box.fallbackTankKind) != nullptr)
            || (box.modelKind == shared::BoxModelKind::ProjectileFallback && projectileGlbReady)
            || hiddenWithoutModel(box);
    };

    // Pass 1: Opaque geometry (floor plane, tanks, batched props, projectiles, fallback boxes).
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    int floorTileBoxes = 0;
    int floorPlanesDrawn = 0;
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (!box.wireframe && box.modelKind == shared::BoxModelKind::FloorTile)
        {
            ++floorTileBoxes;
            if (hasDedicatedFloor)
            {
                drawFloorPlane(box, view, projection, camPos);
                ++floorPlanesDrawn;
            }
        }
    }
    if (!floorDiagLogged_)
    {
        floorDiagLogged_ = true;
        std::println(
            "[tmpBoxing] Floor diag | vs={} fs={} linked={} prog={} | albedo={} ({}x{}) height={} ({}x{}) | ready={} floorTiles={} drawn={} | shadowEnabled={}",
            floorVsPath_,
            floorFsPath_,
            floorShaderLinked_,
            floorProgram_,
            floorAlbedoTex_,
            floorAlbedoSize_.x,
            floorAlbedoSize_.y,
            floorHeightTex_,
            floorHeightSize_.x,
            floorHeightSize_.y,
            hasDedicatedFloor,
            floorTileBoxes,
            floorPlanesDrawn,
            render::MainLightShadow().Enabled());
    }

    if (!frame.tanks.empty())
    {
        SandTankModel* const tankRigs[2]{tankModel_.get(), hoverEnemyModel_.get()};
        for (SandTankModel* rig : tankRigs)
        {
            if (!rig || !rig->ready())
                continue;
            bool batchOpen = false;
            for (const game::PreviewTankItem& tank : frame.tanks)
            {
                if (resolveRigModel(tank.modelKind) != rig)
                    continue;
                const float modelScale = sandTankScaleFor(tank);
                const float cullRadius = tank.boundingRadius * std::max(modelScale, 1.0f) * 1.35f;
                if (cullRadius > 0.0f && !frustum.intersectsSphere(tank.worldCenter, cullRadius))
                    continue;
                if (!batchOpen)
                {
                    rig->beginBatch(view, projection, 1.0f);
                    batchOpen = true;
                }
                const auto filter = hullOccludes(tank) ? TankRenderFilter::UpperOnly : TankRenderFilter::All;
                rig->drawInBatch(
                    tank.pose,
                    tank.tint,
                    1.0f,
                    filter,
                    tank.redOverlayAlpha,
                    modelScale,
                    !tank.isPlayer);
            }
            if (batchOpen)
                rig->endBatch();
        }
    }

    propQueue_.clear();
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe)
            continue;
        SandTankModel* model = propModelFor(box.modelKind);
        if (!model)
            continue;
        if (box.boundingRadius > 0.0f && !frustum.intersectsSphere(box.worldCenter, box.boundingRadius))
            continue;
        if (!isWallKind(box.modelKind) && focusCull.blocksBox(box))
            continue;
        if (boxOccludes(box))
            continue;
        propQueue_.push_back({model, &box});
    }
    std::sort(propQueue_.begin(), propQueue_.end(),
        [](const PropDrawEntry& a, const PropDrawEntry& b) { return a.model < b.model; });
    for (std::size_t i = 0; i < propQueue_.size(); )
    {
        SandTankModel* model = propQueue_[i].model;
        model->beginBatch(view, projection, 1.0f);
        while (i < propQueue_.size() && propQueue_[i].model == model)
        {
            drawPropItemInBatch(*model, *propQueue_[i].box, frustum, focusCull);
            ++i;
        }
        model->endBatch();
    }

    // [render:props] Flying Meshy debris from render::PropDebris (blasts, tank hits, wall chips).
    if (props_ && propDebris_)
        propDebris_->Draw(*props_, view, projection);

    if (projectileGlbReady && !frame.shells.empty())
    {
        bool shellBatchOpen = false;
        for (const shared::ShellView& shell : frame.shells)
        {
            if (!frustum.intersectsSphere(shell.position, 0.5f))
                continue;
            if (!shellBatchOpen)
            {
                projectileModel_->beginBatch(view, projection, 1.0f);
                shellBatchOpen = true;
            }
            projectileModel_->drawStaticInBatch(makeShellWorldMatrix(shell.position, shell.velocity), glm::vec3{1.0f});
        }
        if (shellBatchOpen)
            projectileModel_->endBatch();
    }
    if (projectileGlbReady && !frame.megaShells.empty())
    {
        projectileModel_->beginBatch(view, projection, 1.0f);
        for (const auto& shell : frame.megaShells)
            projectileModel_->drawStaticInBatch(
                makeShellWorldMatrix(shell.position, shell.velocity) * glm::scale(glm::mat4{1.0f}, glm::vec3{kMegaShellScale}),
                glm::vec3{0.75f, 0.88f, 1.25f});
        projectileModel_->endBatch();
    }

    // [render:shadow] opaque boxes use the shadow receiver shader (same uniforms as uniformColor)
    Shader& opaqueBoxShader = shadowBoxShader_ ? *shadowBoxShader_ : *shader_;
    const BasicShaderUniforms& opaqueUniforms = shadowBoxShader_ ? shadowBoxUniforms_ : basicUniforms_;
    opaqueBoxShader.Bind();
    if (opaqueUniforms.view >= 0)
        glUniformMatrix4fv(opaqueUniforms.view, 1, GL_FALSE, glm::value_ptr(view));
    if (opaqueUniforms.projection >= 0)
        glUniformMatrix4fv(opaqueUniforms.projection, 1, GL_FALSE, glm::value_ptr(projection));
    render::MainLightShadow().ApplyUniforms();

    bool wireActive = false;
    const glm::mat4 floorSlabLower =
        glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.02f, 0.0f}) *
        glm::scale(glm::mat4{1.0f}, glm::vec3{1.0f, 0.96f, 1.0f});
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (isReplacedByModel(box) || (!box.wireframe && propModelFor(box.modelKind) != nullptr))
            continue;
        if (box.modelKind != shared::BoxModelKind::FloorTile
            && box.boundingRadius > 0.0f
            && !frustum.intersectsSphere(box.worldCenter, box.boundingRadius))
            continue;
        if (focusCull.blocksBox(box))
            continue;
        if (boxOccludes(box))
            continue;

        if (box.wireframe != wireActive)
        {
            glPolygonMode(GL_FRONT_AND_BACK, box.wireframe ? GL_LINE : GL_FILL);
            wireActive = box.wireframe;
        }

        // Keep floor slab sides visible below the dedicated sand top plane without Z-fighting.
        const glm::mat4 modelMat = (box.modelKind == shared::BoxModelKind::FloorTile && hasDedicatedFloor)
            ? (box.worldMatrix * floorSlabLower)
            : box.worldMatrix;
        if (opaqueUniforms.model >= 0)
            glUniformMatrix4fv(opaqueUniforms.model, 1, GL_FALSE, glm::value_ptr(modelMat));
        if (opaqueUniforms.color >= 0)
            glUniform3fv(opaqueUniforms.color, 1, glm::value_ptr(box.color));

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
    const float blurWeight = std::clamp(frame.motionBlurWeight, 0.0f, 1.0f);
    if (tankGlbReady && playerMotion_.size() > 1 && controlBlend_ > 0.02f && blurWeight >= 0.01f
        && frame.matchOutcome == shared::MatchOutcome::Playing)
    {
        const auto& now = playerMotion_.back().pose;
        const float lock = frame.hasZoomSubject ? frame.zoomAlphaFade : 0.0f;
        const float comic = std::clamp(frame.playerComicLaunch, 0.0f, 1.0f);
        const float dash = std::max(std::clamp(frame.boostRatio, 0.0f, 1.0f), comic);
        const glm::vec3 driveTint = glm::mix(glm::vec3{0.84f, 0.94f, 1.10f}, glm::vec3{0.55f, 1.05f, 1.55f}, dash);
        // Comic knockback echoes are HDR-bright (above the bloom threshold) so the existing bloom pass
        // turns the spin trail into a warm glow without touching render::Bloom settings.
        const glm::vec3 comicGlow{2.6f, 1.75f, 0.85f};
        const glm::vec3 motionTint = glm::mix(glm::mix(driveTint, comicGlow, comic), glm::vec3{1.35f, 0.28f, 0.23f}, lock);
        // Oldest first so nearer copies draw over the faint tail. Dash adds three longer echoes.
        static constexpr float kAges[]{0.200f, 0.160f, 0.122f, 0.090f, 0.058f, 0.030f};
        const std::size_t firstAge = std::max(dash, accelDrive_) > 0.15f ? 0 : 3;
        bool echoBatchOpen = false;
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
            const float strength = controlBlend_ * blurWeight
                * std::clamp((shift - 0.13f) * 0.68f + (turn + roll) * 2.6f, 0.0f, 1.0f);
            // Plain driving stays faint (12%); dash or knockback acceleration ramps it up to 170% (spline).
            const float intensity = motionBlurCurve(accelDrive_);
            const float baseAlpha = std::min(0.65f, glm::mix(0.22f - age * 1.55f, 0.42f - age * 1.6f, dash) * intensity);
            if (strength > 0.03f && baseAlpha > 0.0f)
            {
                if (!echoBatchOpen)
                {
                    glEnable(GL_BLEND);
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                    glDepthMask(GL_FALSE);
                    tankModel_->beginBatch(view, projection, baseAlpha * strength, lock * 0.34f);
                    echoBatchOpen = true;
                }
                // Echo the hull path only: keep the turret at the current aim relative to the past hull,
                // so mouse-driven turret swings do not leave overlapping upper/hull copies.
                game::TankPose echo = past->pose;
                const glm::mat4 hullDelta = past->pose.bodyWorld * glm::inverse(now.bodyWorld);
                echo.turretWorld = hullDelta * now.turretWorld;
                echo.barrelWorld = hullDelta * now.barrelWorld;
                tankModel_->drawInBatch(
                    echo,
                    motionTint,
                    baseAlpha * strength,
                    TankRenderFilter::All,
                    lock * 0.34f,
                    1.0f,
                    false);
            }
        }
        if (echoBatchOpen)
        {
            tankModel_->endBatch();
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
    }

    drawJumpBlur(frame, view, projection);
    drawMegaShellBlur(frame, view, projection);

    // Pass 2: Only ray occluders blend, far to near, with depth testing and no depth writes.
    if (ghostPassActive && transparentShader_)
    {
        const auto depth = [&](const glm::vec3& position) { return -(view * glm::vec4{position, 1.0f}).z; };
        ghosts_.clear();
        for (const game::PreviewTankItem& tank : frame.tanks)
            if (resolveRigModel(tank.modelKind) && hullOccludes(tank))
                ghosts_.push_back({depth(tank.pose.bodyOBB.center), &tank, nullptr});
        for (const game::PreviewBoxItem& box : frame.boxes)
        {
            const bool tiledWall = isWallKind(box.modelKind) && propModelFor(box.modelKind) != nullptr;
            if (!isReplacedByModel(box) && (tiledWall || !focusCull.blocksBox(box)) && boxOccludes(box))
                ghosts_.push_back({depth(box.worldCenter), nullptr, &box});
        }
        std::stable_sort(ghosts_.begin(), ghosts_.end(),
            [](const GhostEntry& a, const GhostEntry& b) { return a.depth > b.depth; });

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (const GhostEntry& ghost : ghosts_)
        {
            if (ghost.tank)
            {
                const auto& tank = *ghost.tank;
                if (SandTankModel* rig = resolveRigModel(tank.modelKind))
                {
                    rig->draw(
                        tank.pose,
                        tank.tint,
                        view,
                        projection,
                        ghostAlpha,
                        TankRenderFilter::HullOnly,
                        tank.redOverlayAlpha,
                        sandTankScaleFor(tank));
                }
            }
            else if (SandTankModel* model = propModelFor(ghost.box->modelKind))
            {
                model->beginBatch(view, projection, ghostAlpha);
                drawPropItemInBatch(*model, *ghost.box, frustum, focusCull);
                model->endBatch();
            }
            else
            {
                transparentShader_->Bind();
                if (transparentUniforms_.view >= 0)
                    glUniformMatrix4fv(transparentUniforms_.view, 1, GL_FALSE, glm::value_ptr(view));
                if (transparentUniforms_.projection >= 0)
                    glUniformMatrix4fv(transparentUniforms_.projection, 1, GL_FALSE, glm::value_ptr(projection));
                if (transparentUniforms_.model >= 0)
                    glUniformMatrix4fv(transparentUniforms_.model, 1, GL_FALSE, glm::value_ptr(ghost.box->worldMatrix));
                if (transparentUniforms_.color >= 0)
                {
                    const glm::vec4 color{ghost.box->color, ghostAlpha};
                    glUniform4fv(transparentUniforms_.color, 1, glm::value_ptr(color));
                }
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
        if (basicUniforms_.view >= 0)
            glUniformMatrix4fv(basicUniforms_.view, 1, GL_FALSE, glm::value_ptr(view));
        if (basicUniforms_.projection >= 0)
            glUniformMatrix4fv(basicUniforms_.projection, 1, GL_FALSE, glm::value_ptr(projection));
        const glm::mat4 identity{1.0f};
        if (basicUniforms_.model >= 0)
            glUniformMatrix4fv(basicUniforms_.model, 1, GL_FALSE, glm::value_ptr(identity));

        // One upload for every line, then one draw per color run (was one upload + one draw per line).
        const auto& lines = frame.lines;
        lineOrder_.resize(lines.size());
        for (std::size_t i = 0; i < lines.size(); ++i)
            lineOrder_[i] = i;
        const auto colorLess = [](const glm::vec3& a, const glm::vec3& b) {
            return a.x != b.x ? a.x < b.x : (a.y != b.y ? a.y < b.y : a.z < b.z);
        };
        std::stable_sort(lineOrder_.begin(), lineOrder_.end(),
            [&](std::size_t a, std::size_t b) { return colorLess(lines[a].color, lines[b].color); });
        linePoints_.clear();
        linePoints_.reserve(lines.size() * 2);
        for (const std::size_t i : lineOrder_)
        {
            linePoints_.push_back(lines[i].a);
            linePoints_.push_back(lines[i].b);
        }

        glBindVertexArray(lineVao_);
        glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
        if (linePoints_.size() > lineCapacity_)
            lineCapacity_ = std::max(linePoints_.size(), lineCapacity_ * 2);
        // Orphan the buffer each frame so the driver never waits on last frame's draw.
        glBufferData(GL_ARRAY_BUFFER, sizeof(glm::vec3) * lineCapacity_, nullptr, GL_DYNAMIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(glm::vec3) * linePoints_.size(), linePoints_.data());
        std::size_t runStart = 0;
        while (runStart < lineOrder_.size())
        {
            const glm::vec3 color = lines[lineOrder_[runStart]].color;
            std::size_t runEnd = runStart + 1;
            while (runEnd < lineOrder_.size() && lines[lineOrder_[runEnd]].color == color)
                ++runEnd;
            if (basicUniforms_.color >= 0)
                glUniform3fv(basicUniforms_.color, 1, glm::value_ptr(color));
            glDrawArrays(GL_LINES, static_cast<GLint>(runStart * 2), static_cast<GLsizei>((runEnd - runStart) * 2));
            runStart = runEnd;
        }
        glBindVertexArray(0);
    }
}

// [render:shadow] begin: shadow casters for render::ShadowMap::RenderDepthPass
void PreviewRenderer::drawShadowCasters(const game::PreviewFrame& frame, const glm::mat4& lightView, const glm::mat4& lightProjection)
{
    if (!initialized_ || !shader_ || !cubeModel_)
        return;

    const Frustum frustum = Frustum::fromViewProjection(lightProjection * lightView);
    const CameraFocusCull noFocusCull{};
    const bool tankGlbReady = (tankModel_ && tankModel_->ready());
    const bool hoverGlbReady = (hoverEnemyModel_ && hoverEnemyModel_->ready());
    const auto resolveRigModel = [&](shared::TankModelKind kind) -> SandTankModel*
    {
        if ((kind == shared::TankModelKind::HoverEnemy || kind == shared::TankModelKind::HoverEnemyHeavy)
            && hoverGlbReady)
            return hoverEnemyModel_.get();
        if (tankGlbReady)
            return tankModel_.get();
        return nullptr;
    };

    if (!frame.tanks.empty())
    {
        SandTankModel* const tankRigs[2]{tankModel_.get(), hoverEnemyModel_.get()};
        for (SandTankModel* rig : tankRigs)
        {
            if (!rig || !rig->ready())
                continue;
            bool batchOpen = false;
            for (const game::PreviewTankItem& tank : frame.tanks)
            {
                if (resolveRigModel(tank.modelKind) != rig)
                    continue;
                const float modelScale = sandTankScaleFor(tank);
                const float cullRadius = tank.boundingRadius * std::max(modelScale, 1.0f) * 1.35f;
                if (cullRadius > 0.0f && !frustum.intersectsSphere(tank.worldCenter, cullRadius))
                    continue;
                if (!batchOpen)
                {
                    rig->beginBatch(lightView, lightProjection, 1.0f);
                    batchOpen = true;
                }
                rig->drawInBatch(
                    tank.pose,
                    glm::vec3{1.0f},
                    1.0f,
                    TankRenderFilter::All,
                    0.0f,
                    modelScale);
            }
            if (batchOpen)
                rig->endBatch();
        }
    }

    propQueue_.clear();
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe || isShadowSkipped(box.modelKind))
            continue;
        SandTankModel* model = propModelFor(box.modelKind);
        if (!model)
            continue;
        if (box.boundingRadius > 0.0f && !frustum.intersectsSphere(box.worldCenter, box.boundingRadius))
            continue;
        propQueue_.push_back({model, &box});
    }
    std::sort(propQueue_.begin(), propQueue_.end(),
        [](const PropDrawEntry& a, const PropDrawEntry& b) { return a.model < b.model; });
    for (std::size_t i = 0; i < propQueue_.size(); )
    {
        SandTankModel* model = propQueue_[i].model;
        model->beginBatch(lightView, lightProjection, 1.0f);
        while (i < propQueue_.size() && propQueue_[i].model == model)
        {
            drawPropItemInBatch(*model, *propQueue_[i].box, frustum, noFocusCull);
            ++i;
        }
        model->endBatch();
    }

    // [render:props] Flying debris casts shadows too.
    if (props_ && propDebris_)
        propDebris_->Draw(*props_, lightView, lightProjection);

    const bool rampModelReady = rampModel_ && rampModel_->ready();
    bool boxShaderBound = false;
    for (const game::PreviewBoxItem& box : frame.boxes)
    {
        if (box.wireframe || isShadowSkipped(box.modelKind)
            || (box.tankFallback && resolveRigModel(box.fallbackTankKind) != nullptr))
            continue;
        if (propModelFor(box.modelKind) != nullptr ||
            (box.modelKind == shared::BoxModelKind::Ramp && !rampModelReady) ||
            (box.modelKind == shared::BoxModelKind::RampPart && rampModelReady))
            continue;
        if (box.boundingRadius > 0.0f && !frustum.intersectsSphere(box.worldCenter, box.boundingRadius))
            continue;
        if (!boxShaderBound)
        {
            shader_->Bind();
            if (basicUniforms_.view >= 0)
                glUniformMatrix4fv(basicUniforms_.view, 1, GL_FALSE, glm::value_ptr(lightView));
            if (basicUniforms_.projection >= 0)
                glUniformMatrix4fv(basicUniforms_.projection, 1, GL_FALSE, glm::value_ptr(lightProjection));
            boxShaderBound = true;
        }
        if (basicUniforms_.model >= 0)
            glUniformMatrix4fv(basicUniforms_.model, 1, GL_FALSE, glm::value_ptr(box.worldMatrix));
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
    if (floorVbo_ != 0)
    {
        glDeleteBuffers(1, &floorVbo_);
        floorVbo_ = 0;
    }
    if (floorVao_ != 0)
    {
        glDeleteVertexArrays(1, &floorVao_);
        floorVao_ = 0;
    }
    if (floorAlbedoTex_ != 0)
    {
        glDeleteTextures(1, &floorAlbedoTex_);
        floorAlbedoTex_ = 0;
    }
    if (floorHeightTex_ != 0)
    {
        glDeleteTextures(1, &floorHeightTex_);
        floorHeightTex_ = 0;
    }
    if (floorProgram_ != 0)
    {
        glDeleteProgram(floorProgram_);
        floorProgram_ = 0;
    }
    floorUniforms_ = {};
    floorVsPath_.clear();
    floorFsPath_.clear();
    floorShaderLinked_ = false;
    floorAlbedoSize_ = glm::ivec2{0};
    floorHeightSize_ = glm::ivec2{0};
    floorDiagLogged_ = false;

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
    propQueue_.clear();
    ghosts_.clear();
    debrisMetalModel_.reset();
    debrisConcreteModel_.reset();
    debrisWoodModel_.reset();
    shockRingModel_.reset();
    explosionCoreModel_.reset();
    laneMarkerModel_.reset();
    rampModel_.reset();
    barricadeModel_.reset();
    wallCoverModel_.reset();
    wallFortModel_.reset();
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
    basicUniforms_ = {};
    transparentUniforms_ = {};
    shadowBoxUniforms_ = {};
    initialized_ = false;
}
} // namespace tmpBoxing
