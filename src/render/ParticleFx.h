#pragma once
#include "render/ParticleSystem.h"
#include <cstdint>
#include <vector>

namespace game
{
	class ArenaScene;
	struct PreviewFrame;
}

namespace render
{
	// Reads game state and turns it into particle events (game code untouched).
	// - New projectile      -> MuzzleFlash
	// - Enemy hit (frameHits) -> Explosion
	// - Projectile removed  -> ImpactSpark (not on lifetime expiry)
	// - Projectile in flight -> smoke trail + head billboard
	// - Player takeoff/landing -> Dust
	// [temp] Once RenderBridge.h FXEvent is agreed, take those events and call EmitBurst instead of Collect.
	class ParticleFx
	{
	public:
		bool Init();
		void Shutdown();
		void Reset();

		// Unused at runtime: main.cpp updateFrameEffects() drives System() directly (EmitBurst/AddBillboard
		// from FXEvents), so Update/CollectShots and their tracking members are not called.
		// Original contract: call right after buildFrame(), before clearFrameHits() (reads frameHits).
		void Update(const game::ArenaScene& scene, const game::PreviewFrame& frame, float rawDeltaTime);
		void Draw(const glm::mat4& view, const glm::mat4& projection);

		ParticleSystem& System() { return particles; }

	private:
		struct TrackedShot
		{
			std::uint32_t ownerId{ 0 };
			glm::vec3 velocity{ 0.0f };
			glm::vec3 position{ 0.0f };
			float remainingLife{ 0.0f };
			bool matched{ false };
		};

		void CollectShots(const game::ArenaScene& scene, float scaledDt);

		ParticleSystem particles;
		std::vector<TrackedShot> prevShots;
		bool prevAirborne{ false };
		float airMaxHeight{ 0.0f };
		bool debugKeyHeld{ false };
		float trailTimer{ 0.0f };
	};
}
