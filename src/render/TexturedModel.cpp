#include "TexturedModel.h"

#include <iostream>
#include <limits>
#include <print>

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

// STB_IMAGE_IMPLEMENTATION is defined once in the framework Model.cpp. Only the declarations are needed here.
#include <stb/stb_image.h>

#include <gl/glew.h>

#include <Shader.h>

namespace render
{
	namespace
	{
		constexpr const char* kSamplerNames[] = { "u_DiffuseMap", "u_SpecularMap", "u_NormalMap" };

		glm::mat4 ToGlm(const aiMatrix4x4& m)
		{
			return glm::mat4{
				m.a1, m.b1, m.c1, m.d1,
				m.a2, m.b2, m.c2, m.d2,
				m.a3, m.b3, m.c3, m.d3,
				m.a4, m.b4, m.c4, m.d4 };
		}

		unsigned int CreateSolidTexture(unsigned char r, unsigned char g, unsigned char b)
		{
			const unsigned char pixel[4]{ r, g, b, 255 };
			unsigned int id = 0;
			glGenTextures(1, &id);
			glBindTexture(GL_TEXTURE_2D, id);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			return id;
		}

		// Uploads decoded pixels. Returns 0 on failure.
		unsigned int UploadTexture(const unsigned char* pixels, int width, int height, int channels, GLenum sourceFormat = 0)
		{
			if (!pixels || width <= 0 || height <= 0)
				return 0;

			GLenum format = sourceFormat;
			if (format == 0)
			{
				switch (channels)
				{
				case 1: format = GL_RED; break;
				case 2: format = GL_RG; break;
				case 3: format = GL_RGB; break;
				default: format = GL_RGBA; break;
				}
			}
			const GLenum internalFormat = (format == GL_RED) ? GL_R8 : (format == GL_RG) ? GL_RG8 : (format == GL_RGB) ? GL_RGB8 : GL_RGBA8;

			unsigned int id = 0;
			glGenTextures(1, &id);
			glBindTexture(GL_TEXTURE_2D, id);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 1);	// RGB images with odd width
			glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, GL_UNSIGNED_BYTE, pixels);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			glGenerateMipmap(GL_TEXTURE_2D);

			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

			// Grayscale maps (e.g. specular) read as gray in all channels instead of red only.
			if (format == GL_RED)
			{
				const GLint swizzle[4]{ GL_RED, GL_RED, GL_RED, GL_ONE };
				glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
			}
			return id;
		}
	}

	// ---------------------------------------------------------------- DefaultTextures

	DefaultTextures& DefaultTextures::Get()
	{
		static DefaultTextures defaults{};
		if (defaults.white == 0)
		{
			defaults.white = CreateSolidTexture(255, 255, 255);
			defaults.flatNormal = CreateSolidTexture(128, 128, 255);
		}
		return defaults;
	}

	void DefaultTextures::Release()
	{
		if (white) glDeleteTextures(1, &white);
		if (flatNormal) glDeleteTextures(1, &flatNormal);
		white = 0;
		flatNormal = 0;
	}

	// ---------------------------------------------------------------- Binding

	void BindMaterial(Shader& shader, const MaterialTextures& material)
	{
		DefaultTextures& defaults = DefaultTextures::Get();
		const unsigned int fallback[3]{ defaults.white, defaults.white, defaults.flatNormal };

		for (int slot = 0; slot < static_cast<int>(TextureSlot::Count); ++slot)
		{
			const unsigned int id = material.maps[slot] ? material.maps[slot] : fallback[slot];
			glActiveTexture(GL_TEXTURE0 + slot);
			glBindTexture(GL_TEXTURE_2D, id);
			shader.SetUniform(kSamplerNames[slot], slot);
		}
		glActiveTexture(GL_TEXTURE0);

		shader.SetUniform("u_UseNormalMap", material.HasMap(TextureSlot::Normal));
		shader.SetUniform("u_BaseColor", material.baseColor);
		shader.SetUniform("u_Shininess", material.shininess);
		shader.SetUniform("u_SpecularStrength", material.specularStrength);
	}

	void BindFrameworkMeshTextures(Shader& shader, const Mesh& mesh, const glm::vec3& baseColor)
	{
		MaterialTextures material{};
		material.baseColor = baseColor;
		for (const Texture& texture : mesh.m_Textures)
		{
			// Framework Model::processMesh names: "diffuseMaps", "specularMaps". First map of each kind is used.
			if (texture.type == "diffuseMaps" && material.maps[0] == 0)
				material.maps[0] = texture.id;
			else if (texture.type == "specularMaps" && material.maps[1] == 0)
				material.maps[1] = texture.id;
		}
		BindMaterial(shader, material);
	}

	// ---------------------------------------------------------------- TexturedModel

	TexturedModel::~TexturedModel()
	{
		Release();
	}

	void TexturedModel::Release()
	{
		for (auto& [key, id] : texturesLoaded)
		{
			if (id) glDeleteTextures(1, &id);
		}
		texturesLoaded.clear();
		parts.clear();
	}

	bool TexturedModel::Load(const std::filesystem::path& path)
	{
		Release();

		Assimp::Importer importer;
		const aiScene* scene = importer.ReadFile(path.string(), aiProcess_Triangulate | aiProcess_GenSmoothNormals);
		if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE))
		{
			std::println(std::cerr, "[render] TexturedModel load failed: {} | {}", path.string(), importer.GetErrorString());
			return false;
		}

		directory = path.parent_path();
		const std::string extension = path.extension().string();
		flipImages = !(extension == ".glb" || extension == ".gltf" || extension == ".GLB" || extension == ".GLTF");

		boundsMin = glm::vec3{ std::numeric_limits<float>::max() };
		boundsMax = glm::vec3{ std::numeric_limits<float>::lowest() };
		ProcessNode(*scene->mRootNode, *scene, glm::mat4{ 1.0f });
		if (parts.empty())
			boundsMin = boundsMax = glm::vec3{ 0.0f };

		std::size_t normalMapped = 0;
		for (const Part& part : parts)
			normalMapped += part.material.HasMap(TextureSlot::Normal) ? 1 : 0;
		std::println("[render] TexturedModel ready: {} | {} meshes, {} textures, {} with normal map",
			path.string(), parts.size(), texturesLoaded.size(), normalMapped);
		return !parts.empty();
	}

	void TexturedModel::ProcessNode(const aiNode& node, const aiScene& scene, const glm::mat4& parentTransform)
	{
		const glm::mat4 transform = parentTransform * ToGlm(node.mTransformation);

		for (unsigned int i = 0; i < node.mNumMeshes; ++i)
		{
			const aiMesh& source = *scene.mMeshes[node.mMeshes[i]];

			VertexTag tag = VertexTag::None;
			if (source.HasNormals()) tag = tag | VertexTag::Normal;
			if (source.HasTextureCoords(0)) tag = tag | VertexTag::Texture;
			if (source.HasVertexColors(0)) tag = tag | VertexTag::Color;

			std::vector<Vertex> vertices{};
			std::vector<unsigned int> indices{};
			vertices.reserve(source.mNumVertices);
			indices.reserve(source.mNumFaces * 3);

			for (unsigned int v = 0; v < source.mNumVertices; ++v)
			{
				Vertex vertex{};
				vertex.pos = { source.mVertices[v].x, source.mVertices[v].y, source.mVertices[v].z };
				vertex.color = (tag & VertexTag::Color)
					? glm::vec3{ source.mColors[0][v].r, source.mColors[0][v].g, source.mColors[0][v].b }
					: glm::vec3{ 1.0f };
				vertex.normal = (tag & VertexTag::Normal)
					? glm::vec3{ source.mNormals[v].x, source.mNormals[v].y, source.mNormals[v].z }
					: glm::vec3{ 0.0f, 1.0f, 0.0f };
				vertex.texCoord = (tag & VertexTag::Texture)
					? glm::vec2{ source.mTextureCoords[0][v].x, source.mTextureCoords[0][v].y }
					: glm::vec2{ 0.0f };
				vertices.push_back(vertex);
				const glm::vec3 placed{ transform * glm::vec4{ vertex.pos, 1.0f } };
				boundsMin = glm::min(boundsMin, placed);
				boundsMax = glm::max(boundsMax, placed);
			}

			for (unsigned int f = 0; f < source.mNumFaces; ++f)
			{
				const aiFace& face = source.mFaces[f];
				if (face.mNumIndices != 3)
					continue;	// points/lines left after triangulation
				indices.insert(indices.end(), face.mIndices, face.mIndices + 3);
			}

			MaterialTextures material{};
			if (source.mMaterialIndex < scene.mNumMaterials)
				material = LoadMaterial(*scene.mMaterials[source.mMaterialIndex], scene);

			// Mesh.m_Textures is also filled so code that only knows the framework Mesh can still see the maps.
			std::vector<Texture> textures{};
			if (material.maps[0]) textures.push_back({ material.maps[0], "diffuseMaps" });
			if (material.maps[1]) textures.push_back({ material.maps[1], "specularMaps" });
			if (material.maps[2]) textures.push_back({ material.maps[2], "normalMaps" });

			parts.push_back(Part{ Mesh{ tag, std::move(vertices), std::move(indices), std::move(textures) }, material, transform });
		}

		for (unsigned int i = 0; i < node.mNumChildren; ++i)
			ProcessNode(*node.mChildren[i], scene, transform);
	}

	MaterialTextures TexturedModel::LoadMaterial(const aiMaterial& material, const aiScene& scene)
	{
		MaterialTextures result{};

		aiColor4D color{ 1.0f, 1.0f, 1.0f, 1.0f };
		if (material.Get(AI_MATKEY_BASE_COLOR, color) == AI_SUCCESS || material.Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS)
			result.baseColor = { color.r, color.g, color.b };

		float shininess = 0.0f;
		if (material.Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS && shininess > 1.0f)
			result.shininess = shininess;

		// glTF stores color in BASE_COLOR, OBJ/FBX in DIFFUSE.
		result.maps[0] = LoadMaterialTexture(material, scene, aiTextureType_BASE_COLOR, false);
		if (!result.maps[0])
			result.maps[0] = LoadMaterialTexture(material, scene, aiTextureType_DIFFUSE, false);

		result.maps[1] = LoadMaterialTexture(material, scene, aiTextureType_SPECULAR, false);

		// OBJ "map_bump"/"bump" is imported as HEIGHT. It is used as a normal map only if it has RGB channels.
		result.maps[2] = LoadMaterialTexture(material, scene, aiTextureType_NORMALS, true);
		if (!result.maps[2])
			result.maps[2] = LoadMaterialTexture(material, scene, aiTextureType_HEIGHT, true);

		// When a diffuse map exists, the texture already carries the color. OBJ Kd is often 0.8 gray, so keep white.
		if (result.maps[0] && material.GetTextureCount(aiTextureType_BASE_COLOR) == 0)
			result.baseColor = glm::vec3{ 1.0f };

		return result;
	}

	unsigned int TexturedModel::LoadMaterialTexture(const aiMaterial& material, const aiScene& scene, int aiType, bool isNormalMap)
	{
		const aiTextureType type = static_cast<aiTextureType>(aiType);
		if (material.GetTextureCount(type) == 0)
			return 0;

		aiString name;
		if (material.GetTexture(type, 0, &name) != AI_SUCCESS)
			return 0;

		const aiTexture* embedded = scene.GetEmbeddedTexture(name.C_Str());
		const std::string key = embedded
			? std::string{ "embedded:" } + name.C_Str()
			: (directory / name.C_Str()).lexically_normal().string();

		if (auto it = texturesLoaded.find(key); it != texturesLoaded.end())
			return it->second;

		stbi_set_flip_vertically_on_load(flipImages ? 1 : 0);

		unsigned int id = 0;
		int width = 0, height = 0, channels = 0;
		if (embedded && embedded->mHeight == 0)
		{
			// Compressed (png/jpg) bytes inside the glb.
			unsigned char* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(embedded->pcData),
				static_cast<int>(embedded->mWidth), &width, &height, &channels, 0);
			if (!(isNormalMap && channels < 3))
				id = UploadTexture(pixels, width, height, channels);
			stbi_image_free(pixels);
		}
		else if (embedded)
		{
			// Raw aiTexel array (B, G, R, A order). Not flipped by stb, rarely used.
			id = UploadTexture(reinterpret_cast<const unsigned char*>(embedded->pcData),
				static_cast<int>(embedded->mWidth), static_cast<int>(embedded->mHeight), 4, GL_BGRA);
		}
		else
		{
			unsigned char* pixels = stbi_load(key.c_str(), &width, &height, &channels, 0);
			if (!pixels)
				std::println(std::cerr, "[render] Texture load failed: {} | {}", key, stbi_failure_reason());
			else if (isNormalMap && channels < 3)
				std::println("[render] Skipped grayscale bump map (not a normal map): {}", key);
			else
				id = UploadTexture(pixels, width, height, channels);
			stbi_image_free(pixels);
		}

		stbi_set_flip_vertically_on_load(0);	// framework default
		texturesLoaded.emplace(key, id);	// also caches failures (id 0) so the same file is not retried
		return id;
	}

	void TexturedModel::Draw(Shader& shader, const glm::mat4& world)
	{
		for (Part& part : parts)
		{
			shader.SetUniform("model", world * part.local);
			BindMaterial(shader, part.material);
			part.mesh.Bind();
			glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.mesh.m_Indices.size()), GL_UNSIGNED_INT, nullptr);
		}
		glBindVertexArray(0);
	}
}
