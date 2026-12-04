#include "tmpBoxing/SandTankModel.h"
#include "render/ShadowMap.h" // [render:shadow]

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <gl/glew.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <stb/stb_image.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <format>
#include <iostream>
#include <print>
#include <utility>

namespace tmpBoxing
{
namespace
{
glm::mat4 toGlm(const aiMatrix4x4& m)
{
    return glm::mat4{
        m.a1, m.b1, m.c1, m.d1,
        m.a2, m.b2, m.c2, m.d2,
        m.a3, m.b3, m.c3, m.d3,
        m.a4, m.b4, m.c4, m.d4};
}
unsigned int compileShader(GLenum type, const std::string& path)
{
    std::ifstream input{path, std::ios::binary};
    if (!input)
    {
        std::println(std::cerr, "[tmpBoxing] Tank shader missing: {}", path);
        return 0;
    }
    const std::string text{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    // Files retain UTF-8 BOM. Strip any leading BOM markers before handing GLSL to OpenGL.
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
        std::println(std::cerr, "[tmpBoxing] Tank shader failed: {} | {}", path, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}
} // namespace

SandTankModel::~SandTankModel()
{
    releaseGpu();
}

void SandTankModel::releaseGpu()
{
    if (program_ != 0)
        glDeleteProgram(program_);
    program_ = 0;
    uniforms_ = {};
    hasSinglePart_ = false;
    singlePartNode_ = -1;
    singlePartLocal_ = glm::mat4{1.0f};
    if (fallbackWhiteTex_ != 0)
        glDeleteTextures(1, &fallbackWhiteTex_);
    fallbackWhiteTex_ = 0;
    for (unsigned int tex : ownedTextures_)
    {
        if (tex != 0)
            glDeleteTextures(1, &tex);
    }
    ownedTextures_.clear();
    nodes_.clear();
    worlds_.clear();
}

bool SandTankModel::buildProgram(const std::string& vertexPath, const std::string& fragmentPath)
{
    const unsigned int vertexShader = compileShader(GL_VERTEX_SHADER, vertexPath);
    const unsigned int fragmentShader = compileShader(GL_FRAGMENT_SHADER, fragmentPath);
    if (vertexShader != 0 && fragmentShader != 0)
    {
        program_ = glCreateProgram();
        glAttachShader(program_, vertexShader);
        glAttachShader(program_, fragmentShader);
        glLinkProgram(program_);
        int linked = 0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!linked)
        {
            char log[1024]{};
            glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
            std::println(std::cerr, "[tmpBoxing] Tank shader link failed: {}", log);
            glDeleteProgram(program_);
            program_ = 0;
        }
    }
    if (vertexShader != 0)
        glDeleteShader(vertexShader);
    if (fragmentShader != 0)
        glDeleteShader(fragmentShader);
    if (program_ == 0)
        return false;

    uniforms_.view = glGetUniformLocation(program_, "view");
    uniforms_.projection = glGetUniformLocation(program_, "projection");
    uniforms_.model = glGetUniformLocation(program_, "model");
    uniforms_.objectColor = glGetUniformLocation(program_, "objectColor");
    uniforms_.objectAlpha = glGetUniformLocation(program_, "objectAlpha");
    uniforms_.baseMap = glGetUniformLocation(program_, "u_BaseMap");
    uniforms_.hasBaseMap = glGetUniformLocation(program_, "u_HasBaseMap");
    uniforms_.redOverlayAlpha = glGetUniformLocation(program_, "redOverlayAlpha");

    const unsigned char whitePixel[4]{255, 255, 255, 255};
    glGenTextures(1, &fallbackWhiteTex_);
    glBindTexture(GL_TEXTURE_2D, fallbackWhiteTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePixel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

bool SandTankModel::load(const std::string& path, const std::string& vertexPath, const std::string& fragmentPath)
{
    releaseGpu();
    rigMode_ = RigMode::SandTank;
    localRootTransform_ = glm::mat4{1.0f};
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(path, aiProcess_Triangulate | aiProcess_GenNormals);
    if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE))
    {
        std::println(std::cerr, "[tmpBoxing] Tank GLB load failed: {} | {}", path, importer.GetErrorString());
        return false;
    }

    const aiNode* hull = scene->mRootNode->FindNode("Hull");
    const aiNode* turret = scene->mRootNode->FindNode("Turret");
    const aiNode* barrel = scene->mRootNode->FindNode("Barrel");
    if (!hull || !turret || !barrel || turret->mParent != hull || barrel->mParent != turret)
    {
        std::println(std::cerr, "[tmpBoxing] Tank GLB needs Hull -> Turret -> Barrel; using boxing fallback.");
        return false;
    }

    for (const char side : {'L', 'R'})
    {
        const std::string trackName = std::format("Track_{}", side);
        const aiNode* track = hull->FindNode(trackName.c_str());
        if (!track || track->mParent != hull)
        {
            std::println(std::cerr, "[tmpBoxing] Tank GLB missing fixed track: {}", trackName);
            return false;
        }
        for (int wheel = 1; wheel <= 6; ++wheel)
        {
            const std::string wheelName = std::format("RoadWheel_{}_{:02}", side, wheel);
            const aiNode* node = hull->FindNode(wheelName.c_str());
            if (!node || node->mParent != hull)
            {
                std::println(std::cerr, "[tmpBoxing] Tank GLB missing hull wheel: {}", wheelName);
                return false;
            }
        }
    }

    if (!buildProgram(vertexPath, fragmentPath))
        return false;

    // TankPose supplies Hull/Turret/Barrel transforms. Descendants retain GLB local pivots.
    appendNode(*hull, *scene, -1);
    worlds_.resize(nodes_.size(), glm::mat4{1.0f});
    std::println("[tmpBoxing] Tank GLB ready: {} | {} rigid nodes", path, nodes_.size());
    return true;
}

bool SandTankModel::loadHoverEnemy(const std::string& path, const std::string& vertexPath, const std::string& fragmentPath)
{
    releaseGpu();
    rigMode_ = RigMode::HoverEnemy;
    localRootTransform_ = glm::mat4{1.0f};
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(path, aiProcess_Triangulate | aiProcess_GenNormals);
    if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE))
    {
        std::println(std::cerr, "[tmpBoxing] HoverEnemy GLB load failed: {} | {}", path, importer.GetErrorString());
        return false;
    }

    const aiNode* hoverRoot = scene->mRootNode->FindNode("HoverEnemy");
    const aiNode* barrel = scene->mRootNode->FindNode("Barrel");
    if (!hoverRoot || !barrel)
    {
        std::println(std::cerr, "[tmpBoxing] HoverEnemy GLB missing HoverEnemy/Barrel; using fallback.");
        return false;
    }

    if (!buildProgram(vertexPath, fragmentPath))
        return false;

    appendNode(*hoverRoot, *scene, -1);
    worlds_.resize(nodes_.size(), glm::mat4{1.0f});
    std::println("[tmpBoxing] HoverEnemy GLB ready: {} | {} nodes, {} textures", path, nodes_.size(), ownedTextures_.size());
    return true;
}

bool SandTankModel::loadStaticProp(
    const std::string& path,
    const std::string& vertexPath,
    const std::string& fragmentPath,
    const glm::mat4& localRootTransform)
{
    releaseGpu();
    rigMode_ = RigMode::StaticProp;
    localRootTransform_ = localRootTransform;
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(path, aiProcess_Triangulate | aiProcess_GenNormals);
    if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE))
    {
        std::println(std::cerr, "[tmpBoxing] Prop GLB load failed: {} | {}", path, importer.GetErrorString());
        return false;
    }

    if (!buildProgram(vertexPath, fragmentPath))
        return false;

    appendNode(*scene->mRootNode, *scene, -1);
    worlds_.resize(nodes_.size(), glm::mat4{1.0f});

    // Cache single-part static props so repeated tiled/prop draws skip hierarchy traversal and rebinds.
    std::size_t totalParts = 0;
    int partNode = -1;
    for (std::size_t i = 0; i < nodes_.size(); ++i)
    {
        const Node& node = nodes_[i];
        worlds_[i] = (node.parent < 0)
            ? (localRootTransform_ * node.local)
            : (worlds_[node.parent] * node.local);
        totalParts += node.parts.size();
        if (!node.parts.empty())
            partNode = static_cast<int>(i);
    }
    if (totalParts == 1 && partNode >= 0)
    {
        hasSinglePart_ = true;
        singlePartNode_ = partNode;
        singlePartLocal_ = worlds_[partNode];
    }

    std::println("[tmpBoxing] Prop GLB ready: {} | {} nodes", path, nodes_.size());
    return true;
}

void SandTankModel::appendNode(const aiNode& source, const aiScene& scene, int parent)
{
    const int index = static_cast<int>(nodes_.size());
    Node node{};
    node.parent = parent;
    node.local = toGlm(source.mTransformation);
    node.name = source.mName.C_Str();
    if (node.name == "Turret")
        node.role = NodeRole::Turret;
    else if (node.name == "Barrel")
        node.role = NodeRole::Barrel;
    else if (node.name.starts_with("RoadWheel_L_"))
        node.role = NodeRole::RoadWheelL;
    else if (node.name.starts_with("RoadWheel_R_"))
        node.role = NodeRole::RoadWheelR;
    node.upperAssembly = node.role == NodeRole::Turret || node.role == NodeRole::Barrel
        || node.name == "Cockpit" || node.name == "Sensor"
        || (parent >= 0 && nodes_[parent].upperAssembly);

    for (unsigned int i = 0; i < source.mNumMeshes; ++i)
    {
        const aiMesh& sourceMesh = *scene.mMeshes[source.mMeshes[i]];
        const bool hasUv = sourceMesh.HasTextureCoords(0);
        const VertexTag vtag = hasUv ? (VertexTag::Normal | VertexTag::Texture) : VertexTag::Normal;
        std::vector<Vertex> vertices{};
        std::vector<unsigned int> indices{};
        vertices.reserve(sourceMesh.mNumVertices);
        indices.reserve(sourceMesh.mNumFaces * 3);
        for (unsigned int v = 0; v < sourceMesh.mNumVertices; ++v)
        {
            Vertex vertex{};
            const aiVector3D& p = sourceMesh.mVertices[v];
            vertex.pos = {p.x, p.y, p.z};
            vertex.color = glm::vec3{1.0f};
            if (sourceMesh.HasNormals())
            {
                const aiVector3D& n = sourceMesh.mNormals[v];
                vertex.normal = {n.x, n.y, n.z};
            }
            if (hasUv)
            {
                const aiVector3D& uv = sourceMesh.mTextureCoords[0][v];
                vertex.texCoord = {uv.x, uv.y};
            }
            vertices.push_back(vertex);
        }
        for (unsigned int f = 0; f < sourceMesh.mNumFaces; ++f)
        {
            const aiFace& face = sourceMesh.mFaces[f];
            if (face.mNumIndices != 3)
                continue;
            indices.insert(indices.end(), face.mIndices, face.mIndices + face.mNumIndices);
        }

        aiColor4D color{1.0f, 1.0f, 1.0f, 1.0f};
        unsigned int baseTex = 0;
        unsigned int grayTex = 0;
        if (sourceMesh.mMaterialIndex < scene.mNumMaterials)
        {
            const aiMaterial& material = *scene.mMaterials[sourceMesh.mMaterialIndex];
            if (material.Get(AI_MATKEY_BASE_COLOR, color) != AI_SUCCESS)
                material.Get(AI_MATKEY_COLOR_DIFFUSE, color);

            aiString texName{};
            if (material.GetTexture(aiTextureType_BASE_COLOR, 0, &texName) == AI_SUCCESS ||
                material.GetTexture(aiTextureType_DIFFUSE, 0, &texName) == AI_SUCCESS)
            {
                if (const aiTexture* embedded = scene.GetEmbeddedTexture(texName.C_Str());
                    embedded != nullptr && embedded->mHeight == 0)
                {
                    stbi_set_flip_vertically_on_load(0);
                    int w = 0, h = 0, ch = 0;
                    unsigned char* pixels = stbi_load_from_memory(
                        reinterpret_cast<const stbi_uc*>(embedded->pcData),
                        static_cast<int>(embedded->mWidth),
                        &w,
                        &h,
                        &ch,
                        4);
                    if (pixels != nullptr && w > 0 && h > 0)
                    {
                        const auto uploadRgba = [](int tw, int th, const unsigned char* data)
                        {
                            unsigned int id = 0;
                            glGenTextures(1, &id);
                            glBindTexture(GL_TEXTURE_2D, id);
                            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
                            glGenerateMipmap(GL_TEXTURE_2D);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                            glBindTexture(GL_TEXTURE_2D, 0);
                            return id;
                        };
                        baseTex = uploadRgba(w, h, pixels);
                        ownedTextures_.push_back(baseTex);

                        // Luminance copy lets tinted SandTank hulls recolor via tank.fs objectColor * texLinear.
                        if (rigMode_ == RigMode::SandTank)
                        {
                            const std::size_t pixelCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
                            std::vector<unsigned char> grayPixels(pixelCount * 4);
                            for (std::size_t p = 0; p < pixelCount; ++p)
                            {
                                const std::size_t idx = p * 4;
                                const float lumaF =
                                    0.299f * static_cast<float>(pixels[idx + 0]) +
                                    0.587f * static_cast<float>(pixels[idx + 1]) +
                                    0.114f * static_cast<float>(pixels[idx + 2]);
                                const auto luma = static_cast<unsigned char>(
                                    std::clamp(std::lround(lumaF), 0L, 255L));
                                grayPixels[idx + 0] = luma;
                                grayPixels[idx + 1] = luma;
                                grayPixels[idx + 2] = luma;
                                grayPixels[idx + 3] = pixels[idx + 3];
                            }
                            grayTex = uploadRgba(w, h, grayPixels.data());
                            ownedTextures_.push_back(grayTex);
                        }
                    }
                    stbi_image_free(pixels);
                }
            }
        }
        node.parts.push_back({
            Mesh{vtag, std::move(vertices), std::move(indices), std::vector<Texture>{}},
            glm::vec3{color.r, color.g, color.b},
            baseTex,
            grayTex});
    }
    nodes_.push_back(std::move(node));
    for (unsigned int i = 0; i < source.mNumChildren; ++i)
        appendNode(*source.mChildren[i], scene, index);
}

void SandTankModel::beginBatch(
    const glm::mat4& view,
    const glm::mat4& projection,
    float alpha,
    float redOverlayAlpha)
{
    if (!ready())
        return;

    glUseProgram(program_);
    render::MainLightShadow().ApplyUniforms(); // [render:shadow]
    if (uniforms_.view >= 0)
        glUniformMatrix4fv(uniforms_.view, 1, GL_FALSE, glm::value_ptr(view));
    if (uniforms_.projection >= 0)
        glUniformMatrix4fv(uniforms_.projection, 1, GL_FALSE, glm::value_ptr(projection));
    if (uniforms_.objectAlpha >= 0)
        glUniform1f(uniforms_.objectAlpha, alpha);
    if (uniforms_.baseMap >= 0)
        glUniform1i(uniforms_.baseMap, 0);
    if (uniforms_.redOverlayAlpha >= 0)
        glUniform1f(uniforms_.redOverlayAlpha, redOverlayAlpha);

    batchAlpha_ = alpha;
    batchRedOverlay_ = redOverlayAlpha;
    boundTexture_ = 0;
    lastHasBaseMap_ = -1;
    hasLastColor_ = false;

    glActiveTexture(GL_TEXTURE0);
    if (hasSinglePart_)
    {
        Part& part = nodes_[singlePartNode_].parts[0];
        const int hasMap = part.baseTexture != 0 ? 1 : 0;
        if (uniforms_.hasBaseMap >= 0)
            glUniform1i(uniforms_.hasBaseMap, hasMap);
        lastHasBaseMap_ = hasMap;
        boundTexture_ = part.baseTexture != 0 ? part.baseTexture : fallbackWhiteTex_;
        glBindTexture(GL_TEXTURE_2D, boundTexture_);
        part.mesh.Bind();
    }
}

void SandTankModel::drawInBatch(
    const game::TankPose& pose,
    const glm::vec3& tint,
    float alpha,
    TankRenderFilter filter,
    float redOverlayAlpha,
    float modelScale,
    bool allowRecolor)
{
    if (!ready())
        return;

    if (alpha != batchAlpha_)
    {
        if (uniforms_.objectAlpha >= 0)
            glUniform1f(uniforms_.objectAlpha, alpha);
        batchAlpha_ = alpha;
    }
    if (redOverlayAlpha != batchRedOverlay_)
    {
        if (uniforms_.redOverlayAlpha >= 0)
            glUniform1f(uniforms_.redOverlayAlpha, redOverlayAlpha);
        batchRedOverlay_ = redOverlayAlpha;
    }

    const bool scaled = std::abs(modelScale - 1.0f) > 1e-4f;
    const glm::mat4 scaleMat = scaled ? glm::scale(glm::mat4{1.0f}, glm::vec3{modelScale}) : glm::mat4{1.0f};
    const glm::mat4 flipYawPi = (rigMode_ == RigMode::HoverEnemy)
        ? glm::rotate(glm::mat4{1.0f}, glm::pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f})
        : glm::mat4{1.0f};
    const bool useGrayscale = allowRecolor && (rigMode_ == RigMode::SandTank)
        && (tint.r < 0.98f || tint.g < 0.98f || tint.b < 0.98f);
    // The GLB turret skirt (bottom y=0.815) sits below raised hull plates (up to y=0.86) inside its sweep
    // radius, so some yaws pushed turret corners through the hull, most visibly when a jump tilts the body.
    // Lift the upper assembly along the turret's up axis for drawing only; physics poses are unchanged.
    constexpr float kTurretVisualLift = 0.05f;
    const glm::mat4 upperLift = (rigMode_ == RigMode::SandTank)
        ? glm::translate(glm::mat4{1.0f},
              glm::normalize(glm::vec3{pose.turretWorld[1]}) * (kTurretVisualLift * modelScale))
        : glm::mat4{1.0f};

    for (std::size_t i = 0; i < nodes_.size(); ++i)
    {
        Node& node = nodes_[i];
        glm::mat4 world{1.0f};
        if (rigMode_ == RigMode::HoverEnemy)
        {
            world = (node.parent < 0)
                ? (scaled ? (pose.turretWorld * flipYawPi * scaleMat) : (pose.turretWorld * flipYawPi))
                : (worlds_[node.parent] * node.local);
            if (node.role == NodeRole::Barrel)
                world = scaled ? (pose.barrelWorld * flipYawPi * scaleMat) : (pose.barrelWorld * flipYawPi);
        }
        else
        {
            world = node.parent < 0
                ? (scaled ? (pose.bodyWorld * scaleMat) : pose.bodyWorld)
                : (worlds_[node.parent] * node.local);
            switch (node.role)
            {
            case NodeRole::Turret:
                world = upperLift * (scaled ? (pose.turretWorld * scaleMat) : pose.turretWorld);
                break;
            case NodeRole::Barrel:
                world = upperLift * (scaled ? (pose.barrelWorld * scaleMat) : pose.barrelWorld);
                break;
            case NodeRole::RoadWheelL:
                world *= glm::rotate(glm::mat4{1.0f}, pose.wheelSpinRad.x, glm::vec3{1.0f, 0.0f, 0.0f});
                break;
            case NodeRole::RoadWheelR:
                world *= glm::rotate(glm::mat4{1.0f}, pose.wheelSpinRad.y, glm::vec3{1.0f, 0.0f, 0.0f});
                break;
            default:
                break;
            }
        }
        worlds_[i] = world;

        const bool isBarrel = (node.role == NodeRole::Barrel);
        if (filter == TankRenderFilter::BarrelOnly && !isBarrel)
            continue;
        if (filter == TankRenderFilter::NonBarrelOnly && isBarrel)
            continue;
        if ((filter == TankRenderFilter::UpperOnly && !node.upperAssembly)
            || (filter == TankRenderFilter::HullOnly && node.upperAssembly))
            continue;

        if (node.parts.empty())
            continue;

        glUniformMatrix4fv(uniforms_.model, 1, GL_FALSE, glm::value_ptr(world));
        for (Part& part : node.parts)
        {
            const glm::vec3 baseCol = useGrayscale
                ? glm::vec3{glm::dot(part.color, glm::vec3{0.299f, 0.587f, 0.114f})}
                : part.color;
            const glm::vec3 color = baseCol * tint;
            if (!hasLastColor_ || color != lastColor_)
            {
                glUniform3fv(uniforms_.objectColor, 1, glm::value_ptr(color));
                lastColor_ = color;
                hasLastColor_ = true;
            }
            const unsigned int chosenMap = (useGrayscale && part.grayTexture != 0)
                ? part.grayTexture
                : part.baseTexture;
            const int hasMap = chosenMap != 0 ? 1 : 0;
            if (hasMap != lastHasBaseMap_)
            {
                if (uniforms_.hasBaseMap >= 0)
                    glUniform1i(uniforms_.hasBaseMap, hasMap);
                lastHasBaseMap_ = hasMap;
            }
            const unsigned int tex = chosenMap != 0 ? chosenMap : fallbackWhiteTex_;
            if (tex != boundTexture_)
            {
                glBindTexture(GL_TEXTURE_2D, tex);
                boundTexture_ = tex;
            }
            part.mesh.Bind();
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
        }
    }
}

void SandTankModel::drawStaticInBatch(const glm::mat4& worldMatrix, const glm::vec3& tint)
{
    if (!ready())
        return;

    if (hasSinglePart_)
    {
        const Part& part = nodes_[singlePartNode_].parts[0];
        const glm::mat4 world = worldMatrix * singlePartLocal_;
        glUniformMatrix4fv(uniforms_.model, 1, GL_FALSE, glm::value_ptr(world));
        const glm::vec3 color = part.color * tint;
        if (!hasLastColor_ || color != lastColor_)
        {
            glUniform3fv(uniforms_.objectColor, 1, glm::value_ptr(color));
            lastColor_ = color;
            hasLastColor_ = true;
        }
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
        return;
    }

    for (std::size_t i = 0; i < nodes_.size(); ++i)
    {
        Node& node = nodes_[i];
        const glm::mat4 world = (node.parent < 0)
            ? (worldMatrix * localRootTransform_ * node.local)
            : (worlds_[node.parent] * node.local);
        worlds_[i] = world;
        if (node.parts.empty())
            continue;

        glUniformMatrix4fv(uniforms_.model, 1, GL_FALSE, glm::value_ptr(world));
        for (Part& part : node.parts)
        {
            const glm::vec3 color = part.color * tint;
            if (!hasLastColor_ || color != lastColor_)
            {
                glUniform3fv(uniforms_.objectColor, 1, glm::value_ptr(color));
                lastColor_ = color;
                hasLastColor_ = true;
            }
            const int hasMap = part.baseTexture != 0 ? 1 : 0;
            if (hasMap != lastHasBaseMap_)
            {
                if (uniforms_.hasBaseMap >= 0)
                    glUniform1i(uniforms_.hasBaseMap, hasMap);
                lastHasBaseMap_ = hasMap;
            }
            const unsigned int tex = part.baseTexture != 0 ? part.baseTexture : fallbackWhiteTex_;
            if (tex != boundTexture_)
            {
                glBindTexture(GL_TEXTURE_2D, tex);
                boundTexture_ = tex;
            }
            part.mesh.Bind();
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
        }
    }
}

void SandTankModel::endBatch()
{
    if (!ready())
        return;
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    boundTexture_ = 0;
    lastHasBaseMap_ = -1;
    hasLastColor_ = false;
}

void SandTankModel::draw(const game::TankPose& pose, const glm::vec3& tint,
    const glm::mat4& view, const glm::mat4& projection,
    float alpha, TankRenderFilter filter, float redOverlayAlpha,
    float modelScale)
{
    if (!ready())
        return;
    beginBatch(view, projection, alpha, redOverlayAlpha);
    drawInBatch(pose, tint, alpha, filter, redOverlayAlpha, modelScale);
    endBatch();
}

void SandTankModel::drawStatic(const glm::mat4& worldMatrix, const glm::vec3& tint,
    const glm::mat4& view, const glm::mat4& projection,
    float alpha, float redOverlayAlpha)
{
    if (!ready())
        return;
    beginBatch(view, projection, alpha, redOverlayAlpha);
    drawStaticInBatch(worldMatrix, tint);
    endBatch();
}
} // namespace tmpBoxing
