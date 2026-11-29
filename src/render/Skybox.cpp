#include "render/Skybox.h"

#include <Shader.h>
#include <gl/glew.h>
#include <glm/gtc/matrix_transform.hpp>
#include <stb/stb_image.h> // STB_IMAGE_IMPLEMENTATION lives in the framework Model.cpp.

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <print>
#include <string_view>
#include <vector>

namespace render
{
namespace
{
// Resolve paths whether running from the repo root (VS debug) or build/<Platform>/<Config>.
// (Same rule as tmpBoxing::resolveRepoPath, duplicated so render doesn't depend on tmpBoxing.)
std::filesystem::path resolvePath(std::string_view repoRelative)
{
    const std::filesystem::path rel = std::filesystem::path{repoRelative}.lexically_normal();
    std::error_code ec{};
    if (std::filesystem::exists(rel, ec))
        return rel;
    const std::filesystem::path fromBuild = (std::filesystem::path{"../../.."} / rel).lexically_normal();
    ec.clear();
    if (std::filesystem::exists(fromBuild, ec))
        return fromBuild;
    return rel;
}

// GL_TEXTURE_CUBE_MAP_POSITIVE_X + i order: +X, -X, +Y, -Y, +Z, -Z
constexpr std::array<std::string_view, 6> kFaceNames{"right", "left", "up", "down", "front", "back"};
constexpr std::array<std::string_view, 3> kExtensions{".png", ".jpg", ".jpeg"};

// 1st: team assets folder (committed). 2nd: framework skybox (local only, gitignored).
constexpr std::array<std::string_view, 2> kSearchFolders{
    "assets/skybox",
    "framework/local/ComputerGraphics/ComputerGraphics/data/skybox"};

// Unit cube (36 verts). Viewed from inside, so culling is off.
constexpr float kCubeVertices[] = {
    -1.0f,  1.0f, -1.0f,  -1.0f, -1.0f, -1.0f,   1.0f, -1.0f, -1.0f,
     1.0f, -1.0f, -1.0f,   1.0f,  1.0f, -1.0f,  -1.0f,  1.0f, -1.0f,

    -1.0f, -1.0f,  1.0f,  -1.0f, -1.0f, -1.0f,  -1.0f,  1.0f, -1.0f,
    -1.0f,  1.0f, -1.0f,  -1.0f,  1.0f,  1.0f,  -1.0f, -1.0f,  1.0f,

     1.0f, -1.0f, -1.0f,   1.0f, -1.0f,  1.0f,   1.0f,  1.0f,  1.0f,
     1.0f,  1.0f,  1.0f,   1.0f,  1.0f, -1.0f,   1.0f, -1.0f, -1.0f,

    -1.0f, -1.0f,  1.0f,  -1.0f,  1.0f,  1.0f,   1.0f,  1.0f,  1.0f,
     1.0f,  1.0f,  1.0f,   1.0f, -1.0f,  1.0f,  -1.0f, -1.0f,  1.0f,

    -1.0f,  1.0f, -1.0f,   1.0f,  1.0f, -1.0f,   1.0f,  1.0f,  1.0f,
     1.0f,  1.0f,  1.0f,  -1.0f,  1.0f,  1.0f,  -1.0f,  1.0f, -1.0f,

    -1.0f, -1.0f, -1.0f,  -1.0f, -1.0f,  1.0f,   1.0f, -1.0f, -1.0f,
     1.0f, -1.0f, -1.0f,  -1.0f, -1.0f,  1.0f,   1.0f, -1.0f,  1.0f};

void setCubemapParams()
{
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
}

// Direction for texel (u,v in [-1,1]) on face i, per the OpenGL cubemap convention.
glm::vec3 cubemapDirection(int face, float u, float v)
{
    switch (face)
    {
    case 0: return {1.0f, -v, -u};  // +X
    case 1: return {-1.0f, -v, u};  // -X
    case 2: return {u, 1.0f, v};    // +Y
    case 3: return {u, -1.0f, -v};  // -Y
    case 4: return {u, -v, 1.0f};   // +Z
    default: return {-u, -v, -1.0f}; // -Z
    }
}
} // namespace

Skybox::Skybox() = default;
Skybox::~Skybox() = default;

bool Skybox::init()
{
    if (initialized_)
        return true;

    const std::string vsPath = resolvePath("assets/shaders/skybox.vs").string();
    const std::string fsPath = resolvePath("assets/shaders/skybox.fs").string();
    shader_ = std::make_unique<Shader>(vsPath, fsPath);

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kCubeVertices), kCubeVertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(float) * 3, nullptr);
    glBindVertexArray(0);

    bool loaded = false;
    for (std::string_view folder : kSearchFolders)
    {
        if (loadCubemapFromFolder(resolvePath(folder).string()))
        {
            std::println("[render::Skybox] cubemap loaded from {}", folder);
            loaded = true;
            break;
        }
    }
    if (!loaded)
    {
        createGradientCubemap();
        std::println("[render::Skybox] no cubemap images found -> using generated gradient (put right/left/up/down/front/back.png in assets/skybox/)");
    }
    usingPlaceholder_ = !loaded;

    initialized_ = true;
    return true;
}

bool Skybox::loadCubemapFromFolder(const std::string& folder)
{
    // Find all 6 face paths first; skip this folder if any is missing.
    std::array<std::string, 6> paths{};
    for (size_t i = 0; i < kFaceNames.size(); ++i)
    {
        for (std::string_view ext : kExtensions)
        {
            std::filesystem::path p = std::filesystem::path{folder} / (std::string{kFaceNames[i]} + std::string{ext});
            std::error_code ec{};
            if (std::filesystem::exists(p, ec))
            {
                paths[i] = p.string();
                break;
            }
        }
        if (paths[i].empty())
            return false;
    }

    unsigned int tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    // Cubemaps must not be flipped (stb flag is global, so set it explicitly).
    stbi_set_flip_vertically_on_load(false);
    for (size_t i = 0; i < paths.size(); ++i)
    {
        int w = 0, h = 0, n = 0;
        unsigned char* data = stbi_load(paths[i].c_str(), &w, &h, &n, 3);
        if (data == nullptr)
        {
            std::println("[render::Skybox] failed to load {}", paths[i]);
            glDeleteTextures(1, &tex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            return false;
        }
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(i), 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, data);
        stbi_image_free(data);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    setCubemapParams();
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    cubemap_ = tex;
    return true;
}

void Skybox::createGradientCubemap()
{
    // Fallback sky: deep blue top, pale blue horizon, dark sand bottom.
    constexpr int kSize = 64;
    const glm::vec3 zenith{0.18f, 0.36f, 0.72f};
    const glm::vec3 horizon{0.72f, 0.82f, 0.92f};
    const glm::vec3 ground{0.30f, 0.26f, 0.20f};

    glGenTextures(1, &cubemap_);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    std::vector<unsigned char> pixels(kSize * kSize * 3);
    for (int face = 0; face < 6; ++face)
    {
        for (int y = 0; y < kSize; ++y)
        {
            for (int x = 0; x < kSize; ++x)
            {
                const float u = (x + 0.5f) / kSize * 2.0f - 1.0f;
                const float v = (y + 0.5f) / kSize * 2.0f - 1.0f;
                const float up = glm::normalize(cubemapDirection(face, u, v)).y; // -1..1
                glm::vec3 c = (up >= 0.0f)
                    ? glm::mix(horizon, zenith, std::pow(up, 0.6f))
                    : glm::mix(horizon, ground, std::min(1.0f, -up * 4.0f));
                const int idx = (y * kSize + x) * 3;
                pixels[idx + 0] = static_cast<unsigned char>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f);
                pixels[idx + 1] = static_cast<unsigned char>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f);
                pixels[idx + 2] = static_cast<unsigned char>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f);
            }
        }
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGB, kSize, kSize, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    setCubemapParams();
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
}

void Skybox::draw(const glm::mat4& view, const glm::mat4& projection)
{
    if (!initialized_ || !enabled_ || cubemap_ == 0)
        return;

    // Save GL state so other passes are unaffected.
    GLint prevDepthFunc = GL_LESS;
    GLboolean prevDepthMask = GL_TRUE;
    const GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
    const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
    glGetIntegerv(GL_DEPTH_FUNC, &prevDepthFunc);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);

    // Strip view translation so the sky stays at infinity.
    const glm::mat4 rotationOnlyView = glm::mat4{glm::mat3{view}};
    const glm::mat4 skyRotation = glm::rotate(glm::mat4{1.0f}, yawRad_, glm::vec3{0.0f, 1.0f, 0.0f});

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL); // Shader sets z = w -> depth 1.0, passes even when equal to the cleared 1.0.
    glDepthMask(GL_FALSE);  // No depth write, so later objects always draw in front.
    glDisable(GL_CULL_FACE);

    shader_->Bind();
    shader_->SetUniform("view", rotationOnlyView * skyRotation);
    shader_->SetUniform("projection", projection);
    shader_->SetUniform("skybox", 0);
    shader_->SetUniform("intensity", intensity_);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap_);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 36);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    // Restore state.
    glDepthMask(prevDepthMask);
    glDepthFunc(static_cast<GLenum>(prevDepthFunc));
    if (prevCull)
        glEnable(GL_CULL_FACE);
    if (!prevDepthTest)
        glDisable(GL_DEPTH_TEST);
}

void Skybox::shutdown()
{
    if (cubemap_ != 0)
        glDeleteTextures(1, &cubemap_);
    if (vbo_ != 0)
        glDeleteBuffers(1, &vbo_);
    if (vao_ != 0)
        glDeleteVertexArrays(1, &vao_);
    cubemap_ = vbo_ = vao_ = 0;
    shader_.reset();
    initialized_ = false;
}
} // namespace render
