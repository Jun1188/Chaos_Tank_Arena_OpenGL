#include <render/ShadowMap.h>

#include <gl/glew.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <print>

namespace render
{
	ShadowMap& MainLightShadow()
	{
		static ShadowMap instance{};
		return instance;
	}

	bool ShadowMap::Init(int res)
	{
		if (ready)
			return true;

		resolution = res;

		glGenTextures(1, &depthTexture);
		glBindTexture(GL_TEXTURE_2D, depthTexture);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, resolution, resolution, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
		// NEAREST since PCF is done in the shader. Outside bounds depth = 1.0 (no shadow).
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
		const float border[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
		glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
		glBindTexture(GL_TEXTURE_2D, 0);

		GLint prevFbo{ 0 };
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

		glGenFramebuffers(1, &fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTexture, 0);
		glDrawBuffer(GL_NONE);
		glReadBuffer(GL_NONE);
		const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));

		if (status != GL_FRAMEBUFFER_COMPLETE)
		{
			std::println("[ShadowMap] FBO incomplete (0x{:X}). Shadows disabled", status);
			Shutdown();
			return false;
		}

		ready = true;
		UpdateLightMatrix();
		std::println("[ShadowMap] ready | {}x{} | F9: shadows ON/OFF, F10: PCF kernel", resolution, resolution);
		return true;
	}

	void ShadowMap::Shutdown()
	{
		if (fbo != 0)
			glDeleteFramebuffers(1, &fbo);
		if (depthTexture != 0)
			glDeleteTextures(1, &depthTexture);
		fbo = 0;
		depthTexture = 0;
		ready = false;
	}

	void ShadowMap::SetLightDirection(const glm::vec3& towardLight)
	{
		if (glm::length(towardLight) < 1e-5f)
			return;
		lightDirection = glm::normalize(towardLight);
		UpdateLightMatrix();
	}

	void ShadowMap::SetCoverage(const glm::vec3& center, float radius)
	{
		coverageCenter = center;
		coverageRadius = std::max(radius, 1.0f);
		UpdateLightMatrix();
	}

	void ShadowMap::UpdateLightMatrix()
	{
		const glm::vec3 dir = glm::normalize(lightDirection);
		// Directional light: ortho projection, camera placed 2r from the bounds center toward the light.
		const glm::vec3 eye = coverageCenter + dir * (coverageRadius * 2.0f);
		const glm::vec3 up = (std::abs(dir.y) > 0.99f) ? glm::vec3{ 0.0f, 0.0f, 1.0f } : glm::vec3{ 0.0f, 1.0f, 0.0f };

		const float r = coverageRadius;
		lightView = glm::lookAt(eye, coverageCenter, up);
		lightProjection = glm::ortho(-r, r, -r, r, 0.1f, r * 4.0f);
		lightSpace = lightProjection * lightView;
	}

	void ShadowMap::RenderDepthPass(const DrawCastersFn& drawCasters)
	{
		if (!Enabled() || !drawCasters)
			return;

		// Save previous state (another pass such as bloom may be drawing to an offscreen FBO).
		GLint prevDrawFbo{ 0 };
		GLint prevReadFbo{ 0 };
		GLint prevViewport[4]{};
		GLboolean prevDepthMask{ GL_TRUE };
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
		glGetIntegerv(GL_VIEWPORT, prevViewport);
		glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);
		const GLboolean prevBlend = glIsEnabled(GL_BLEND);
		const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);

		// Unbind the texture while writing it to avoid a feedback loop.
		glActiveTexture(GL_TEXTURE0 + kTextureUnit);
		glBindTexture(GL_TEXTURE_2D, 0);
		glActiveTexture(GL_TEXTURE0);

		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glViewport(0, 0, resolution, resolution);
		glEnable(GL_DEPTH_TEST);
		glDepthMask(GL_TRUE);
		glDisable(GL_BLEND);
		glClear(GL_DEPTH_BUFFER_BIT);

		// Hardware slope bias; with the shader bias it reduces shadow acne.
		glEnable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(polygonOffsetFactor, polygonOffsetUnits);

		inDepthPass = true;
		drawCasters(lightView, lightProjection);
		inDepthPass = false;

		glDisable(GL_POLYGON_OFFSET_FILL);

		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
		glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
		glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
		glDepthMask(prevDepthMask);
		if (prevBlend)
			glEnable(GL_BLEND);
		if (!prevDepthTest)
			glDisable(GL_DEPTH_TEST);
	}

	void ShadowMap::ApplyUniforms() const
	{
		GLint program{ 0 };
		glGetIntegerv(GL_CURRENT_PROGRAM, &program);
		if (program == 0)
			return;

		const auto loc = [program](const char* name) { return glGetUniformLocation(static_cast<GLuint>(program), name); };

		const bool active = Enabled() && !inDepthPass;
		// Keep the sampler on its own unit (avoids type clash with other samplers on unit 0).
		glUniform1i(loc("u_ShadowMap"), kTextureUnit);
		glUniform1i(loc("u_ShadowEnabled"), active ? 1 : 0);
		if (!active)
			return;

		glUniformMatrix4fv(loc("u_LightSpaceMatrix"), 1, GL_FALSE, glm::value_ptr(lightSpace));
		glUniform3fv(loc("u_ShadowLightDir"), 1, glm::value_ptr(lightDirection));
		glUniform2f(loc("u_ShadowBias"), biasMin, biasMax);
		glUniform1i(loc("u_ShadowPcfRadius"), pcfRadius);

		glActiveTexture(GL_TEXTURE0 + kTextureUnit);
		glBindTexture(GL_TEXTURE_2D, depthTexture);
		glActiveTexture(GL_TEXTURE0);
	}

	bool ShadowMap::HandleKey(int key, int action)
	{
		if (action != GLFW_PRESS)
			return false;

		if (key == GLFW_KEY_F9)
		{
			enabled = !enabled;
			std::println("[ShadowMap] shadow {}", enabled ? "ON" : "OFF");
			return true;
		}
		if (key == GLFW_KEY_F10)
		{
			pcfRadius = (pcfRadius + 1) % 3;
			std::println("[ShadowMap] PCF {}x{}", pcfRadius * 2 + 1, pcfRadius * 2 + 1);
			return true;
		}
		return false;
	}
}
