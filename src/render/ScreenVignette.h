#pragma once
#include <glm/glm.hpp>
#include <memory>

class Shader;

namespace render
{
	// Zoom vignette settings. Changes apply from the next frame.
	struct VignetteSettings
	{
		bool enabled{ true };
		float zoomStrength{ 0.78f };  // Edge darkness at full zoom (0..1).
		float idleStrength{ 0.0f };   // Edge darkness with no zoom (0 = off outside zoom).
		float chargeStrength{ 0.20f };// Extra darkness while the LMB charge-zoom fills up.
		float radiusIdle{ 1.15f };    // Where darkening starts with no zoom (1.0 = top/bottom edge).
		float radiusZoom{ 0.62f };    // Where darkening starts at full zoom (smaller = tighter scope).
		float softness{ 0.85f };      // Width of the dark falloff band.
		glm::vec3 tint{ 0.0f, 0.0f, 0.0f };          // Vignette color with no lock.
		glm::vec3 lockTint{ 0.16f, 0.015f, 0.01f };  // Color when the shot can hit an enemy.
	};

	// Fullscreen vignette overlay. Alpha-blended over the final image, so it works with bloom on or off.
	// Usage: Draw() after Bloom::EndFrame() and before the HUD.
	class ScreenVignette
	{
	public:
		ScreenVignette();
		~ScreenVignette();
		ScreenVignette(const ScreenVignette&) = delete;
		ScreenVignette& operator=(const ScreenVignette&) = delete;

		bool Init();
		void Shutdown();

		// zoomWeight: 0..1 camera zoom blend, charge: 0..1 charge progress, locked: shot can hit an enemy.
		void Draw(float zoomWeight, float charge, bool locked, int width, int height);

		VignetteSettings& Settings() { return settings; }

	private:
		VignetteSettings settings{};
		std::unique_ptr<Shader> shader;
		unsigned int emptyVao{ 0 };
		float lockBlend{ 0.0f };
		double lastTime{ -1.0 };
	};
}
