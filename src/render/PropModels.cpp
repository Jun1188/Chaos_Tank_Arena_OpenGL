#include "PropModels.h"
#include "ShadowMap.h"
#include "TexturedModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <print>

#include <gl/glew.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Shader.h>

namespace render
{
	namespace
	{
		constexpr std::array<std::string_view, static_cast<std::size_t>(PropMesh::Count)> kPropFiles{
			"assets/props/barricade-desert.glb",
			"assets/props/ramp-desert.glb",
			"assets/props/wall-cover-module.glb",
			"assets/props/wall-fort-module.glb",
			"assets/props/lane-marker-chevron.glb",
			"assets/props/debris-wood.glb",
			"assets/props/debris-concrete.glb",
			"assets/props/debris-metal.glb",
		};

		// Walls taller than this (perimeter, 8 m) use the fort module; lower ones the cover module.
		constexpr float kFortWallMinHeight = 6.0f;

		// ramp-desert.glb is a double-sided hump rising along +X. Measured on the mesh: the deck climbs from
		// the -X lip (y ~ 0) to a crest near 45 % of the X range, where the deck sits at ~72 % of the full
		// height (side rails reach 100 %). Only the half before the crest is drawn; it maps onto the game's
		// one-sided jump ramp so the deck surface follows the physics slope.
		constexpr float kRampCrestFraction = 0.45f;
		constexpr float kRampDeckTopFraction = 0.72f;

		std::size_t Index(PropMesh mesh) { return static_cast<std::size_t>(mesh); }

		glm::mat4 FromColumns(const glm::vec3& x, const glm::vec3& y, const glm::vec3& z, const glm::vec3& origin)
		{
			glm::mat4 m{ 1.0f };
			m[0] = glm::vec4{ x, 0.0f };
			m[1] = glm::vec4{ y, 0.0f };
			m[2] = glm::vec4{ z, 0.0f };
			m[3] = glm::vec4{ origin, 1.0f };
			return m;
		}
	}

	PropModels::PropModels() = default;
	PropModels::~PropModels() = default;

	bool PropModels::Init(const PathResolver& resolve)
	{
		const std::filesystem::path vs = resolve("assets/shaders/props/prop.vs");
		const std::filesystem::path fs = resolve("assets/shaders/props/prop.fs");
		std::error_code ec{};
		if (!std::filesystem::exists(vs, ec) || !std::filesystem::exists(fs, ec))
		{
			std::println(std::cerr, "[render] PropModels: prop shader not found ({}), Meshy props disabled.", vs.string());
			return false;
		}
		shader = std::make_unique<Shader>(vs.string(), fs.string());

		models.clear();
		models.resize(kPropFiles.size());
		std::size_t loaded = 0;
		for (std::size_t i = 0; i < kPropFiles.size(); ++i)
		{
			const std::filesystem::path path = resolve(kPropFiles[i]);
			auto model = std::make_unique<TexturedModel>();
			if (std::filesystem::exists(path, ec) && model->Load(path))
			{
				models[i] = std::move(model);
				++loaded;
			}
			else
			{
				std::println(std::cerr, "[render] PropModels: {} not loaded, box fallback is used.", kPropFiles[i]);
			}
		}
		std::println("[render] PropModels ready: {}/{} Meshy props", loaded, kPropFiles.size());
		return loaded > 0;
	}

	void PropModels::Shutdown()
	{
		models.clear();
		shader.reset();
	}

	bool PropModels::Ready(PropMesh mesh) const
	{
		const std::size_t index = Index(mesh);
		return shader && index < models.size() && models[index] && models[index]->Ready();
	}

	void PropModels::SetCamera(const glm::mat4& viewMatrix, const glm::mat4& projectionMatrix)
	{
		view = viewMatrix;
		projection = projectionMatrix;
		viewPos = glm::vec3{ glm::inverse(viewMatrix)[3] };
	}

	glm::mat4 PropModels::FitToUnitBox(PropMesh mesh) const
	{
		const TexturedModel& model = *models[Index(mesh)];
		const glm::vec3 size = glm::max(model.BoundsMax() - model.BoundsMin(), glm::vec3{ 1e-4f });
		const glm::vec3 center = (model.BoundsMax() + model.BoundsMin()) * 0.5f;
		return glm::scale(glm::mat4{ 1.0f }, 1.0f / size) * glm::translate(glm::mat4{ 1.0f }, -center);
	}

	void PropModels::DrawMesh(PropMesh mesh, const glm::mat4& world, const glm::vec3& tint, float alpha, const glm::vec4& clipPlane)
	{
		if (!Ready(mesh))
			return;

		shader->Bind();
		shader->SetUniform("view", view);
		shader->SetUniform("projection", projection);
		shader->SetUniform("u_ViewPos", viewPos);
		shader->SetUniform("objectTint", tint);
		shader->SetUniform("objectAlpha", alpha);
		shader->SetUniform("u_ClipPlane", clipPlane);
		MainLightShadow().ApplyUniforms(); // [render:shadow] also turns sampling off inside the depth pass

		const bool clipped = clipPlane != glm::vec4{ 0.0f, 0.0f, 0.0f, 1.0f };
		if (clipped)
			glEnable(GL_CLIP_DISTANCE0);
		models[Index(mesh)]->Draw(*shader, world);
		if (clipped)
			glDisable(GL_CLIP_DISTANCE0);

		// TexturedModel binds units 0..2. Leave unit 0 active and unbound like the other draws expect.
		for (int unit = 2; unit >= 0; --unit)
		{
			glActiveTexture(GL_TEXTURE0 + unit);
			glBindTexture(GL_TEXTURE_2D, 0);
		}
	}

	void PropModels::DrawFitted(PropMesh mesh, const glm::mat4& boxWorld, const glm::vec3& tint, float alpha)
	{
		if (Ready(mesh))
			DrawMesh(mesh, boxWorld * FitToUnitBox(mesh), tint, alpha);
	}

	void PropModels::DrawNative(PropMesh mesh, const glm::mat4& world, const glm::vec3& tint, float alpha)
	{
		DrawMesh(mesh, world, tint, alpha);
	}

	void PropModels::DrawWall(const glm::mat4& boxWorld, const glm::vec3& tint, float alpha)
	{
		const glm::vec3 axisX{ boxWorld[0] };
		const glm::vec3 axisZ{ boxWorld[2] };
		const float height = glm::length(glm::vec3{ boxWorld[1] });
		const bool longAlongX = glm::length(axisX) >= glm::length(axisZ);
		const float length = std::max(glm::length(axisX), glm::length(axisZ));

		PropMesh mesh = height > kFortWallMinHeight ? PropMesh::WallFort : PropMesh::WallCover;
		if (!Ready(mesh))
			mesh = (mesh == PropMesh::WallFort) ? PropMesh::WallCover : PropMesh::WallFort;
		if (!Ready(mesh))
			return;

		// Keep the module's own length:height ratio, so long walls repeat it instead of stretching one copy.
		const TexturedModel& model = *models[Index(mesh)];
		const glm::vec3 size = glm::max(model.BoundsMax() - model.BoundsMin(), glm::vec3{ 1e-4f });
		const float moduleLength = height * (size.x / size.y);
		const int tiles = std::clamp(static_cast<int>(std::lround(length / std::max(moduleLength, 0.1f))), 1, 64);

		// Module long side is mesh X. For walls that run along Z, turn it a quarter about Y (unit cube stays a unit cube).
		const glm::mat4 turn = longAlongX
			? glm::mat4{ 1.0f }
			: glm::rotate(glm::mat4{ 1.0f }, glm::half_pi<float>(), glm::vec3{ 0.0f, 1.0f, 0.0f });
		const glm::vec3 longUnit = longAlongX ? glm::vec3{ 1.0f, 0.0f, 0.0f } : glm::vec3{ 0.0f, 0.0f, 1.0f };
		const glm::vec3 tileScale = glm::vec3{ 1.0f } - longUnit * (1.0f - 1.0f / static_cast<float>(tiles));
		const glm::mat4 fit = FitToUnitBox(mesh);

		for (int i = 0; i < tiles; ++i)
		{
			const float offset = -0.5f + (static_cast<float>(i) + 0.5f) / static_cast<float>(tiles);
			const glm::mat4 tile = glm::translate(glm::mat4{ 1.0f }, longUnit * offset) * glm::scale(glm::mat4{ 1.0f }, tileScale);
			DrawMesh(mesh, boxWorld * tile * turn * fit, tint, alpha);
		}
	}

	void PropModels::DrawRamp(const glm::mat4& deckWorld, const glm::vec3& tint, float alpha)
	{
		if (!Ready(PropMesh::Ramp))
			return;

		// Deck box: X = width, Y = slab thickness (surface normal), Z = along the slope.
		const glm::vec3 across{ deckWorld[0] };
		const glm::vec3 normal{ deckWorld[1] };
		const glm::vec3 along{ deckWorld[2] };
		const glm::vec3 topCenter = glm::vec3{ deckWorld[3] } + normal * 0.5f;
		const glm::vec3 endA = topCenter + along * 0.5f;
		const glm::vec3 endB = topCenter - along * 0.5f;
		const glm::vec3 lip = endA.y <= endB.y ? endA : endB;
		const glm::vec3 crest = endA.y <= endB.y ? endB : endA;
		const float rise = crest.y - lip.y;
		if (rise < 0.05f)
			return;

		// Target frame: origin at the lip, U = horizontal run to the crest, V = rise, W = width.
		const glm::vec3 run{ crest.x - lip.x, 0.0f, crest.z - lip.z };
		glm::vec3 width = across;
		if (glm::dot(glm::cross(run, glm::vec3{ 0.0f, rise, 0.0f }), width) < 0.0f)
			width = -width; // keep the frame right-handed so normals are not mirrored
		const glm::mat4 frame = FromColumns(run, glm::vec3{ 0.0f, rise, 0.0f }, width, lip);

		const TexturedModel& model = *models[Index(PropMesh::Ramp)];
		const glm::vec3 lo = model.BoundsMin();
		const glm::vec3 hi = model.BoundsMax();
		const float crestX = lo.x + (hi.x - lo.x) * kRampCrestFraction;
		const float deckTopY = lo.y + (hi.y - lo.y) * kRampDeckTopFraction;
		const float centerZ = (lo.z + hi.z) * 0.5f;

		// Mesh -> (u along run 0..1, v up 0..1 at the deck top, w across -0.5..0.5).
		const glm::mat4 toUnit =
			glm::scale(glm::mat4{ 1.0f }, glm::vec3{ 1.0f / std::max(crestX - lo.x, 1e-4f),
				1.0f / std::max(deckTopY - lo.y, 1e-4f), 1.0f / std::max(hi.z - lo.z, 1e-4f) }) *
			glm::translate(glm::mat4{ 1.0f }, glm::vec3{ -lo.x, -lo.y, -centerZ });

		// Keep mesh x <= crestX.
		DrawMesh(PropMesh::Ramp, frame * toUnit, tint, alpha, glm::vec4{ -1.0f, 0.0f, 0.0f, crestX });
	}
}
