#pragma once

#include <Alias.h>
#include <glm/gtc/constants.hpp>
#include <cmath>

// Easing curves for camera zoom and other render-side animation.
namespace render::Easing
{
	struct Cubic { float x1, y1, x2, y2; };
	struct Sinc { float freq, decay; };

	namespace Internal
	{
		inline Vec2 S(const Cubic& cubic, float s)
		{
			return 3 * (1.0f - s) * (1.0f - s) * s * Vec2(cubic.x1, cubic.y1) +
				3 * (1.0f - s) * s * s * Vec2(cubic.x2, cubic.y2) + s * s * s * Vec2(1.0f, 1.0f);
		}
	}
	template <typename Curve>
	float Evaluate(const Curve& c,float t);

	template<> inline float Evaluate<Cubic>(const Cubic& c, float t)
	{
		t = glm::clamp(t, 0.0f, 1.0f);
		float lo = 0.0f, hi = 1.0f;
		for (int i = 0; i < 20; ++i)
		{
			float mid = (lo + hi) * 0.5f;
			if (Internal::S(c, mid).x < t)
				lo = mid;
			else
				hi = mid;
		}

		return Internal::S(c, (lo + hi) * 0.5f).y;
	}

	inline constexpr Cubic easeOutExpo = Cubic(0.19f, 1.0f, 0.22f, 1.0f);
	inline constexpr Cubic easeOutQuint = Cubic(0.23f, 1.0f, 0.32f, 1.0f);
	inline constexpr Cubic linear = Cubic(1.0f / 3.0f, 1.0f / 3.0f, 2.0f / 3.0f, 2.0f / 3.0f);

	template<>
	inline float Evaluate(const Sinc& c, float t)
	{
		float x = c.freq * t;
		float s = (std::abs(x) < 1e-5f) ? 1.0f : std::sin(glm::pi<float>() * x) /
			(glm::pi<float>() * x);
		return s * std::exp(-c.decay * t);
	}
}
