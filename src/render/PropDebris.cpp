#include "PropDebris.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace render
{
	namespace
	{
		constexpr float kGravity = 14.0f;			// a bit above 9.8 so chunks read as heavy
		constexpr float kBounce = 0.32f;
		constexpr float kGroundFriction = 0.55f;
		constexpr float kFadeSeconds = 0.8f;			// shrink into the ground at the end of life

		// Half of the thinnest side of each debris mesh (assets/props/README.md), in mesh units.
		float RestHalfHeight(PropMesh mesh)
		{
			switch (mesh)
			{
			case PropMesh::DebrisWood: return 0.096f;
			case PropMesh::DebrisMetal: return 0.076f;
			default: return 0.353f;
			}
		}

		glm::vec3 AnyPerpendicular(const glm::vec3& v)
		{
			const glm::vec3 ref = std::abs(v.y) < 0.9f ? glm::vec3{ 0.0f, 1.0f, 0.0f } : glm::vec3{ 1.0f, 0.0f, 0.0f };
			return glm::normalize(glm::cross(v, ref));
		}
	}

	float PropDebris::Random01()
	{
		// xorshift32: deterministic and cheap; quality is fine for scattering chunks.
		rngState ^= rngState << 13;
		rngState ^= rngState >> 17;
		rngState ^= rngState << 5;
		return static_cast<float>(rngState & 0xFFFFFFu) / static_cast<float>(0x1000000u);
	}

	void PropDebris::Spawn(const BurstDesc& desc)
	{
		const float dirLength = glm::length(desc.direction);
		const glm::vec3 dir = dirLength > 1e-4f ? desc.direction / dirLength : glm::vec3{ 0.0f, 1.0f, 0.0f };
		const glm::vec3 side = AnyPerpendicular(dir);
		const glm::vec3 side2 = glm::cross(dir, side);

		for (int i = 0; i < desc.count; ++i)
		{
			if (pieces.size() >= kMaxPieces)
				pieces.erase(pieces.begin()); // oldest first

			Piece piece{};
			piece.mesh = desc.mesh;
			piece.tint = desc.tint;
			piece.size = glm::mix(desc.sizeMin, desc.sizeMax, Random01());

			// Cone around dir, then a small upward bias so wall chips still arc instead of sliding.
			const float angle = glm::two_pi<float>() * Random01();
			const float tilt = desc.spread * Random01();
			glm::vec3 throwDir = glm::normalize(dir + (side * std::cos(angle) + side2 * std::sin(angle)) * tilt * 1.6f);
			throwDir = glm::normalize(throwDir + glm::vec3{ 0.0f, 0.35f, 0.0f });
			piece.velocity = throwDir * glm::mix(desc.speedMin, desc.speedMax, Random01());
			piece.position = desc.origin + throwDir * (0.15f + 0.25f * Random01());

			piece.spinAxis = glm::normalize(glm::vec3{ Random01() - 0.5f, Random01() - 0.5f, Random01() - 0.5f } + glm::vec3{ 1e-3f });
			piece.spinRate = glm::mix(4.0f, 13.0f, Random01()) * (Random01() < 0.5f ? -1.0f : 1.0f);
			piece.orientation = glm::mat3(glm::rotate(glm::mat4{ 1.0f }, glm::two_pi<float>() * Random01(), piece.spinAxis));
			piece.life = glm::mix(3.5f, 5.5f, Random01());
			pieces.push_back(piece);
		}
	}

	void PropDebris::Update(float dt, const GroundHeightFn& groundHeight)
	{
		if (dt <= 0.0f || pieces.empty())
			return;

		for (Piece& piece : pieces)
		{
			piece.age += dt;
			if (piece.resting)
				continue;

			piece.velocity.y -= kGravity * dt;
			piece.position += piece.velocity * dt;
			piece.orientation = glm::mat3(glm::rotate(glm::mat4{ 1.0f }, piece.spinRate * dt, piece.spinAxis)) * piece.orientation;

			const float ground = groundHeight ? groundHeight(piece.position) : 0.0f;
			const float halfThickness = piece.size * 0.25f; // meshes are flat-ish; keeps them from sinking in
			if (piece.position.y - halfThickness < ground && piece.velocity.y < 0.0f)
			{
				piece.position.y = ground + halfThickness;
				piece.velocity.y = -piece.velocity.y * kBounce;
				piece.velocity.x *= kGroundFriction;
				piece.velocity.z *= kGroundFriction;
				piece.spinRate *= 0.5f;
				if (std::abs(piece.velocity.y) < 0.6f && glm::length(glm::vec2{ piece.velocity.x, piece.velocity.z }) < 0.4f)
				{
					piece.resting = true;
					piece.velocity = glm::vec3{ 0.0f };
					// Lay it down on its thinnest side: keep the heading, drop the tumble.
					const glm::vec3 up{ 0.0f, 1.0f, 0.0f };
					const glm::vec3 fwd = piece.orientation[0];
					const glm::vec3 flat = glm::length(glm::vec2{ fwd.x, fwd.z }) > 1e-3f
						? glm::normalize(glm::vec3{ fwd.x, 0.0f, fwd.z }) : glm::vec3{ 1.0f, 0.0f, 0.0f };
					piece.orientation = (piece.mesh == PropMesh::DebrisMetal)
						? glm::mat3{ flat, glm::cross(up, flat), up }	// metal plate is thin along mesh Z
						: glm::mat3{ flat, up, glm::cross(flat, up) };	// wood plank / concrete: thin along mesh Y
					piece.position.y = ground + RestHalfHeight(piece.mesh) * piece.size;
				}
			}
		}

		std::erase_if(pieces, [](const Piece& piece) { return piece.age >= piece.life; });
	}

	void PropDebris::Draw(PropModels& props, const glm::mat4& view, const glm::mat4& projection) const
	{
		if (pieces.empty())
			return;

		props.SetCamera(view, projection);
		for (const Piece& piece : pieces)
		{
			const float fade = std::clamp((piece.life - piece.age) / kFadeSeconds, 0.0f, 1.0f);
			const float scale = piece.size * fade;
			if (scale < 0.01f)
				continue;
			glm::mat4 world{ piece.orientation };
			world[3] = glm::vec4{ piece.position, 1.0f };
			props.DrawNative(piece.mesh, world * glm::scale(glm::mat4{ 1.0f }, glm::vec3{ scale }), piece.tint, 1.0f);
		}
	}
}
