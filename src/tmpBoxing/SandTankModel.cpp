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
    // Files retain UTF-8 BOM. GLSL receives source after the encoding marker.
    const char* source = text.c_str() + (text.starts_with("\xEF\xBB\xBF") ? 3 : 0);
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
    node.upperAssembly = node.name == "Turret" || node.name == "Barrel"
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
                        glGenTextures(1, &baseTex);
                        glBindTexture(GL_TEXTURE_2D, baseTex);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
                        glGenerateMipmap(GL_TEXTURE_2D);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glBindTexture(GL_TEXTURE_2D, 0);
                        ownedTextures_.push_back(baseTex);
                    }
                    stbi_image_free(pixels);
                }
            }
        }
        node.parts.push_back({
            Mesh{vtag, std::move(vertices), std::move(indices), std::vector<Texture>{}},
            glm::vec3{color.r, color.g, color.b},
            baseTex});
    }
    nodes_.push_back(std::move(node));
    for (unsigned int i = 0; i < source.mNumChildren; ++i)
        appendNode(*source.mChildren[i], scene, index);
}

void SandTankModel::draw(const game::TankPose& pose, const glm::vec3& tint,
    const glm::mat4& view, const glm::mat4& projection,
    float alpha, TankRenderFilter filter, float redOverlayAlpha)
{
    if (!ready())
        return;
    glUseProgram(program_);
    render::MainLightShadow().ApplyUniforms(); // [render:shadow]
    glUniformMatrix4fv(glGetUniformLocation(program_, "view"), 1, GL_FALSE, glm::value_ptr(view));
    glUniformMatrix4fv(glGetUniformLocation(program_, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
    const int modelLocation = glGetUniformLocation(program_, "model");
    const int colorLocation = glGetUniformLocation(program_, "objectColor");
    const int alphaLocation = glGetUniformLocation(program_, "objectAlpha");
    const int baseMapLocation = glGetUniformLocation(program_, "u_BaseMap");
    const int hasBaseMapLocation = glGetUniformLocation(program_, "u_HasBaseMap");
    if (alphaLocation >= 0)
        glUniform1f(alphaLocation, alpha);
    if (baseMapLocation >= 0)
        glUniform1i(baseMapLocation, 0);

    const int redLocation = glGetUniformLocation(program_, "redOverlayAlpha");
    glUniform1f(redLocation, redOverlayAlpha);
    if (const int parallaxLoc = glGetUniformLocation(program_, "u_ParallaxEnabled"); parallaxLoc >= 0)
        glUniform1i(parallaxLoc, 0);
    const glm::mat4 flipYawPi = glm::rotate(glm::mat4{1.0f}, glm::pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f});
    glActiveTexture(GL_TEXTURE0);

    for (std::size_t i = 0; i < nodes_.size(); ++i)
    {
        Node& node = nodes_[i];
        glm::mat4 world{1.0f};
        if (rigMode_ == RigMode::HoverEnemy)
        {
            world = (node.parent < 0) ? (pose.turretWorld * flipYawPi) : (worlds_[node.parent] * node.local);
            if (node.name == "Barrel")
                world = pose.barrelWorld * flipYawPi;
        }
        else
        {
            world = node.parent < 0 ? pose.bodyWorld : worlds_[node.parent] * node.local;
            if (node.name == "Turret")
                world = pose.turretWorld;
            else if (node.name == "Barrel")
                world = pose.barrelWorld;
            else if (node.name.starts_with("RoadWheel_L_"))
                world *= glm::rotate(glm::mat4{1.0f}, pose.wheelSpinRad.x, glm::vec3{1.0f, 0.0f, 0.0f});
            else if (node.name.starts_with("RoadWheel_R_"))
                world *= glm::rotate(glm::mat4{1.0f}, pose.wheelSpinRad.y, glm::vec3{1.0f, 0.0f, 0.0f});
        }
        worlds_[i] = world;

        const bool isBarrel = (node.name == "Barrel");
        if (filter == TankRenderFilter::BarrelOnly && !isBarrel)
            continue;
        if (filter == TankRenderFilter::NonBarrelOnly && isBarrel)
            continue;
        if ((filter == TankRenderFilter::UpperOnly && !node.upperAssembly)
            || (filter == TankRenderFilter::HullOnly && node.upperAssembly))
            continue;

        glUniformMatrix4fv(modelLocation, 1, GL_FALSE, glm::value_ptr(world));
        for (Part& part : node.parts)
        {
            const glm::vec3 color = part.color * tint;
            glUniform3fv(colorLocation, 1, glm::value_ptr(color));
            if (hasBaseMapLocation >= 0)
                glUniform1i(hasBaseMapLocation, part.baseTexture != 0 ? 1 : 0);
            glBindTexture(GL_TEXTURE_2D, part.baseTexture != 0 ? part.baseTexture : fallbackWhiteTex_);
            part.mesh.Bind();
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void SandTankModel::drawStatic(const glm::mat4& worldMatrix, const glm::vec3& tint,
    const glm::mat4& view, const glm::mat4& projection,
    float alpha, float redOverlayAlpha)
{
    if (!ready())
        return;
    glUseProgram(program_);
    render::MainLightShadow().ApplyUniforms(); // [render:shadow]
    glUniformMatrix4fv(glGetUniformLocation(program_, "view"), 1, GL_FALSE, glm::value_ptr(view));
    glUniformMatrix4fv(glGetUniformLocation(program_, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
    const int modelLocation = glGetUniformLocation(program_, "model");
    const int colorLocation = glGetUniformLocation(program_, "objectColor");
    const int alphaLocation = glGetUniformLocation(program_, "objectAlpha");
    const int baseMapLocation = glGetUniformLocation(program_, "u_BaseMap");
    const int hasBaseMapLocation = glGetUniformLocation(program_, "u_HasBaseMap");
    if (alphaLocation >= 0)
        glUniform1f(alphaLocation, alpha);
    if (baseMapLocation >= 0)
        glUniform1i(baseMapLocation, 0);
    const int redLocation = glGetUniformLocation(program_, "redOverlayAlpha");
    if (redLocation >= 0)
        glUniform1f(redLocation, redOverlayAlpha);
    if (const int parallaxLoc = glGetUniformLocation(program_, "u_ParallaxEnabled"); parallaxLoc >= 0)
    {
        const bool parallaxActive = parallaxEnabled_ && !render::MainLightShadow().InDepthPass();
        glUniform1i(parallaxLoc, parallaxActive ? 1 : 0);
        if (parallaxActive)
        {
            if (const int camPosLoc = glGetUniformLocation(program_, "u_CameraPos"); camPosLoc >= 0)
            {
                const glm::vec3 camPos{glm::inverse(view)[3]};
                glUniform3fv(camPosLoc, 1, glm::value_ptr(camPos));
            }
        }
    }

    glActiveTexture(GL_TEXTURE0);
    for (std::size_t i = 0; i < nodes_.size(); ++i)
    {
        Node& node = nodes_[i];
        const glm::mat4 world = (node.parent < 0)
            ? (worldMatrix * localRootTransform_ * node.local)
            : (worlds_[node.parent] * node.local);
        worlds_[i] = world;

        glUniformMatrix4fv(modelLocation, 1, GL_FALSE, glm::value_ptr(world));
        for (Part& part : node.parts)
        {
            const glm::vec3 color = part.color * tint;
            glUniform3fv(colorLocation, 1, glm::value_ptr(color));
            if (hasBaseMapLocation >= 0)
                glUniform1i(hasBaseMapLocation, part.baseTexture != 0 ? 1 : 0);
            glBindTexture(GL_TEXTURE_2D, part.baseTexture != 0 ? part.baseTexture : fallbackWhiteTex_);
            part.mesh.Bind();
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}
} // namespace tmpBoxing
