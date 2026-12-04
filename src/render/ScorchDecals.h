#pragma once
#include <glm/glm.hpp>
#include <cstddef>
#include <memory>
#include <random>
#include <vector>

class Shader;

namespace render
{
	// Scorch (soot) decal settings. Changes apply from the next frame.
	struct ScorchSettings
	{
		bool enabled{ true };
		std::size_t maxDecals{ 96 };  // Pool size; the oldest mark is replaced when full.
		float lifetime{ 35.0f };      // Seconds a mark stays (including the fade out).
		float fadeOut{ 6.0f };        // Seconds of fade at the end of the lifetime.
		float fadeIn{ 0.06f };        // Seconds to reach full darkness after the hit.
		float opacity{ 0.88f };       // Overall soot darkness.
		float emberTime{ 1.8f };      // Seconds the hot glowing specks last.
		float emberIntensity{ 2.6f }; // HDR brightness of the specks (>1 feeds bloom).
		float surfaceOffset{ 0.012f };// Lift along the normal against z-fighting (m).
	};

	// Flat procedural decals (no texture) laid on hit surfaces. The quad is oriented to the
	// surface normal, so walls, the floor and ramps all work as long as the surface is planar.
	// Drawn after opaque geometry: depth test on, depth write off, polygon offset.
	class ScorchDecals
	{
	public:
		ScorchDecals();
		~ScorchDecals();
		ScorchDecals(const ScorchDecals&) = delete;
		ScorchDecals& operator=(const ScorchDecals&) = delete;

		bool Init();
		void Shutdown();
		void Clear();

		// radius in meters. strength scales opacity and ember glow (0..1+).
		void Spawn(const glm::vec3& position, const glm::vec3& normal, float radius, float strength = 1.0f);
		void Update(float deltaTime);
		void Draw(const glm::mat4& view, const glm::mat4& projection);

		ScorchSettings& Settings() { return settings; }
		std::size_t Count() const { return decals.size(); }

	private:
		struct Decal
		{
			glm::vec3 position{ 0.0f };
			glm::vec3 normal{ 0.0f, 1.0f, 0.0f };
			glm::vec3 tangent{ 1.0f, 0.0f, 0.0f };
			glm::vec3 bitangent{ 0.0f, 0.0f, 1.0f };
			float radius{ 1.0f };
			float strength{ 1.0f };
			float age{ 0.0f };
			float seed{ 0.0f };
		};

		ScorchSettings settings{};
		std::vector<Decal> decals;
		std::unique_ptr<Shader> shader;
		unsigned int vao{ 0 };
		unsigned int vbo{ 0 };
		std::mt19937 rng{ 4321u };
	};
}
