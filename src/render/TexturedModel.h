#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include <Mesh.h>

class Shader;
struct aiNode;
struct aiScene;
struct aiMaterial;

namespace render
{
	// Texture unit per map. The shader samplers use the same numbers.
	enum class TextureSlot : int
	{
		Diffuse = 0,
		Specular = 1,
		Normal = 2,
		Count = 3,
	};

	struct MaterialTextures
	{
		std::array<unsigned int, 3> maps{ 0, 0, 0 };	// GL texture id per TextureSlot. 0 = use default texture.
		glm::vec3 baseColor{ 1.0f };					// Multiplied with the diffuse map (glTF base color, OBJ Kd).
		float shininess{ 32.0f };
		float specularStrength{ 0.5f };

		bool HasMap(TextureSlot slot) const { return maps[static_cast<int>(slot)] != 0; }
	};

	// 1x1 fallback textures for meshes without a map. Created on first use (needs a GL context).
	struct DefaultTextures
	{
		unsigned int white{ 0 };		// Diffuse, specular
		unsigned int flatNormal{ 0 };	// (0.5, 0.5, 1.0) = no normal perturbation

		static DefaultTextures& Get();
		void Release();
	};

	// Binds a material to units 0..2 and sets the sampler/flag uniforms used by assets/render/texturedModel.fs.
	void BindMaterial(Shader& shader, const MaterialTextures& material);

	// For meshes loaded by the framework Model class (Texture.type = "diffuseMaps" / "specularMaps").
	// Framework Model does not load normal maps, so u_UseNormalMap is false here.
	void BindFrameworkMeshTextures(Shader& shader, const Mesh& mesh, const glm::vec3& baseColor = glm::vec3{ 1.0f });

	// Model with several textures per mesh (diffuse + specular + normal).
	// Loads with Assimp directly so it can read node transforms, glb embedded images and normal maps,
	// which the framework Model does not handle. Geometry is stored in framework Mesh objects.
	class TexturedModel
	{
	public:
		TexturedModel() = default;
		~TexturedModel();
		TexturedModel(const TexturedModel&) = delete;
		TexturedModel& operator=(const TexturedModel&) = delete;

		bool Load(const std::filesystem::path& path);
		bool Ready() const { return !parts.empty(); }

		// Sets "model" per mesh (world * node transform), binds its textures, and draws.
		// The caller binds the shader and sets view/projection/light uniforms first.
		void Draw(Shader& shader, const glm::mat4& world);

		std::size_t PartCount() const { return parts.size(); }
		// Axis-aligned bounds of all parts in model space (node transforms applied). Valid when Ready().
		const glm::vec3& BoundsMin() const { return boundsMin; }
		const glm::vec3& BoundsMax() const { return boundsMax; }
		MaterialTextures& PartMaterial(std::size_t index) { return parts[index].material; }

	private:
		struct Part
		{
			Mesh mesh;
			MaterialTextures material{};
			glm::mat4 local{ 1.0f };
		};

		void ProcessNode(const aiNode& node, const aiScene& scene, const glm::mat4& parentTransform);
		MaterialTextures LoadMaterial(const aiMaterial& material, const aiScene& scene);
		unsigned int LoadMaterialTexture(const aiMaterial& material, const aiScene& scene, int aiType, bool isNormalMap);
		void Release();

		std::vector<Part> parts{};
		std::unordered_map<std::string, unsigned int> texturesLoaded{};	// key: file path or "*N" embedded index
		std::filesystem::path directory{};
		glm::vec3 boundsMin{ 0.0f };
		glm::vec3 boundsMax{ 0.0f };
		bool flipImages{ true };	// OBJ/FBX: v=0 at bottom -> flip. glTF/GLB: v=0 at top -> no flip.
	};
}
