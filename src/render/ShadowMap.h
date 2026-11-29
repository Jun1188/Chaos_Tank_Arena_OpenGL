#pragma once
#include <glm/glm.hpp>
#include <functional>

namespace render
{
	// Shadow map for the main directional light (sun).
	//  1) RenderDepthPass: depth-only render from the light (no color output).
	//  2) ApplyUniforms: call right after binding a receiver shader. Sets lightSpace matrix, texture, PCF/bias.
	// The depth pass reuses existing shaders; the FBO has no color buffer, so only depth is kept.
	class ShadowMap
	{
	public:
		using DrawCastersFn = std::function<void(const glm::mat4& lightView, const glm::mat4& lightProjection)>;

		// Uses a high texture unit to avoid clashing with other features (multi-texturing etc.).
		static constexpr int kTextureUnit = 15;

		bool Init(int resolution = 2048);
		void Shutdown();

		// towardLight: surface-to-light direction (same as lightDirection in tank.fs).
		void SetLightDirection(const glm::vec3& towardLight);
		// World bounds (sphere) for shadows. Fixed to the whole arena so shadows don't shimmer with the camera.
		void SetCoverage(const glm::vec3& center, float radius);

		// Once per frame. drawCasters draws casters with lightView / lightProjection.
		void RenderDepthPass(const DrawCastersFn& drawCasters);

		// Sets shadow uniforms on the current program. u_ShadowEnabled = 0 during the depth pass.
		void ApplyUniforms() const;

		// F9: shadows on/off, F10: PCF kernel (1x1 -> 3x3 -> 5x5). Returns true if handled.
		bool HandleKey(int key, int action);

		bool Enabled() const { return enabled && ready; }
		bool InDepthPass() const { return inDepthPass; }
		const glm::mat4& LightSpaceMatrix() const { return lightSpace; }

	private:
		void UpdateLightMatrix();

		unsigned int fbo{ 0 };
		unsigned int depthTexture{ 0 };
		int resolution{ 2048 };

		glm::vec3 lightDirection{ -0.5f, 1.0f, 0.7f };
		glm::vec3 coverageCenter{ 0.0f, 1.5f, 0.0f };
		float coverageRadius{ 38.0f };

		glm::mat4 lightView{ 1.0f };
		glm::mat4 lightProjection{ 1.0f };
		glm::mat4 lightSpace{ 1.0f };

		// bias in [0,1] depth. Estimated for the 38 m arena; tune if acne or peter-panning shows.
		float biasMin{ 0.0004f };
		float biasMax{ 0.0025f };
		float polygonOffsetFactor{ 1.1f };
		float polygonOffsetUnits{ 2.0f };
		int pcfRadius{ 1 };

		bool enabled{ true };
		bool ready{ false };
		bool inDepthPass{ false };
	};

	// Main directional light shadow (single global).
	ShadowMap& MainLightShadow();
}
