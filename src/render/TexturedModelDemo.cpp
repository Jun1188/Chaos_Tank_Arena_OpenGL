#include "TexturedModelDemo.h"
#include "TexturedModel.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <print>
#include <string_view>
#include <vector>

#include <gl/glew.h>
#include <glm/gtc/matrix_transform.hpp>

#include <Shader.h>

namespace render
{
	namespace
	{
		// Same rule as tmpBoxing::resolveRepoPath / Skybox: repo root or build/<Platform>/<Config>.
		std::filesystem::path ResolvePath(std::string_view repoRelative)
		{
			const std::filesystem::path rel = std::filesystem::path{ repoRelative }.lexically_normal();
			std::error_code ec{};
			if (std::filesystem::exists(rel, ec))
				return rel;
			const std::filesystem::path fromBuild = (std::filesystem::path{ "../../.." } / rel).lexically_normal();
			ec.clear();
			if (std::filesystem::exists(fromBuild, ec))
				return fromBuild;
			return rel;
		}

		float SecondsSinceStart()
		{
			static const auto start = std::chrono::steady_clock::now();
			return std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
		}
	}

	TexturedModelDemo::TexturedModelDemo() = default;
	TexturedModelDemo::~TexturedModelDemo() = default;

	bool TexturedModelDemo::Init()
	{
		shader = std::make_unique<Shader>(
			ResolvePath("assets/shaders/texturedModel.vs").string(),
			ResolvePath("assets/shaders/texturedModel.fs").string());
		model = std::make_unique<TexturedModel>();
		if (!model->Load(ResolvePath("assets/models/texture_test/test_cube.obj")))
		{
			std::println(std::cerr, "[render] TexturedModelDemo: test cube not loaded, demo disabled.");
			enabled = false;
			return false;
		}
		return true;
	}

	void TexturedModelDemo::Draw(const glm::mat4& view, const glm::mat4& projection)
	{
		if (!enabled || !shader || !model || !model->Ready())
			return;

		shader->Bind();
		shader->SetUniform("view", view);
		shader->SetUniform("projection", projection);
		shader->SetUniform("u_ViewPos", glm::vec3(glm::inverse(view)[3]));

		const float t = SecondsSinceStart();
		glm::mat4 world = glm::translate(glm::mat4{ 1.0f }, position);
		world = glm::rotate(world, t * 0.5f, glm::vec3{ 0.0f, 1.0f, 0.0f });
		world = glm::rotate(world, 0.35f, glm::vec3{ 1.0f, 0.0f, 0.0f });
		world = glm::scale(world, glm::vec3{ scale });

		// Normal map on/off without reloading: clear the slot, draw, restore.
		std::vector<unsigned int> savedNormals{};
		if (!normalMapEnabled)
		{
			for (std::size_t i = 0; i < model->PartCount(); ++i)
			{
				savedNormals.push_back(model->PartMaterial(i).maps[static_cast<int>(TextureSlot::Normal)]);
				model->PartMaterial(i).maps[static_cast<int>(TextureSlot::Normal)] = 0;
			}
		}

		model->Draw(*shader, world);

		for (std::size_t i = 0; i < savedNormals.size(); ++i)
			model->PartMaterial(i).maps[static_cast<int>(TextureSlot::Normal)] = savedNormals[i];
	}

	void TexturedModelDemo::Shutdown()
	{
		model.reset();
		shader.reset();
		DefaultTextures::Get().Release();
	}
}
