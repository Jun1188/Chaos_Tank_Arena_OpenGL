#pragma once
#include "render/ParticleTextures.h"
#include <glm/glm.hpp>
#include <cstddef>
#include <memory>
#include <random>
#include <vector>

class Shader;

namespace render
{
	// Blend mode. Additive = fire/sparks (brighter when overlapping), Alpha = smoke/dust (sorted back to front).
	enum class ParticleBlend { Additive, Alpha };

	// Sprite drawn on the billboard = layer of the procedural texture array (see ParticleTextures).
	// Glow  : soft radial gradient (flash core, shell head)       -> usually Additive
	// Fire  : noisy flame blob, redder at the rim                  -> Additive
	// Smoke : billowy puff cluster with shading                    -> Alpha
	// Spark : tiny hard core with a faint star                     -> Additive
	// Debris: irregular hard-edged chunk (rocks, wood splinters)   -> Alpha
	// Dust  : broad low-contrast haze                              -> Alpha
	enum class ParticleShape { Glow = 0, Fire, Smoke, Spark, Debris, Dust };
	inline constexpr int kParticleShapeCount = 6;

	struct Particle
	{
		glm::vec3 position{ 0.0f };
		glm::vec3 velocity{ 0.0f };
		glm::vec4 colorStart{ 1.0f };
		glm::vec4 colorEnd{ 1.0f, 1.0f, 1.0f, 0.0f };
		float sizeStart{ 0.5f };
		float sizeEnd{ 0.5f };
		float rotation{ 0.0f };
		float rotationSpeed{ 0.0f };
		float life{ 0.0f };      // Remaining life (s).
		float maxLife{ 1.0f };
		float gravity{ 0.0f };   // Downward accel (m/s^2). Negative rises (smoke).
		float drag{ 0.0f };      // Velocity damping (1/s).
		ParticleBlend blend{ ParticleBlend::Additive };
		ParticleShape shape{ ParticleShape::Glow };
	};

	// Value type mapping game events to render effects (stands in for spec FXEvent; switch to RenderBridge.h type later).
	// ImpactDebris: chunks + grit knocked off a wall/floor (direction = surface normal).
	// MetalShards : hot metal bits from a tank hit (direction = hit normal).
	// MuzzleDust  : ground blast under a firing barrel (position = ground point, direction = shot direction).
	enum class FxKind { MuzzleFlash, Explosion, ImpactSpark, Smoke, Dust, DrumExplosion, ImpactDebris, MetalShards, MuzzleDust };

	struct FxEvent
	{
		FxKind kind{ FxKind::Explosion };
		glm::vec3 position{ 0.0f };
		glm::vec3 direction{ 0.0f, 1.0f, 0.0f }; // Muzzle direction or hit surface normal.
		float scale{ 1.0f };
	};

	// Instanced billboard particle pool, textured from a procedural sprite array.
	// - Fixed-size pool (maxParticles); dead particles swap-removed with the last (no allocation).
	// - One quad VBO + one instance VBO, two glDrawArraysInstanced calls (Alpha -> Additive).
	// - Depth test on, depth write off (glDepthMask(GL_FALSE)).
	class ParticleSystem
	{
	public:
		ParticleSystem();
		~ParticleSystem();
		ParticleSystem(const ParticleSystem&) = delete;
		ParticleSystem& operator=(const ParticleSystem&) = delete;

		bool Init(std::size_t maxParticles = 4096);
		void Shutdown();

		void Emit(const Particle& particle);
		void EmitBurst(const FxEvent& event);

		// One-frame billboard until next Update (projectile head glow, markers).
		void AddBillboard(const glm::vec3& position, float size, const glm::vec4& color, ParticleBlend blend = ParticleBlend::Additive);

		void Update(float deltaTime);
		void Draw(const glm::mat4& view, const glm::mat4& projection);
		void Clear();

		std::size_t AliveCount() const { return particles.size(); }

	private:
		struct InstanceData
		{
			glm::vec4 posSize;   // xyz = world position, w = size
			glm::vec4 color;
			glm::vec2 rotShape;  // x = rotation (rad), y = shape
		};

		float Rand(float lo, float hi);
		glm::vec3 RandDir();
		glm::vec3 RandDirAround(const glm::vec3& axis, float spread);
		InstanceData ToInstance(const Particle& p) const;

		std::vector<Particle> particles;
		std::vector<Particle> billboards;
		std::vector<InstanceData> instances;
		std::size_t capacity{ 0 };
		std::size_t instanceBufferCount{ 0 };

		std::unique_ptr<Shader> shader;
		ParticleTextures textures;
		unsigned int vao{ 0 };
		unsigned int quadVbo{ 0 };
		unsigned int instanceVbo{ 0 };
		bool initialized{ false };

		std::mt19937 rng{ 1234u };
	};
}
