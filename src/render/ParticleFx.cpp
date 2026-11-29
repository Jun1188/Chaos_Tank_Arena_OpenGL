#include "render/ParticleFx.h"
#include "game/ArenaScene.h" // Read-only (same as CameraController).

#include <gl/glew.h>
#include <GLFW/glfw3.h>
#include <algorithm>

namespace render
{
	namespace
	{
		constexpr float kTrailInterval = 0.015f;   // Smoke trail spawn interval (s).
		constexpr float kHitMergeRadius = 3.0f;    // Skip sparks for projectiles removed near an enemy-hit explosion.
		constexpr float kLandingMinHeight = 0.85f; // No landing dust for small recoil hops (same value as the main.cpp camera).
	}

	bool ParticleFx::Init()
	{
		return particles.Init();
	}

	void ParticleFx::Shutdown()
	{
		particles.Shutdown();
		prevShots.clear();
	}

	void ParticleFx::Reset()
	{
		particles.Clear();
		prevShots.clear();
		prevAirborne = false;
		airMaxHeight = 0.0f;
		trailTimer = 0.0f;
	}

	void ParticleFx::Update(const game::ArenaScene& scene, const game::PreviewFrame& frame, float rawDeltaTime)
	{
		// Scale by TimeScale so particles slow down during trickshot slow-mo.
		const float scaledDt = std::clamp(rawDeltaTime, 0.0f, 0.1f) * scene.timeScale();
		particles.Update(scaledDt);

		// 1) Enemy hit -> explosion
		for (const game::HitRecord& hit : scene.frameHits())
			particles.EmitBurst({ FxKind::Explosion, hit.point, hit.normal, 1.0f });

		// 2) Projectile spawn/remove/flight
		CollectShots(scene, scaledDt);

		// 3) Landing after a high jump -> dust ring
		if (frame.playerAirborne)
			airMaxHeight = std::max(airMaxHeight, frame.playerHeight);
		if (prevAirborne && !frame.playerAirborne && airMaxHeight > kLandingMinHeight)
		{
			const glm::vec3 ground{ frame.playerPos.x, frame.playerPos.y - frame.playerHeight, frame.playerPos.z }; // [guess] Ground position from heightAboveGround.
			particles.EmitBurst({ FxKind::Dust, ground, glm::vec3{ 0.0f, 1.0f, 0.0f }, std::clamp(airMaxHeight * 0.35f, 0.8f, 1.6f) });
		}
		if (!frame.playerAirborne)
			airMaxHeight = 0.0f;
		prevAirborne = frame.playerAirborne;

		// [debug] F11: spawn an explosion in front of the player (removable; F6-F10 used by bloom/shadow).
		GLFWwindow* window = glfwGetCurrentContext();
		const bool debugKeyDown = window && glfwGetKey(window, GLFW_KEY_F11) == GLFW_PRESS;
		if (debugKeyDown && !debugKeyHeld)
		{
			const glm::vec3 fwd = scene.playerInterpolatedForwardXZ(1.0f);
			particles.EmitBurst({ FxKind::Explosion, frame.playerPos + fwd * 6.0f + glm::vec3{ 0.0f, 0.5f, 0.0f }, glm::vec3{ 0.0f, 1.0f, 0.0f }, 1.5f });
		}
		debugKeyHeld = debugKeyDown;
	}

	// Projectiles have no ID, so match by (owner, velocity). Velocity is constant in flight (ArenaScene::stepProjectiles).
	void ParticleFx::CollectShots(const game::ArenaScene& scene, float scaledDt)
	{
		const auto& projectiles = scene.projectiles();
		std::vector<TrackedShot> current;
		current.reserve(projectiles.size());
		for (const game::Projectile& proj : projectiles)
			current.push_back({ proj.ownerId, proj.velocity, proj.pos, proj.remainingLife, false });

		for (TrackedShot& prev : prevShots)
		{
			TrackedShot* best = nullptr;
			for (TrackedShot& cur : current)
			{
				if (cur.matched || cur.ownerId != prev.ownerId || cur.velocity != prev.velocity)
					continue;
				if (cur.remainingLife > prev.remainingLife + 1e-4f)
					continue;
				if (!best || cur.remainingLife > best->remainingLife)
					best = &cur;
			}

			if (best)
			{
				best->matched = true;
				continue;
			}

			// Removed projectile: none on expiry, explosion already on enemy hit, sparks otherwise (terrain, barricade).
			const bool expired = prev.remainingLife <= scaledDt + 0.02f;
			bool nearHit = false;
			for (const game::HitRecord& hit : scene.frameHits())
				nearHit |= glm::distance(hit.point, prev.position) < kHitMergeRadius;
			if (!expired && !nearHit)
			{
				const glm::vec3 back = -glm::normalize(prev.velocity);
				particles.EmitBurst({ FxKind::ImpactSpark, prev.position, back, 1.0f }); // [guess] Previous-frame position instead of the exact contact point.
			}
		}

		// New projectile -> muzzle flash
		for (std::size_t i = 0; i < current.size(); ++i)
		{
			if (!current[i].matched)
				particles.EmitBurst({ FxKind::MuzzleFlash, projectiles[i].prevPos, current[i].velocity, 1.0f });
		}

		// Projectile in flight: head billboard + smoke trail
		trailTimer += scaledDt;
		const bool emitTrail = trailTimer >= kTrailInterval;
		if (emitTrail)
			trailTimer = 0.0f;
		for (const TrackedShot& shot : current)
		{
			particles.AddBillboard(shot.position, 0.55f, glm::vec4{ 1.0f, 0.8f, 0.4f, 1.0f });
			if (emitTrail)
				particles.EmitBurst({ FxKind::Smoke, shot.position, -shot.velocity, 1.0f });
		}

		prevShots = std::move(current);
		for (TrackedShot& s : prevShots)
			s.matched = false;
	}

	void ParticleFx::Draw(const glm::mat4& view, const glm::mat4& projection)
	{
		particles.Draw(view, projection);
	}
}
