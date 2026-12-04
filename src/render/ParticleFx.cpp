#include "render/ParticleFx.h"

#include <cmath>

namespace render
{
	namespace
	{
		constexpr float kTrailInterval = 0.015f; // Smoke trail spawn interval (s).
	}

	bool ParticleFx::Init()
	{
		return particles.Init();
	}

	void ParticleFx::Shutdown()
	{
		particles.Shutdown();
	}

	void ParticleFx::Reset()
	{
		particles.Clear();
		trailTimer = 0.0f;
	}

	void ParticleFx::Update(float scaledDeltaTime)
	{
		particles.Update(scaledDeltaTime);
	}

	void ParticleFx::EmitShellTrails(const std::vector<shared::ShellView>& shells, float scaledDeltaTime)
	{
		trailTimer += scaledDeltaTime;
		const bool emitSmoke = trailTimer >= kTrailInterval;
		if (emitSmoke)
			trailTimer = std::fmod(trailTimer, kTrailInterval);

		for (const shared::ShellView& shell : shells)
		{
			particles.AddBillboard(shell.position, 0.55f, glm::vec4{ 1.0f, 0.8f, 0.4f, 1.0f });
			if (emitSmoke)
				particles.EmitBurst({ FxKind::Smoke, shell.position, -shell.velocity, 1.0f });
		}
	}

	void ParticleFx::Draw(const glm::mat4& view, const glm::mat4& projection)
	{
		particles.Draw(view, projection);
	}
}
