#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

class Shader;

namespace render
{
	class TexturedModel;

	// [render:props] Meshy map/debris props (assets/props/*.glb). README there lists sizes and origins.
	enum class PropMesh : int
	{
		Barricade = 0,
		Ramp,
		WallCover,
		WallFort,
		LaneMarker,
		DebrisWood,
		DebrisConcrete,
		DebrisMetal,
		Count,
	};

	// Draws the Meshy props with render::TexturedModel (multi-texture material path) and
	// assets/shaders/props/prop.{vs,fs} (sun + shadow map + dynamic lights, same look as the tanks).
	// Box-shaped draws take the same matrix as shared::PreviewBoxItem::worldMatrix: a unit cube
	// [-0.5, 0.5]^3 mapped onto the collision box, so the mesh always matches what the game collides with.
	class PropModels
	{
	public:
		using PathResolver = std::function<std::filesystem::path(std::string_view repoRelative)>;

		PropModels();
		~PropModels();
		PropModels(const PropModels&) = delete;
		PropModels& operator=(const PropModels&) = delete;

		// resolve turns "assets/..." into a path that exists from the repo root or next to the exe.
		bool Init(const PathResolver& resolve);
		void Shutdown();

		bool Ready(PropMesh mesh) const;
		bool AnyWallReady() const { return Ready(PropMesh::WallFort) || Ready(PropMesh::WallCover); }

		// Camera for the following draws. Each draw binds its own program, so other draws may come in between.
		void SetCamera(const glm::mat4& view, const glm::mat4& projection);

		// Mesh bounds stretched onto the box (barricade, lane marker).
		void DrawFitted(PropMesh mesh, const glm::mat4& boxWorld, const glm::vec3& tint, float alpha);
		// Mesh as authored (about 1 m long) under world; used for flying debris.
		void DrawNative(PropMesh mesh, const glm::mat4& world, const glm::vec3& tint, float alpha);
		// Wall box tiled with modules along its long side. Tall walls use the fort module, low walls the cover module.
		void DrawWall(const glm::mat4& boxWorld, const glm::vec3& tint, float alpha);
		// Ramp deck box (thin tilted slab). Draws the rising half of ramp-desert from the lip to the crest.
		void DrawRamp(const glm::mat4& deckWorld, const glm::vec3& tint, float alpha);

	private:
		glm::mat4 FitToUnitBox(PropMesh mesh) const;
		void DrawMesh(PropMesh mesh, const glm::mat4& world, const glm::vec3& tint, float alpha,
			const glm::vec4& clipPlane = glm::vec4{ 0.0f, 0.0f, 0.0f, 1.0f });

		std::unique_ptr<Shader> shader{};
		std::vector<std::unique_ptr<TexturedModel>> models{};	// indexed by PropMesh; vector keeps TexturedModel incomplete here
		glm::mat4 view{ 1.0f };
		glm::mat4 projection{ 1.0f };
		glm::vec3 viewPos{ 0.0f };
	};
}
