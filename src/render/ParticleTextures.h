#pragma once
#include <cstdint>
#include <vector>

namespace render
{
	// Particle sprite atlas built in code at startup (no image files, so no asset path issues).
	// One GL_TEXTURE_2D_ARRAY, one layer per ParticleShape (layer index == enum value).
	// RGB = brightness/shading multiplied with the particle color, A = coverage.
	// Every layer fades to alpha 0 before the quad edge, so billboard corners never show.
	class ParticleTextures
	{
	public:
		ParticleTextures() = default;
		~ParticleTextures() = default; // GL cleanup is explicit (Destroy), the context may already be gone here.
		ParticleTextures(const ParticleTextures&) = delete;
		ParticleTextures& operator=(const ParticleTextures&) = delete;

		// size = width/height of each layer in texels (power of two for clean mipmaps).
		bool Create(int size = 128);
		void Destroy();

		unsigned int Handle() const { return texture; }

		// CPU side only (no GL): RGBA8, layer-major, size*size*kParticleShapeCount*4 bytes.
		// Kept separate so the sprites can be dumped to an image and checked without a context.
		static std::vector<std::uint8_t> GeneratePixels(int size);

	private:
		unsigned int texture{ 0 };
	};
}
