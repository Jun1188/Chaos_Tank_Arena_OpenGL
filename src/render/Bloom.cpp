#include "render/Bloom.h"

#include <Shader.h>
#include <gl/glew.h>

#include <algorithm>
#include <filesystem>
#include <print>
#include <string>
#include <string_view>

namespace render
{
	namespace
	{
		// Same rule as tmpBoxing::resolveRepoPath: working dir first, then repo root from build/x64/<Config>.
		std::string ResolveShaderPath(std::string_view repoRelativePath)
		{
			std::filesystem::path rel = std::filesystem::path{ repoRelativePath }.lexically_normal();
			std::error_code ec{};
			if (std::filesystem::exists(rel, ec) && !ec)
				return rel.make_preferred().string();

			std::filesystem::path fromBuildDir = (std::filesystem::path{ "../../.." } / rel).lexically_normal();
			ec.clear();
			if (std::filesystem::exists(fromBuildDir, ec) && !ec)
				return fromBuildDir.make_preferred().string();

			return rel.make_preferred().string();
		}

		constexpr int kBloomDownscale = 4; // Bloom runs at 1/4 resolution (same as practice 18).

		std::string_view ToneMapName(int mode)
		{
			switch (mode)
			{
			case 0: return "None";
			case 1: return "Exposure";
			case 2: return "ACES";
			default: return "?";
			}
		}

		std::string_view DebugViewName(int view)
		{
			switch (view)
			{
			case 0: return "Final";
			case 1: return "BloomOnly";
			default: return "?";
			}
		}
	}

	Bloom::Bloom() = default;
	Bloom::~Bloom() = default; // GL cleanup happens in Shutdown() while the context is alive.

	bool Bloom::Init(int w, int h)
	{
		const std::string quadVs = ResolveShaderPath("assets/shaders/bloom/bloomQuad.vs");
		brightShader = std::make_unique<Shader>(quadVs, ResolveShaderPath("assets/shaders/bloom/bloomBright.fs"));
		blurShader = std::make_unique<Shader>(quadVs, ResolveShaderPath("assets/shaders/bloom/bloomBlur.fs"));
		compositeShader = std::make_unique<Shader>(quadVs, ResolveShaderPath("assets/shaders/bloom/bloomComposite.fs"));

		CreateQuad();
		CreateTargets(w, h);
		initialized = true;
		PrintState();
		return hdrFbo != 0;
	}

	void Bloom::Shutdown()
	{
		if (!initialized)
			return;
		DestroyTargets();
		if (quadVbo != 0) glDeleteBuffers(1, &quadVbo);
		if (quadVao != 0) glDeleteVertexArrays(1, &quadVao);
		quadVbo = 0;
		quadVao = 0;
		brightShader.reset();
		blurShader.reset();
		compositeShader.reset();
		initialized = false;
	}

	void Bloom::CreateQuad()
	{
		// Fullscreen quad: pos(x, y), uv(u, v).
		const float quadVertices[] = {
			-1.0f,  1.0f, 0.0f, 1.0f,
			-1.0f, -1.0f, 0.0f, 0.0f,
			 1.0f, -1.0f, 1.0f, 0.0f,

			-1.0f,  1.0f, 0.0f, 1.0f,
			 1.0f, -1.0f, 1.0f, 0.0f,
			 1.0f,  1.0f, 1.0f, 1.0f,
		};
		glGenVertexArrays(1, &quadVao);
		glGenBuffers(1, &quadVbo);
		glBindVertexArray(quadVao);
		glBindBuffer(GL_ARRAY_BUFFER, quadVbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(quadVertices), quadVertices, GL_STATIC_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (const void*)0);
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (const void*)(2 * sizeof(float)));
		glBindVertexArray(0);
	}

	void Bloom::CreateTargets(int w, int h)
	{
		DestroyTargets();
		if (w <= 0 || h <= 0)
			return;

		width = w;
		height = h;
		bloomWidth = std::max(w / kBloomDownscale, 1);
		bloomHeight = std::max(h / kBloomDownscale, 1);

		auto makeColorTexture = [](unsigned int& tex, int tw, int th)
		{
			glGenTextures(1, &tex);
			glBindTexture(GL_TEXTURE_2D, tex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, tw, th, 0, GL_RGBA, GL_FLOAT, nullptr);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		};

		// 1) Full-res HDR target (color RGBA16F, depth/stencil renderbuffer).
		makeColorTexture(hdrColor, width, height);
		glGenRenderbuffers(1, &hdrDepth);
		glBindRenderbuffer(GL_RENDERBUFFER, hdrDepth);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);

		glGenFramebuffers(1, &hdrFbo);
		glBindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColor, 0);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, hdrDepth);
		GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		if (status != GL_FRAMEBUFFER_COMPLETE)
			std::println("[Bloom] HDR FBO incomplete : {:#x}", static_cast<unsigned>(status));

		// 2) Two 1/4-res ping-pong targets.
		glGenFramebuffers(2, pingFbo);
		for (int i = 0; i < 2; ++i)
		{
			makeColorTexture(pingColor[i], bloomWidth, bloomHeight);
			glBindFramebuffer(GL_FRAMEBUFFER, pingFbo[i]);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pingColor[i], 0);
			status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
			if (status != GL_FRAMEBUFFER_COMPLETE)
				std::println("[Bloom] ping FBO #{} incomplete : {:#x}", i, static_cast<unsigned>(status));
		}

		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glBindTexture(GL_TEXTURE_2D, 0);
		glBindRenderbuffer(GL_RENDERBUFFER, 0);
	}

	void Bloom::DestroyTargets()
	{
		if (hdrFbo != 0) glDeleteFramebuffers(1, &hdrFbo);
		if (hdrColor != 0) glDeleteTextures(1, &hdrColor);
		if (hdrDepth != 0) glDeleteRenderbuffers(1, &hdrDepth);
		if (pingFbo[0] != 0) glDeleteFramebuffers(2, pingFbo);
		if (pingColor[0] != 0) glDeleteTextures(2, pingColor);
		hdrFbo = hdrColor = hdrDepth = 0;
		pingFbo[0] = pingFbo[1] = 0;
		pingColor[0] = pingColor[1] = 0;
		width = height = bloomWidth = bloomHeight = 0;
	}

	void Bloom::BeginFrame(int w, int h)
	{
		frameActive = false;
		if (!initialized || !settings.enabled || w <= 0 || h <= 0)
			return; // Disabled or minimized: draw straight to the default framebuffer.

		if (w != width || h != height)
			CreateTargets(w, h);
		if (hdrFbo == 0)
			return;

		glBindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
		glViewport(0, 0, width, height);
		// Uses the clear color set in Application::Clear().
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
		frameActive = true;
	}

	void Bloom::EndFrame()
	{
		if (!frameActive)
			return;
		frameActive = false;

		// Save state we change so later draws (HUD, particles) are unaffected.
		GLint prevViewport[4]{};
		glGetIntegerv(GL_VIEWPORT, prevViewport);
		const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
		const GLboolean prevBlend = glIsEnabled(GL_BLEND);
		const GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
		GLint prevPolygonMode[2]{ GL_FILL, GL_FILL };
		glGetIntegerv(GL_POLYGON_MODE, prevPolygonMode);

		glDisable(GL_DEPTH_TEST);
		glDisable(GL_BLEND);
		glDisable(GL_CULL_FACE);
		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
		glBindVertexArray(quadVao);
		glActiveTexture(GL_TEXTURE0);

		// pass 1: bright pass + 1/4 downsample (HDR -> ping[1]).
		glViewport(0, 0, bloomWidth, bloomHeight);
		glBindFramebuffer(GL_FRAMEBUFFER, pingFbo[1]);
		brightShader->Bind();
		brightShader->SetUniform("sceneTexture", 0);
		brightShader->SetUniform("threshold", settings.threshold);
		brightShader->SetUniform("softKnee", settings.softKnee);
		glBindTexture(GL_TEXTURE_2D, hdrColor);
		glDrawArrays(GL_TRIANGLES, 0, 6);

		// pass 2: ping-pong Gaussian blur (H: ping[1] -> ping[0], V: ping[0] -> ping[1]).
		blurShader->Bind();
		blurShader->SetUniform("screenTexture", 0);
		blurShader->SetUniform("blurRadius", settings.blurRadius);
		const int passes = std::clamp(settings.blurPasses, 0, 16);
		for (int pass = 0; pass < passes; ++pass)
		{
			glBindFramebuffer(GL_FRAMEBUFFER, pingFbo[0]);
			blurShader->SetUniform("blurHorizontal", true);
			glBindTexture(GL_TEXTURE_2D, pingColor[1]);
			glDrawArrays(GL_TRIANGLES, 0, 6);

			glBindFramebuffer(GL_FRAMEBUFFER, pingFbo[1]);
			blurShader->SetUniform("blurHorizontal", false);
			glBindTexture(GL_TEXTURE_2D, pingColor[0]);
			glDrawArrays(GL_TRIANGLES, 0, 6);
		}

		// pass 3: composite + tone map -> default framebuffer.
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, width, height);
		compositeShader->Bind();
		compositeShader->SetUniform("hdrTexture", 0);
		compositeShader->SetUniform("bloomTexture", 1);
		compositeShader->SetUniform("bloomStrength", settings.strength);
		compositeShader->SetUniform("exposure", settings.exposure);
		compositeShader->SetUniform("toneMapMode", settings.toneMapMode);
		compositeShader->SetUniform("gammaCorrect", settings.gammaCorrect);
		compositeShader->SetUniform("debugView", settings.debugView);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, hdrColor);
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, pingColor[1]);
		glDrawArrays(GL_TRIANGLES, 0, 6);

		// Copy HDR depth to the default framebuffer so 3D drawn after EndFrame depth tests correctly.
		// (If the default depth format is not D24S8 this only raises a GL error; output is fine.)
		glBindFramebuffer(GL_READ_FRAMEBUFFER, hdrFbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
		glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);

		// Restore state.
		glBindTexture(GL_TEXTURE_2D, 0);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, 0);
		glBindVertexArray(0);
		glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
		if (prevDepthTest) glEnable(GL_DEPTH_TEST);
		if (prevBlend) glEnable(GL_BLEND);
		if (prevCull) glEnable(GL_CULL_FACE);
		glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(prevPolygonMode[0]));
	}

	void Bloom::ToggleEnabled()
	{
		settings.enabled = !settings.enabled;
		PrintState();
	}

	void Bloom::CycleToneMap()
	{
		settings.toneMapMode = (settings.toneMapMode + 1) % 3;
		PrintState();
	}

	void Bloom::CycleDebugView()
	{
		settings.debugView = (settings.debugView + 1) % 2;
		PrintState();
	}

	void Bloom::PrintState() const
	{
		std::println("[Bloom] {} | ToneMap: {} | View: {} | threshold {:.2f} strength {:.2f} exposure {:.2f} passes {}",
			settings.enabled ? "ON" : "OFF",
			ToneMapName(settings.toneMapMode),
			DebugViewName(settings.debugView),
			settings.threshold, settings.strength, settings.exposure, settings.blurPasses);
	}
}
