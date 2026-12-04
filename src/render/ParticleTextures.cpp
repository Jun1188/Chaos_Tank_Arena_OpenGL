#include "render/ParticleTextures.h"
#include "render/ParticleSystem.h" // ParticleShape, kParticleShapeCount

#include <gl/glew.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <print>
#include <vector>

namespace render
{
	namespace
	{
		constexpr float kPi = 3.14159265358979323846f;

		float Saturate(float x) { return std::clamp(x, 0.0f, 1.0f); }

		// Same shape as GLSL smoothstep (edge0 may be greater than edge1 for a falling edge).
		float SmoothStep(float edge0, float edge1, float x)
		{
			const float t = Saturate((x - edge0) / (edge1 - edge0));
			return t * t * (3.0f - 2.0f * t);
		}

		// Integer hash -> [0, 1). Deterministic, so every run builds the same textures.
		float Hash(int x, int y, std::uint32_t seed)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8da6b343u
				^ static_cast<std::uint32_t>(y) * 0xd8163841u
				^ seed * 0xcb1ab31fu;
			h ^= h >> 13;
			h *= 0x5bd1e995u;
			h ^= h >> 15;
			return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u);
		}

		// Bilinear value noise with smooth interpolation.
		float ValueNoise(float x, float y, std::uint32_t seed)
		{
			const float fx = std::floor(x);
			const float fy = std::floor(y);
			const int ix = static_cast<int>(fx);
			const int iy = static_cast<int>(fy);
			const float tx = x - fx;
			const float ty = y - fy;
			const float sx = tx * tx * (3.0f - 2.0f * tx);
			const float sy = ty * ty * (3.0f - 2.0f * ty);

			const float a = Hash(ix, iy, seed);
			const float b = Hash(ix + 1, iy, seed);
			const float c = Hash(ix, iy + 1, seed);
			const float d = Hash(ix + 1, iy + 1, seed);
			return glm::mix(glm::mix(a, b, sx), glm::mix(c, d, sx), sy);
		}

		// Fractal sum of value noise, normalized to about [0, 1].
		float Fbm(float x, float y, std::uint32_t seed, int octaves)
		{
			float sum = 0.0f;
			float amp = 0.5f;
			float norm = 0.0f;
			for (int i = 0; i < octaves; ++i)
			{
				sum += ValueNoise(x, y, seed + static_cast<std::uint32_t>(i) * 101u) * amp;
				norm += amp;
				x *= 2.03f;
				y *= 2.03f;
				amp *= 0.5f;
			}
			return sum / norm;
		}

		struct Texel { float r, g, b, a; };

		// u, v in [-1, 1], r = distance from the quad center.
		// Each function returns (shade rgb, coverage a). The final edge fade is applied by the caller.

		Texel Glow(float, float, float r)
		{
			// Hot core plus a wide soft halo. Used by flashes and the shell head.
			const float halo = std::pow(Saturate(1.0f - r), 2.2f);
			const float core = std::exp(-r * r * 18.0f);
			return { 1.0f, 1.0f, 1.0f, Saturate(halo * 0.85f + core * 0.6f) };
		}

		Texel Fire(float u, float v, float r)
		{
			// Noise bends the outline into licks of flame, and the edge gets a redder shade.
			const float n = Fbm(u * 2.6f + 7.1f, v * 2.6f + 3.3f, 11u, 5);
			const float rd = r + (n - 0.5f) * 0.55f;
			const float body = SmoothStep(0.95f, 0.25f, rd);
			const float detail = 0.55f + 0.45f * Fbm(u * 5.0f, v * 5.0f, 23u, 4);
			const float core = SmoothStep(0.6f, 0.0f, rd);
			const glm::vec3 shade = glm::mix(glm::vec3{ 1.0f, 0.55f, 0.30f }, glm::vec3{ 1.0f }, core);
			return { shade.r, shade.g, shade.b, Saturate(body * detail) };
		}

		Texel Smoke(float u, float v, float r)
		{
			// A cluster of soft blobs (billows), eroded by noise. Shading is darker on one side.
			constexpr int kBlobs = 6;
			float cover = 0.0f;
			for (int i = 0; i < kBlobs; ++i)
			{
				const float ang = (2.0f * kPi * i) / kBlobs + Hash(i, 1, 37u) * 0.8f;
				const float dist = 0.32f + Hash(i, 2, 37u) * 0.18f;
				const float rad = 0.40f + Hash(i, 3, 37u) * 0.12f;
				const float du = u - std::cos(ang) * dist;
				const float dv = v - std::sin(ang) * dist;
				cover = std::max(cover, SmoothStep(rad, rad * 0.2f, std::sqrt(du * du + dv * dv)));
			}
			cover = std::max(cover, SmoothStep(0.6f, 0.1f, r)); // Fill the middle.

			const float n = Fbm(u * 3.0f + 1.7f, v * 3.0f + 9.2f, 53u, 5);
			const float a = cover * Saturate(0.45f + n * 0.8f);
			const float shade = Saturate(0.62f + 0.3f * n + 0.12f * v); // v > 0 is the top before rotation.
			return { shade, shade, shade, Saturate(a) };
		}

		Texel Spark(float u, float v, float r)
		{
			// Small hard core with a faint four-point star.
			const float core = std::exp(-r * r * 60.0f);
			const float glow = std::exp(-r * r * 9.0f) * 0.35f;
			const float streakH = std::exp(-std::abs(v) * 40.0f) * std::exp(-std::abs(u) * 3.5f);
			const float streakV = std::exp(-std::abs(u) * 40.0f) * std::exp(-std::abs(v) * 3.5f);
			return { 1.0f, 1.0f, 1.0f, Saturate(core + glow + (streakH + streakV) * 0.5f) };
		}

		Texel Debris(float u, float v, float r)
		{
			// Irregular rock or splinter chunk: an outline whose radius wobbles with angle, gritty inside.
			const float ang = std::atan2(v, u);
			const float t = (ang + kPi) / (2.0f * kPi) * 7.0f; // 7 noise cells around the rim
			const float cell = std::floor(t);
			const float f = t - cell;
			const int c0 = static_cast<int>(cell) % 7;
			const int c1 = (c0 + 1) % 7; // Wrap so the outline closes without a seam.
			const float rim = glm::mix(Hash(c0, 0, 71u), Hash(c1, 0, 71u), f); // Linear = angular facets.
			const float radius = 0.45f + rim * 0.35f;

			const float a = SmoothStep(radius, radius - 0.05f, r);
			const float grit = Fbm(u * 6.0f, v * 6.0f, 83u, 3);
			const float shade = Saturate(0.55f + 0.45f * grit + 0.15f * (u + v) * 0.5f);
			return { shade, shade, shade, a };
		}

		Texel Dust(float u, float v, float r)
		{
			// Broad and flat puff, low contrast, so ground dust reads as a haze.
			const float n = Fbm(u * 2.0f + 4.4f, v * 2.0f + 0.6f, 97u, 4);
			const float a = SmoothStep(1.0f, 0.15f, r + (n - 0.5f) * 0.3f) * (0.55f + 0.45f * n);
			const float shade = 0.85f + 0.15f * n;
			return { shade, shade, shade, Saturate(a) };
		}

		Texel Evaluate(ParticleShape shape, float u, float v, float r)
		{
			switch (shape)
			{
			case ParticleShape::Glow:   return Glow(u, v, r);
			case ParticleShape::Fire:   return Fire(u, v, r);
			case ParticleShape::Smoke:  return Smoke(u, v, r);
			case ParticleShape::Spark:  return Spark(u, v, r);
			case ParticleShape::Debris: return Debris(u, v, r);
			case ParticleShape::Dust:   return Dust(u, v, r);
			}
			return { 1.0f, 1.0f, 1.0f, 0.0f };
		}

		std::uint8_t ToByte(float x)
		{
			return static_cast<std::uint8_t>(std::lround(Saturate(x) * 255.0f));
		}
	}

	std::vector<std::uint8_t> ParticleTextures::GeneratePixels(int size)
	{
		const int layers = kParticleShapeCount;
		std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * layers * 4);

		for (int layer = 0; layer < layers; ++layer)
		{
			const auto shape = static_cast<ParticleShape>(layer);
			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					// Texel center -> [-1, 1]. Row 0 is the bottom in GL, so v = +1 is the top of the sprite.
					const float u = ((x + 0.5f) / size) * 2.0f - 1.0f;
					const float v = ((y + 0.5f) / size) * 2.0f - 1.0f;
					const float r = std::sqrt(u * u + v * v);

					Texel t = Evaluate(shape, u, v, r);
					t.a *= SmoothStep(1.0f, 0.9f, r); // Hard guarantee: zero before the quad edge.

					std::uint8_t* px = &pixels[((static_cast<std::size_t>(layer) * size + y) * size + x) * 4];
					px[0] = ToByte(t.r);
					px[1] = ToByte(t.g);
					px[2] = ToByte(t.b);
					px[3] = ToByte(t.a);
				}
			}
		}
		return pixels;
	}

	bool ParticleTextures::Create(int size)
	{
		Destroy();
		if (size < 8)
			size = 8;

		const int layers = kParticleShapeCount;
		const std::vector<std::uint8_t> pixels = GeneratePixels(size);

		glGenTextures(1, &texture);
		glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
		glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, size, size, layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glGenerateMipmap(GL_TEXTURE_2D_ARRAY); // Small, far particles stay smooth instead of shimmering.
		glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

		std::println("[render] ParticleTextures ready | {}x{} x {} layers (procedural)", size, size, layers);
		return texture != 0;
	}

	void ParticleTextures::Destroy()
	{
		if (texture)
			glDeleteTextures(1, &texture);
		texture = 0;
	}
}
