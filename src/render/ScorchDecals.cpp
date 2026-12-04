#include "render/ScorchDecals.h"
#include "tmpBoxing/AssetPath.h" // [temp] Shader path lookup, same as ParticleSystem.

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
	}

	ScorchDecals::ScorchDecals() = default;
	ScorchDecals::~ScorchDecals() = default; // GL cleanup happens in Shutdown().

	bool ScorchDecals::Init()
	{
		shader = std::make_unique<Shader>(
			tmpBoxing::resolveRepoPathString("assets/shaders/decal/scorch.vs"),
			tmpBoxing::resolveRepoPathString("assets/shaders/decal/scorch.fs"));

		const glm::vec2 corners[4]{ { -1.0f, -1.0f }, { 1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } };
		glGenVertexArrays(1, &vao);
		glGenBuffers(1, &vbo);
		glBindVertexArray(vao);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(corners), corners, GL_STATIC_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(glm::vec2), nullptr);
		glBindVertexArray(0);

		decals.reserve(settings.maxDecals);
		std::println("[render] ScorchDecals ready | max={}", settings.maxDecals);
		return vao != 0;
	}

	void ScorchDecals::Shutdown()
	{
		if (vbo != 0) glDeleteBuffers(1, &vbo);
		if (vao != 0) glDeleteVertexArrays(1, &vao);
		vbo = vao = 0;
		shader.reset();
		Clear();
	}

	void ScorchDecals::Clear()
	{
		decals.clear();
	}

	void ScorchDecals::Spawn(const glm::vec3& position, const glm::vec3& normal, float radius, float strength)
	{
		if (!settings.enabled || radius <= 0.0f || settings.maxDecals == 0)
			return;

		Decal d{};
		d.normal = (glm::dot(normal, normal) > 1e-6f) ? glm::normalize(normal) : glm::vec3{ 0.0f, 1.0f, 0.0f };
		d.position = position + d.normal * settings.surfaceOffset;

		// Random spin around the normal so repeated marks do not look stamped.
		const glm::vec3 helper = (std::abs(d.normal.y) < 0.9f) ? glm::vec3{ 0.0f, 1.0f, 0.0f } : glm::vec3{ 1.0f, 0.0f, 0.0f };
		const glm::vec3 t0 = glm::normalize(glm::cross(d.normal, helper));
		const glm::vec3 b0 = glm::cross(d.normal, t0);
		const float spin = std::uniform_real_distribution<float>{ 0.0f, 2.0f * kPi }(rng);
		d.tangent = t0 * std::cos(spin) + b0 * std::sin(spin);
		d.bitangent = glm::cross(d.normal, d.tangent);
		d.radius = radius * std::uniform_real_distribution<float>{ 0.85f, 1.15f }(rng);
		d.strength = strength;
		d.seed = std::uniform_real_distribution<float>{ 0.0f, 100.0f }(rng);

		if (decals.size() < settings.maxDecals)
		{
			decals.push_back(d);
			return;
		}
		// Full: replace the oldest mark.
		const auto oldest = std::max_element(decals.begin(), decals.end(),
			[](const Decal& a, const Decal& b) { return a.age < b.age; });
		*oldest = d;
	}

	void ScorchDecals::Update(float deltaTime)
	{
		if (deltaTime <= 0.0f)
			return;
		for (Decal& d : decals)
			d.age += deltaTime;
		std::erase_if(decals, [&](const Decal& d) { return d.age >= settings.lifetime; });
	}

	void ScorchDecals::Draw(const glm::mat4& view, const glm::mat4& projection)
	{
		if (!settings.enabled || !shader || vao == 0 || decals.empty())
			return;

		const GLboolean cullWasOn = glIsEnabled(GL_CULL_FACE);
		const GLboolean blendWasOn = glIsEnabled(GL_BLEND);
		GLint prevDepthFunc = GL_LESS;
		glGetIntegerv(GL_DEPTH_FUNC, &prevDepthFunc);

		glDisable(GL_CULL_FACE);
		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LEQUAL);
		glDepthMask(GL_FALSE);
		glEnable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(-2.0f, -2.0f);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

		shader->Bind();
		shader->SetUniform("view", view);
		shader->SetUniform("projection", projection);
		glBindVertexArray(vao);

		const float fadeIn = std::max(settings.fadeIn, 1e-3f);
		const float fadeOut = std::max(settings.fadeOut, 1e-3f);
		const float emberTime = std::max(settings.emberTime, 1e-3f);
		for (const Decal& d : decals)
		{
			const float in = std::clamp(d.age / fadeIn, 0.0f, 1.0f);
			const float out = std::clamp((settings.lifetime - d.age) / fadeOut, 0.0f, 1.0f);
			const float ember = std::clamp(1.0f - d.age / emberTime, 0.0f, 1.0f);

			shader->SetUniform("u_Center", d.position);
			shader->SetUniform("u_Tangent", d.tangent * d.radius);
			shader->SetUniform("u_Bitangent", d.bitangent * d.radius);
			shader->SetUniform("u_Seed", d.seed);
			shader->SetUniform("u_Alpha", settings.opacity * std::min(d.strength, 1.0f) * in * out);
			shader->SetUniform("u_Ember", ember * ember * settings.emberIntensity * d.strength);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}

		glBindVertexArray(0);
		glDisable(GL_POLYGON_OFFSET_FILL);
		glDepthFunc(static_cast<GLenum>(prevDepthFunc));
		glDepthMask(GL_TRUE);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		if (!blendWasOn) glDisable(GL_BLEND);
		if (cullWasOn) glEnable(GL_CULL_FACE);
	}
}
