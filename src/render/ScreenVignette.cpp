#include "render/ScreenVignette.h"
#include "tmpBoxing/AssetPath.h" // [temp] Shader path lookup, same as ParticleSystem.

#include <Shader.h>
#include <gl/glew.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>

namespace render
{
	ScreenVignette::ScreenVignette() = default;
	ScreenVignette::~ScreenVignette() = default; // GL cleanup happens in Shutdown().

	bool ScreenVignette::Init()
	{
		shader = std::make_unique<Shader>(
			tmpBoxing::resolveRepoPathString("assets/shaders/post/fullscreen.vs"),
			tmpBoxing::resolveRepoPathString("assets/shaders/post/vignette.fs"));
		// Core profile needs a bound VAO even when the vertex shader builds positions from gl_VertexID.
		glGenVertexArrays(1, &emptyVao);
		return emptyVao != 0;
	}

	void ScreenVignette::Shutdown()
	{
		if (emptyVao != 0) glDeleteVertexArrays(1, &emptyVao);
		emptyVao = 0;
		shader.reset();
	}

	void ScreenVignette::Draw(float zoomWeight, float charge, bool locked, int width, int height)
	{
		// Ease the lock color so it does not flicker when the aim ray grazes an enemy.
		const double now = glfwGetTime();
		const float dt = lastTime < 0.0 ? 0.0f : static_cast<float>(std::min(now - lastTime, 0.1));
		lastTime = now;
		lockBlend += ((locked ? 1.0f : 0.0f) - lockBlend) * (1.0f - std::exp(-10.0f * dt));

		if (!settings.enabled || !shader || emptyVao == 0 || width <= 0 || height <= 0)
			return;

		const float zoom = std::clamp(zoomWeight, 0.0f, 1.0f);
		const float amount = std::clamp(
			settings.idleStrength + (settings.zoomStrength - settings.idleStrength) * zoom
			+ settings.chargeStrength * std::clamp(charge, 0.0f, 1.0f), 0.0f, 1.0f);
		if (amount < 0.003f)
			return;

		GLint prevViewport[4]{};
		glGetIntegerv(GL_VIEWPORT, prevViewport);
		const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
		const GLboolean prevBlend = glIsEnabled(GL_BLEND);
		const GLboolean prevCull = glIsEnabled(GL_CULL_FACE);

		glViewport(0, 0, width, height);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

		shader->Bind();
		shader->SetUniform("amount", amount);
		shader->SetUniform("radius", settings.radiusIdle + (settings.radiusZoom - settings.radiusIdle) * zoom);
		shader->SetUniform("softness", std::max(settings.softness, 0.01f));
		shader->SetUniform("aspect", static_cast<float>(width) / static_cast<float>(height));
		shader->SetUniform("tint", settings.tint + (settings.lockTint - settings.tint) * (lockBlend * zoom));
		glBindVertexArray(emptyVao);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glBindVertexArray(0);

		glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
		if (prevDepthTest) glEnable(GL_DEPTH_TEST);
		if (!prevBlend) glDisable(GL_BLEND);
		if (prevCull) glEnable(GL_CULL_FACE);
	}
}
