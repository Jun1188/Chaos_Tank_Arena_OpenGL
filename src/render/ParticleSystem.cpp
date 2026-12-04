#include "render/ParticleSystem.h"
#include "tmpBoxing/AssetPath.h" // [temp] Shader path lookup. Replace with a render path helper when tmpBoxing is removed.

#include <Shader.h>
#include <gl/glew.h>
#include <algorithm>
#include <cmath>
#include <print>

namespace render
{
	namespace
	{
		constexpr float kPi = 3.14159265358979323846f;
		constexpr float kGroundY = 0.0f; // Arena floor height (dev log 1.4 coordinate convention).

		glm::vec3 AnyPerpendicular(const glm::vec3& v)
		{
			const glm::vec3 helper = (std::abs(v.y) < 0.9f) ? glm::vec3{ 0.0f, 1.0f, 0.0f } : glm::vec3{ 1.0f, 0.0f, 0.0f };
			return glm::normalize(glm::cross(v, helper));
		}
	}

	ParticleSystem::ParticleSystem() = default;
	ParticleSystem::~ParticleSystem() = default;

	bool ParticleSystem::Init(std::size_t maxParticles)
	{
		if (initialized)
			return true;

		capacity = maxParticles;
		particles.reserve(capacity);
		instances.reserve(capacity + 256);

		shader = std::make_unique<Shader>(
			tmpBoxing::resolveRepoPathString("assets/shaders/particle.vs"),
			tmpBoxing::resolveRepoPathString("assets/shaders/particle.fs"));

		textures.Create(128);

		// Camera-facing unit quad, expanded by view right/up in the vertex shader.
		const glm::vec2 corners[4]{ { -0.5f, -0.5f }, { 0.5f, -0.5f }, { -0.5f, 0.5f }, { 0.5f, 0.5f } };

		glGenVertexArrays(1, &vao);
		glGenBuffers(1, &quadVbo);
		glGenBuffers(1, &instanceVbo);

		glBindVertexArray(vao);
		glBindBuffer(GL_ARRAY_BUFFER, quadVbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(corners), corners, GL_STATIC_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(glm::vec2), nullptr);

		glBindBuffer(GL_ARRAY_BUFFER, instanceVbo);
		instanceBufferCount = capacity + 256;
		glBufferData(GL_ARRAY_BUFFER, sizeof(InstanceData) * instanceBufferCount, nullptr, GL_DYNAMIC_DRAW);
		const GLsizei stride = sizeof(InstanceData);
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(InstanceData, posSize));
		glVertexAttribDivisor(1, 1);
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(InstanceData, color));
		glVertexAttribDivisor(2, 1);
		glEnableVertexAttribArray(3);
		glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(InstanceData, rotShape));
		glVertexAttribDivisor(3, 1);
		glBindVertexArray(0);

		initialized = true;
		std::println("[render] ParticleSystem ready | capacity={}", capacity);
		return true;
	}

	void ParticleSystem::Shutdown()
	{
		if (instanceVbo) glDeleteBuffers(1, &instanceVbo);
		if (quadVbo) glDeleteBuffers(1, &quadVbo);
		if (vao) glDeleteVertexArrays(1, &vao);
		instanceVbo = quadVbo = vao = 0;
		textures.Destroy();
		shader.reset();
		Clear();
		initialized = false;
	}

	void ParticleSystem::Emit(const Particle& particle)
	{
		if (particles.size() >= capacity)
			return; // Drop new particles when the pool is full.
		Particle p = particle;
		p.life = p.maxLife;
		particles.push_back(p);
	}

	void ParticleSystem::AddBillboard(const glm::vec3& position, float size, const glm::vec4& color, ParticleBlend blend)
	{
		Particle p{};
		p.position = position;
		p.sizeStart = p.sizeEnd = size;
		p.colorStart = p.colorEnd = color;
		p.blend = blend;
		p.life = p.maxLife = 1.0f;
		billboards.push_back(p);
	}

	void ParticleSystem::Clear()
	{
		particles.clear();
		billboards.clear();
	}

	void ParticleSystem::Update(float deltaTime)
	{
		billboards.clear();
		if (deltaTime <= 0.0f)
			return;

		for (std::size_t i = 0; i < particles.size();)
		{
			Particle& p = particles[i];
			p.life -= deltaTime;
			if (p.life <= 0.0f)
			{
				p = particles.back(); // Remove: swap with the last element.
				particles.pop_back();
				continue;
			}

			p.velocity.y -= p.gravity * deltaTime;
			p.velocity *= std::exp(-p.drag * deltaTime);
			p.position += p.velocity * deltaTime;
			p.rotation += p.rotationSpeed * deltaTime;

			// Bounce and slide on the floor (debris, sparks).
			if (p.position.y < kGroundY && p.velocity.y < 0.0f)
			{
				p.position.y = kGroundY;
				p.velocity.y *= -0.3f;
				p.velocity.x *= 0.6f;
				p.velocity.z *= 0.6f;
			}
			++i;
		}
	}

	ParticleSystem::InstanceData ParticleSystem::ToInstance(const Particle& p) const
	{
		const float t = 1.0f - std::clamp(p.life / p.maxLife, 0.0f, 1.0f); // 0 = just spawned, 1 = about to die
		InstanceData d{};
		d.posSize = glm::vec4{ p.position, glm::mix(p.sizeStart, p.sizeEnd, t) };
		d.color = glm::mix(p.colorStart, p.colorEnd, t);
		d.rotShape = glm::vec2{ p.rotation, static_cast<float>(p.shape) };
		return d;
	}

	void ParticleSystem::Draw(const glm::mat4& view, const glm::mat4& projection)
	{
		if (!initialized || (particles.empty() && billboards.empty()))
			return;

		// 1) Alpha particles far to near, 2) Additive in any order.
		const glm::vec3 camPos = glm::vec3(glm::inverse(view)[3]);
		std::vector<const Particle*> alphaList;
		std::vector<const Particle*> additiveList;
		alphaList.reserve(particles.size());
		additiveList.reserve(particles.size() + billboards.size());
		for (const auto* src : { &particles, &billboards })
			for (const Particle& p : *src)
				(p.blend == ParticleBlend::Alpha ? alphaList : additiveList).push_back(&p);

		std::sort(alphaList.begin(), alphaList.end(), [&](const Particle* a, const Particle* b)
			{
				const glm::vec3 da = a->position - camPos;
				const glm::vec3 db = b->position - camPos;
				return glm::dot(da, da) > glm::dot(db, db);
			});

		instances.clear();
		for (const Particle* p : alphaList) instances.push_back(ToInstance(*p));
		for (const Particle* p : additiveList) instances.push_back(ToInstance(*p));

		glBindBuffer(GL_ARRAY_BUFFER, instanceVbo);
		if (instances.size() > instanceBufferCount)
			instanceBufferCount = instances.size() * 2; // Grow the GPU buffer only when billboards pile up.
		glBufferData(GL_ARRAY_BUFFER, sizeof(InstanceData) * instanceBufferCount, nullptr, GL_DYNAMIC_DRAW); // orphaning
		glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(InstanceData) * instances.size(), instances.data());

		// Save GL state, then set particle state.
		const GLboolean cullWasOn = glIsEnabled(GL_CULL_FACE);
		glDisable(GL_CULL_FACE);
		glEnable(GL_DEPTH_TEST);
		glDepthMask(GL_FALSE);
		glEnable(GL_BLEND);

		shader->Bind();
		shader->SetUniform("view", view);
		shader->SetUniform("projection", projection);
		shader->SetUniform("spriteAtlas", 0);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D_ARRAY, textures.Handle());
		glBindVertexArray(vao);

		const GLsizei alphaCount = static_cast<GLsizei>(alphaList.size());
		const GLsizei additiveCount = static_cast<GLsizei>(additiveList.size());
		if (alphaCount > 0)
		{
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glDrawArraysInstancedBaseInstance(GL_TRIANGLE_STRIP, 0, 4, alphaCount, 0);
		}
		if (additiveCount > 0)
		{
			glBlendFunc(GL_SRC_ALPHA, GL_ONE);
			glDrawArraysInstancedBaseInstance(GL_TRIANGLE_STRIP, 0, 4, additiveCount, alphaCount);
		}
		glBindVertexArray(0);
		glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

		// Restore the default state other passes expect.
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glDisable(GL_BLEND);
		glDepthMask(GL_TRUE);
		if (cullWasOn) glEnable(GL_CULL_FACE);
	}

	// ---------------------------------------------------------------- Effect presets
	// Values are eyeballed; tweak freely.

	float ParticleSystem::Rand(float lo, float hi)
	{
		return std::uniform_real_distribution<float>{ lo, hi }(rng);
	}

	glm::vec3 ParticleSystem::RandDir()
	{
		const float z = Rand(-1.0f, 1.0f);
		const float a = Rand(0.0f, 2.0f * kPi);
		const float r = std::sqrt(1.0f - z * z);
		return { r * std::cos(a), z, r * std::sin(a) };
	}

	// Random direction in a cone around axis (spread 0 = axis, 1 = about a hemisphere).
	glm::vec3 ParticleSystem::RandDirAround(const glm::vec3& axis, float spread)
	{
		const glm::vec3 n = glm::normalize(axis);
		const glm::vec3 t = AnyPerpendicular(n);
		const glm::vec3 b = glm::cross(n, t);
		const float a = Rand(0.0f, 2.0f * kPi);
		const float r = Rand(0.0f, spread);
		return glm::normalize(n + (t * std::cos(a) + b * std::sin(a)) * r);
	}

	void ParticleSystem::EmitBurst(const FxEvent& e)
	{
		const float s = e.scale;
		const glm::vec3 dir = (glm::dot(e.direction, e.direction) > 1e-6f) ? glm::normalize(e.direction) : glm::vec3{ 0.0f, 1.0f, 0.0f };

		auto fire = [&](int count, float speedLo, float speedHi, float spread, float sizeLo, float sizeHi, float lifeLo, float lifeHi)
			{
				for (int i = 0; i < count; ++i)
				{
					Particle p{};
					p.position = e.position;
					p.velocity = RandDirAround(dir, spread) * Rand(speedLo, speedHi) * s;
					p.colorStart = { 1.0f, Rand(0.75f, 0.95f), 0.35f, 1.0f };
					p.colorEnd = { 1.0f, 0.25f, 0.05f, 0.0f };
					p.sizeStart = Rand(sizeLo, sizeHi) * s;
					p.sizeEnd = p.sizeStart * 0.3f;
					p.maxLife = Rand(lifeLo, lifeHi);
					p.drag = 4.0f;
					p.shape = ParticleShape::Fire;
					p.rotation = Rand(0.0f, 2.0f * kPi);
					p.rotationSpeed = Rand(-3.0f, 3.0f);
					Emit(p);
				}
			};

		auto sparks = [&](int count, float speedLo, float speedHi, float spread)
			{
				for (int i = 0; i < count; ++i)
				{
					Particle p{};
					p.position = e.position;
					p.velocity = RandDirAround(dir, spread) * Rand(speedLo, speedHi) * s;
					p.colorStart = { 1.0f, 0.95f, 0.7f, 1.0f };
					p.colorEnd = { 1.0f, 0.45f, 0.1f, 0.0f };
					p.sizeStart = Rand(0.10f, 0.18f) * s;
					p.sizeEnd = 0.04f * s;
					p.maxLife = Rand(0.35f, 0.75f);
					p.gravity = 9.8f;
					p.drag = 1.0f;
					p.shape = ParticleShape::Spark;
					Emit(p);
				}
			};

		auto smoke = [&](int count, float speed, float sizeLo, float sizeHi, float lifeLo, float lifeHi, float gray)
			{
				for (int i = 0; i < count; ++i)
				{
					Particle p{};
					p.position = e.position + RandDir() * 0.2f * s;
					p.velocity = (RandDirAround(dir, 1.0f) * speed + glm::vec3{ 0.0f, 0.6f, 0.0f }) * s;
					p.colorStart = { gray, gray, gray, 0.55f };
					p.colorEnd = { gray * 0.6f, gray * 0.6f, gray * 0.6f, 0.0f };
					p.sizeStart = Rand(sizeLo, sizeHi) * s;
					p.sizeEnd = p.sizeStart * 3.0f;
					p.maxLife = Rand(lifeLo, lifeHi);
					p.gravity = -0.6f; // Rises slowly.
					p.drag = 2.0f;
					p.rotation = Rand(0.0f, 2.0f * kPi);
					p.rotationSpeed = Rand(-0.8f, 0.8f);
					p.blend = ParticleBlend::Alpha;
					p.shape = ParticleShape::Smoke;
					Emit(p);
				}
			};

		// Solid chunks that fly out, fall, bounce on the floor and fade near the end of their life.
		// color = base color, each piece gets a small random brightness change.
		auto chunks = [&](int count, const glm::vec3& axis, float spread, float speedLo, float speedHi,
			const glm::vec3& color, float sizeLo, float sizeHi, float lifeLo, float lifeHi)
			{
				for (int i = 0; i < count; ++i)
				{
					Particle p{};
					p.position = e.position + axis * 0.05f;
					p.velocity = RandDirAround(axis, spread) * Rand(speedLo, speedHi) * s;
					const glm::vec3 c = color * Rand(0.75f, 1.2f);
					p.colorStart = { c, 1.0f };
					p.colorEnd = { c * 0.7f, 0.0f };
					p.sizeStart = Rand(sizeLo, sizeHi) * s;
					p.sizeEnd = p.sizeStart * 0.8f;
					p.maxLife = Rand(lifeLo, lifeHi);
					p.gravity = 12.0f;
					p.drag = 0.5f;
					p.rotation = Rand(0.0f, 2.0f * kPi);
					p.rotationSpeed = Rand(-14.0f, 14.0f);
					p.blend = ParticleBlend::Alpha;
					p.shape = ParticleShape::Debris;
					Emit(p);
				}
			};

		auto dustPuff = [&](int count, const glm::vec3& axis, float speed, const glm::vec3& color, float alpha,
			float sizeLo, float sizeHi, float lifeLo, float lifeHi)
			{
				for (int i = 0; i < count; ++i)
				{
					Particle p{};
					p.position = e.position + RandDir() * 0.15f * s;
					p.velocity = (RandDirAround(axis, 0.9f) * speed * Rand(0.5f, 1.0f) + glm::vec3{ 0.0f, 0.3f, 0.0f }) * s;
					p.colorStart = { color, alpha };
					p.colorEnd = { color * 0.9f, 0.0f };
					p.sizeStart = Rand(sizeLo, sizeHi) * s;
					p.sizeEnd = p.sizeStart * 2.6f;
					p.maxLife = Rand(lifeLo, lifeHi);
					p.gravity = -0.2f;
					p.drag = 3.0f;
					p.rotation = Rand(0.0f, 2.0f * kPi);
					p.rotationSpeed = Rand(-0.6f, 0.6f);
					p.blend = ParticleBlend::Alpha;
					p.shape = ParticleShape::Dust;
					Emit(p);
				}
			};

		switch (e.kind)
		{
		case FxKind::MuzzleFlash:
			fire(8, 3.0f, 9.0f, 0.35f, 0.35f, 0.6f, 0.06f, 0.14f);
			smoke(4, 1.5f, 0.25f, 0.4f, 0.5f, 0.9f, 0.55f);
			break;

		case FxKind::Explosion:
		{
			Particle core{}; // Instant flash.
			core.position = e.position;
			core.colorStart = { 1.0f, 0.95f, 0.75f, 1.0f };
			core.colorEnd = { 1.0f, 0.4f, 0.1f, 0.0f };
			core.sizeStart = 1.2f * s;
			core.sizeEnd = 4.0f * s;
			core.maxLife = 0.22f;
			Emit(core);

			fire(16, 2.0f, 7.0f, 1.6f, 0.6f, 1.1f, 0.3f, 0.6f);
			sparks(20, 6.0f, 13.0f, 1.2f);
			smoke(12, 1.2f, 0.6f, 1.0f, 1.2f, 2.0f, 0.35f);

			for (int i = 0; i < 10; ++i) // Dark debris (falls with gravity).
			{
				Particle p{};
				p.position = e.position;
				p.velocity = RandDirAround(glm::vec3{ 0.0f, 1.0f, 0.0f }, 1.2f) * Rand(4.0f, 9.0f) * s;
				p.colorStart = { 0.12f, 0.10f, 0.08f, 1.0f };
				p.colorEnd = { 0.12f, 0.10f, 0.08f, 0.0f };
				p.sizeStart = p.sizeEnd = Rand(0.12f, 0.25f) * s;
				p.maxLife = Rand(0.9f, 1.4f);
				p.gravity = 9.8f;
				p.rotationSpeed = Rand(-8.0f, 8.0f);
				p.blend = ParticleBlend::Alpha;
				p.shape = ParticleShape::Debris;
				Emit(p);
			}
			break;
		}

		case FxKind::DrumExplosion:
		{
			// Oil drum: bigger, lower and darker than the tank Explosion. ~85 particles per drum,
			// so a chain of drums 0.13 s apart stays well inside the 4096 pool.
			// e.position is the drum center; the ground sits roughly one half-height below it.
			const glm::vec3 up{ 0.0f, 1.0f, 0.0f };
			const glm::vec3 ground = e.position - glm::vec3{ 0.0f, 0.8f * s, 0.0f };

			Particle core{}; // Big flash.
			core.position = e.position + glm::vec3{ 0.0f, 0.3f * s, 0.0f };
			core.colorStart = { 1.0f, 0.92f, 0.65f, 1.0f };
			core.colorEnd = { 1.0f, 0.35f, 0.05f, 0.0f };
			core.sizeStart = 1.8f * s;
			core.sizeEnd = 6.0f * s;
			core.maxLife = 0.30f;
			Emit(core);

			// Mushroom column: fire rising in a narrow cone.
			for (int i = 0; i < 24; ++i)
			{
				Particle p{};
				p.position = e.position + RandDir() * 0.3f * s;
				p.velocity = RandDirAround(up, 0.55f) * Rand(4.0f, 10.0f) * s;
				p.colorStart = { 1.0f, Rand(0.6f, 0.85f), 0.25f, 1.0f };
				p.colorEnd = { 0.9f, 0.18f, 0.03f, 0.0f };
				p.sizeStart = Rand(0.8f, 1.4f) * s;
				p.sizeEnd = p.sizeStart * 0.5f;
				p.maxLife = Rand(0.45f, 0.8f);
				p.drag = 3.0f;
				p.gravity = -1.5f; // Hot air keeps lifting.
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.rotationSpeed = Rand(-3.0f, 3.0f);
				p.shape = ParticleShape::Fire;
				Emit(p);
			}

			// Fire ring rolling out along the ground.
			for (int i = 0; i < 16; ++i)
			{
				const float a = (2.0f * kPi * i) / 16.0f + Rand(-0.15f, 0.15f);
				const glm::vec3 out{ std::cos(a), 0.0f, std::sin(a) };
				Particle p{};
				p.position = ground + out * 0.5f * s + glm::vec3{ 0.0f, 0.25f * s, 0.0f };
				p.velocity = (out * Rand(6.0f, 9.0f) + glm::vec3{ 0.0f, Rand(0.3f, 1.0f), 0.0f }) * s;
				p.colorStart = { 1.0f, Rand(0.55f, 0.75f), 0.2f, 1.0f };
				p.colorEnd = { 0.8f, 0.15f, 0.02f, 0.0f };
				p.sizeStart = Rand(0.7f, 1.0f) * s;
				p.sizeEnd = p.sizeStart * 0.6f;
				p.maxLife = Rand(0.35f, 0.55f);
				p.drag = 4.5f;
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.shape = ParticleShape::Fire;
				Emit(p);
			}

			// Thick black oil smoke, slow and long-lived.
			for (int i = 0; i < 18; ++i)
			{
				Particle p{};
				p.position = e.position + RandDir() * 0.6f * s + glm::vec3{ 0.0f, 0.5f * s, 0.0f };
				p.velocity = (RandDirAround(up, 0.9f) * Rand(0.8f, 2.2f) + glm::vec3{ 0.0f, 0.8f, 0.0f }) * s;
				const float g = Rand(0.05f, 0.12f);
				p.colorStart = { g, g, g, 0.8f };
				p.colorEnd = { g * 1.5f, g * 1.5f, g * 1.5f, 0.0f };
				p.sizeStart = Rand(0.9f, 1.4f) * s;
				p.sizeEnd = p.sizeStart * 3.5f;
				p.maxLife = Rand(2.0f, 3.0f);
				p.gravity = -0.5f;
				p.drag = 1.5f;
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.rotationSpeed = Rand(-0.6f, 0.6f);
				p.blend = ParticleBlend::Alpha;
				p.shape = ParticleShape::Smoke;
				Emit(p);
			}

			// Brown wood splinters (fall with gravity).
			for (int i = 0; i < 14; ++i)
			{
				Particle p{};
				p.position = e.position;
				p.velocity = RandDirAround(up, 1.4f) * Rand(5.0f, 11.0f) * s;
				const glm::vec3 wood{ Rand(0.32f, 0.45f), Rand(0.20f, 0.27f), Rand(0.10f, 0.14f) };
				p.colorStart = { wood, 1.0f };
				p.colorEnd = { wood * 0.6f, 0.0f };
				p.sizeStart = p.sizeEnd = Rand(0.15f, 0.3f) * s;
				p.maxLife = Rand(1.0f, 1.6f);
				p.gravity = 9.8f;
				p.drag = 0.6f;
				p.rotationSpeed = Rand(-10.0f, 10.0f);
				p.blend = ParticleBlend::Alpha;
				p.shape = ParticleShape::Debris;
				Emit(p);
			}

			// Low dust ring on the ground.
			for (int i = 0; i < 12; ++i)
			{
				const float a = (2.0f * kPi * i) / 12.0f + Rand(-0.1f, 0.1f);
				const glm::vec3 out{ std::cos(a), 0.0f, std::sin(a) };
				Particle p{};
				p.position = ground + out * 0.8f * s + glm::vec3{ 0.0f, 0.1f, 0.0f };
				p.velocity = (out * Rand(3.5f, 5.5f) + glm::vec3{ 0.0f, Rand(0.2f, 0.6f), 0.0f }) * s;
				p.colorStart = { 0.55f, 0.48f, 0.38f, 0.55f };
				p.colorEnd = { 0.50f, 0.45f, 0.36f, 0.0f };
				p.sizeStart = Rand(0.6f, 0.9f) * s;
				p.sizeEnd = p.sizeStart * 3.0f;
				p.maxLife = Rand(0.8f, 1.2f);
				p.drag = 2.5f;
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.blend = ParticleBlend::Alpha;
				p.shape = ParticleShape::Dust;
				Emit(p);
			}
			break;
		}

		case FxKind::ImpactSpark:
			sparks(12, 4.0f, 9.0f, 0.9f);
			fire(4, 1.0f, 3.0f, 0.8f, 0.3f, 0.5f, 0.08f, 0.15f);
			smoke(3, 0.8f, 0.3f, 0.5f, 0.6f, 1.0f, 0.5f);
			break;

		case FxKind::Smoke:
			smoke(1, 0.2f, 0.15f, 0.25f, 0.35f, 0.55f, 0.7f);
			break;

		case FxKind::ImpactDebris:
		{
			// Floor-ish normals throw dirt, wall normals throw concrete.
			const bool floorHit = dir.y > 0.6f;
			const glm::vec3 material = floorHit ? glm::vec3{ 0.30f, 0.25f, 0.19f } : glm::vec3{ 0.40f, 0.39f, 0.37f };
			chunks(9, dir, 0.9f, 3.5f, 8.0f, material, 0.12f, 0.24f, 1.2f, 2.0f);   // chunks
			chunks(14, dir, 1.1f, 5.0f, 11.0f, material, 0.05f, 0.09f, 0.7f, 1.3f); // grit
			dustPuff(6, dir, 2.2f, material * 1.6f, 0.45f, 0.35f, 0.6f, 0.9f, 1.5f);
			break;
		}

		case FxKind::MetalShards:
		{
			chunks(8, dir, 1.0f, 4.0f, 10.0f, glm::vec3{ 0.22f, 0.22f, 0.24f }, 0.08f, 0.16f, 0.9f, 1.5f);
			// Glowing hot bits (additive, so they also feed bloom).
			for (int i = 0; i < 10; ++i)
			{
				Particle p{};
				p.position = e.position;
				p.velocity = RandDirAround(dir, 1.1f) * Rand(5.0f, 12.0f) * s;
				p.colorStart = { 1.0f, 0.62f, 0.25f, 1.0f };
				p.colorEnd = { 0.6f, 0.12f, 0.02f, 0.0f };
				p.sizeStart = Rand(0.07f, 0.12f) * s;
				p.sizeEnd = p.sizeStart * 0.6f;
				p.maxLife = Rand(0.5f, 1.0f);
				p.gravity = 11.0f;
				p.drag = 0.6f;
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.rotationSpeed = Rand(-12.0f, 12.0f);
				p.shape = ParticleShape::Debris;
				Emit(p);
			}
			break;
		}

		case FxKind::MuzzleDust:
		{
			// Ground blast under the barrel: dust pushed forward and sideways, a few pebbles kicked up.
			glm::vec3 flat{ dir.x, 0.0f, dir.z };
			flat = (glm::dot(flat, flat) > 1e-4f) ? glm::normalize(flat) : glm::vec3{ 0.0f, 0.0f, -1.0f };
			const glm::vec3 side{ -flat.z, 0.0f, flat.x };
			for (int i = 0; i < 12; ++i)
			{
				const float lateral = Rand(-1.0f, 1.0f);
				const glm::vec3 out = glm::normalize(flat * Rand(0.6f, 1.0f) + side * lateral);
				Particle p{};
				p.position = e.position + out * 0.4f * s + glm::vec3{ 0.0f, 0.1f, 0.0f };
				p.velocity = (out * Rand(3.0f, 6.0f) + glm::vec3{ 0.0f, Rand(0.2f, 0.7f), 0.0f }) * s;
				p.colorStart = { 0.60f, 0.53f, 0.41f, 0.42f };
				p.colorEnd = { 0.55f, 0.50f, 0.40f, 0.0f };
				p.sizeStart = Rand(0.35f, 0.6f) * s;
				p.sizeEnd = p.sizeStart * 2.8f;
				p.maxLife = Rand(0.6f, 1.0f);
				p.drag = 3.0f;
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.blend = ParticleBlend::Alpha;
				p.shape = ParticleShape::Dust;
				Emit(p);
			}
			chunks(6, glm::normalize(flat + glm::vec3{ 0.0f, 1.2f, 0.0f }), 0.7f, 2.5f, 5.0f,
				glm::vec3{ 0.30f, 0.25f, 0.19f }, 0.05f, 0.1f, 0.6f, 1.0f);
			break;
		}

		case FxKind::Dust:
			for (int i = 0; i < 18; ++i) // Ring spreading along the ground.
			{
				const float a = (2.0f * kPi * i) / 18.0f + Rand(-0.1f, 0.1f);
				const glm::vec3 out{ std::cos(a), 0.0f, std::sin(a) };
				Particle p{};
				p.position = e.position + out * 0.6f * s + glm::vec3{ 0.0f, 0.1f, 0.0f };
				p.velocity = (out * Rand(2.5f, 4.5f) + glm::vec3{ 0.0f, Rand(0.2f, 0.8f), 0.0f }) * s;
				p.colorStart = { 0.62f, 0.55f, 0.42f, 0.5f };
				p.colorEnd = { 0.55f, 0.50f, 0.40f, 0.0f };
				p.sizeStart = Rand(0.4f, 0.6f) * s;
				p.sizeEnd = p.sizeStart * 2.8f;
				p.maxLife = Rand(0.6f, 1.0f);
				p.drag = 2.5f;
				p.rotation = Rand(0.0f, 2.0f * kPi);
				p.blend = ParticleBlend::Alpha;
				p.shape = ParticleShape::Dust;
				Emit(p);
			}
			break;
		}
	}
}
