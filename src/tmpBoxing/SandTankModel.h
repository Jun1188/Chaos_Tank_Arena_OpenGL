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
    void beginBatch(
        const glm::mat4& view,
        const glm::mat4& projection,
        float alpha = 1.0f,
        float redOverlayAlpha = 0.0f);
    void drawInBatch(
        const game::TankPose& pose,
        const glm::vec3& tint,
        float alpha = 1.0f,
        TankRenderFilter filter = TankRenderFilter::All,
        float redOverlayAlpha = 0.0f,
        float modelScale = 1.0f,
        bool allowRecolor = true);
    void drawStaticInBatch(const glm::mat4& worldMatrix, const glm::vec3& tint);
    void endBatch();
    void draw(const game::TankPose& pose, const glm::vec3& tint,
        const glm::mat4& view, const glm::mat4& projection,
        float alpha = 1.0f, TankRenderFilter filter = TankRenderFilter::All, float redOverlayAlpha = 0.0f,
        float modelScale = 1.0f);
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
    enum class NodeRole : std::uint8_t
    {
        Other = 0,
        Turret,
        Barrel,
        RoadWheelL,
        RoadWheelR,
    };

    struct UniformLocations
    {
        int view{-1};
        int projection{-1};
        int model{-1};
        int objectColor{-1};
        int objectAlpha{-1};
        int baseMap{-1};
        int hasBaseMap{-1};
        int redOverlayAlpha{-1};
    };

    struct Part
    {
        Mesh mesh;
        glm::vec3 color{1.0f};
        unsigned int baseTexture{0};
        unsigned int grayTexture{0};
    };

    struct Node
    {
        int parent{-1};
        glm::mat4 local{1.0f};
        std::string name{};
        NodeRole role{NodeRole::Other};
        bool upperAssembly{};
        std::vector<Part> parts{};
    };

    bool buildProgram(const std::string& vertexPath, const std::string& fragmentPath);
    void releaseGpu();
    void appendNode(const aiNode& node, const aiScene& scene, int parent);
    RigMode rigMode_{RigMode::SandTank};
    glm::mat4 localRootTransform_{1.0f};
    unsigned int program_{0};
    UniformLocations uniforms_{};
    unsigned int fallbackWhiteTex_{0};
    std::vector<unsigned int> ownedTextures_{};
    std::vector<Node> nodes_{};
    std::vector<glm::mat4> worlds_{};
    bool hasSinglePart_{false};
    int singlePartNode_{-1};
    glm::mat4 singlePartLocal_{1.0f};
    float batchAlpha_{1.0f};
    float batchRedOverlay_{0.0f};
    unsigned int boundTexture_{0};
    int lastHasBaseMap_{-1};
    glm::vec3 lastColor_{0.0f};
    bool hasLastColor_{false};
};
} // namespace tmpBoxing
