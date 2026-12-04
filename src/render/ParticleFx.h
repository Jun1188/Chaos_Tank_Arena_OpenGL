#pragma once
#include "render/ParticleSystem.h"
#include "shared/RenderBridge.h"

#include <vector>

namespace render
{
	// Owns the particle pool and the per-frame effects that only need shared render data.
	// One-shot bursts come from shared::FXEvent (mapped in main.cpp updateFrameEffects),
	// so this class does not read game types.
	class ParticleFx
	{
	public:
		bool Init();
		void Shutdown();
		void Reset();

		// Ages particles. Pass the time-scaled delta so slow-mo slows particles too.
		void Update(float scaledDeltaTime);
		// Shell head billboard + smoke trail for every shell in flight (call after Update).
		void EmitShellTrails(const std::vector<shared::ShellView>& shells, float scaledDeltaTime);
		void Draw(const glm::mat4& view, const glm::mat4& projection);

		ParticleSystem& System() { return particles; }

	private:
		ParticleSystem particles;
		float trailTimer{ 0.0f };
	};
}
