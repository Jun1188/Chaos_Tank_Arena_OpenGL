#pragma once

#include "game/TankEntity.h"

#include <Mesh.h>
#include <string>
#include <vector>

struct aiNode;
struct aiScene;

namespace tmpBoxing
{
enum class TankRenderFilter : std::uint8_t
{
    All = 0,
    BarrelOnly,
    NonBarrelOnly,
    UpperOnly,
    HullOnly,
};

// Rigid GLB preview adapter. GPU resources stay outside the game module.
class SandTankModel
{
public:
    SandTankModel() = default;
    ~SandTankModel();
    SandTankModel(const SandTankModel&) = delete;
    SandTankModel& operator=(const SandTankModel&) = delete;
    bool load(const std::string& path, const std::string& vertexPath, const std::string& fragmentPath);
    bool loadHoverEnemy(const std::string& path, const std::string& vertexPath, const std::string& fragmentPath);
    bool loadStaticProp(
        const std::string& path,
        const std::string& vertexPath,
        const std::string& fragmentPath,
        const glm::mat4& localRootTransform = glm::mat4{1.0f});
    bool ready() const { return program_ != 0 && !nodes_.empty(); }
    void setParallaxEnabled(bool enabled) { parallaxEnabled_ = enabled; }
    void draw(const game::TankPose& pose, const glm::vec3& tint,
        const glm::mat4& view, const glm::mat4& projection,
        float alpha = 1.0f, TankRenderFilter filter = TankRenderFilter::All, float redOverlayAlpha = 0.0f);
    void drawStatic(const glm::mat4& worldMatrix, const glm::vec3& tint,
        const glm::mat4& view, const glm::mat4& projection,
        float alpha = 1.0f, float redOverlayAlpha = 0.0f);

private:
    enum class RigMode : std::uint8_t
    {
        SandTank = 0,
        HoverEnemy,
        StaticProp,
    };

    struct Part
    {
        Mesh mesh;
        glm::vec3 color{1.0f};
        unsigned int baseTexture{0};
    };

    struct Node
    {
        int parent{-1};
        glm::mat4 local{1.0f};
        std::string name{};
        bool upperAssembly{};
        std::vector<Part> parts{};
    };

    bool buildProgram(const std::string& vertexPath, const std::string& fragmentPath);
    void releaseGpu();
    void appendNode(const aiNode& node, const aiScene& scene, int parent);
    RigMode rigMode_{RigMode::SandTank};
    bool parallaxEnabled_{false};
    glm::mat4 localRootTransform_{1.0f};
    unsigned int program_{0};
    unsigned int fallbackWhiteTex_{0};
    std::vector<unsigned int> ownedTextures_{};
    std::vector<Node> nodes_{};
    std::vector<glm::mat4> worlds_{};
};
} // namespace tmpBoxing
