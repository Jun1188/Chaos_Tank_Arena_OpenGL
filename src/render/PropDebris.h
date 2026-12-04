#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include <glm/glm.hpp>

#include "PropModels.h"

namespace render
{
	// [render:props] Flying Meshy debris meshes (wood / concrete / metal) thrown by blasts and impacts.
	// CPU only: positions are simulated here and drawn through PropModels::DrawNative, in the colour pass
	// and in the shadow depth pass. Complements the debris particles of ParticleFx.
	class PropDebris
	{
	public:
		using GroundHeightFn = std::function<float(const glm::vec3&)>;

		struct BurstDesc
		{
			PropMesh mesh{ PropMesh::DebrisConcrete };
			glm::vec3 origin{ 0.0f };
			glm::vec3 direction{ 0.0f, 1.0f, 0.0f };	// main throw direction (surface normal or up)
			int count{ 3 };
			float sizeMin{ 0.15f };						// mesh scale; the meshes are ~1 m on their long side
			float sizeMax{ 0.3f };
			float speedMin{ 3.0f };
			float speedMax{ 6.0f };
			float spread{ 0.6f };						// 0 = straight along direction, 1 = hemisphere
			glm::vec3 tint{ 1.0f };
		};

		void Spawn(const BurstDesc& desc);
		void Update(float dt, const GroundHeightFn& groundHeight);
		void Draw(PropModels& props, const glm::mat4& view, const glm::mat4& projection) const;
		void Clear() { pieces.clear(); }
		std::size_t Count() const { return pieces.size(); }

	private:
		struct Piece
		{
			PropMesh mesh{};
			glm::vec3 position{ 0.0f };
			glm::vec3 velocity{ 0.0f };
			glm::vec3 spinAxis{ 0.0f, 1.0f, 0.0f };
			glm::mat3 orientation{ 1.0f };
			float spinRate{ 0.0f };		// rad/s
			float size{ 0.2f };
			float age{ 0.0f };
			float life{ 4.0f };
			glm::vec3 tint{ 1.0f };
			bool resting{ false };
		};

		float Random01();

		static constexpr std::size_t kMaxPieces = 160;
		std::vector<Piece> pieces{};
		std::uint32_t rngState{ 0x9E3779B9u };
	};
}
