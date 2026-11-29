#pragma once
#include <memory>

class Shader;

namespace render
{
	// Bloom post-process settings. Changes apply from the next frame.
	struct BloomSettings
	{
		bool enabled{ true };       // false: skip the HDR FBO and draw directly (for comparison).
		float threshold{ 0.75f };   // Luminance threshold. Kept below 1.0 because scene shaders output 0..1.
		float softKnee{ 0.5f };     // Soft edge around the threshold (0 = hard cut).
		float strength{ 0.6f };     // Bloom strength in composite.
		int blurPasses{ 5 };        // One horizontal + vertical pair = 1 pass.
		float blurRadius{ 1.5f };   // Gaussian tap spacing in texels.
		int toneMapMode{ 1 };       // 0 = none (clamp), 1 = exposure (practice 18), 2 = ACES approx.
		float exposure{ 1.8f };
		bool gammaCorrect{ false }; // Off by default: scene shaders (tank.fs etc.) already apply gamma.
		int debugView{ 0 };         // 0 = final, 1 = blurred bloom only (for tuning threshold).
	};

	// HDR framebuffer -> bright pass -> ping-pong Gaussian blur -> tone-mapped composite.
	// Usage: BeginFrame() in Clear(), EndFrame() after all 3D. Draw HUD after EndFrame().
	class Bloom
	{
	public:
		Bloom();
		~Bloom();
		Bloom(const Bloom&) = delete;
		Bloom& operator=(const Bloom&) = delete;

		bool Init(int width, int height);
		void Shutdown();

		// Binds and clears the HDR FBO. Recreates targets on resize.
		void BeginFrame(int width, int height);
		// Composites bloom into framebuffer 0 and copies depth so later draws can depth test.
		void EndFrame();

		void ToggleEnabled();
		void CycleToneMap();
		void CycleDebugView();

		BloomSettings& Settings() { return settings; }
		const BloomSettings& Settings() const { return settings; }

	private:
		void CreateTargets(int width, int height);
		void DestroyTargets();
		void CreateQuad();
		void PrintState() const;

	private:
		BloomSettings settings{};

		std::unique_ptr<Shader> brightShader;
		std::unique_ptr<Shader> blurShader;
		std::unique_ptr<Shader> compositeShader;

		unsigned int hdrFbo{ 0 };
		unsigned int hdrColor{ 0 };
		unsigned int hdrDepth{ 0 };
		unsigned int pingFbo[2]{ 0, 0 };
		unsigned int pingColor[2]{ 0, 0 };

		unsigned int quadVao{ 0 };
		unsigned int quadVbo{ 0 };

		int width{ 0 };
		int height{ 0 };
		int bloomWidth{ 0 };
		int bloomHeight{ 0 };

		bool initialized{ false };
		bool frameActive{ false }; // True while drawing into the HDR FBO this frame.
	};
}
