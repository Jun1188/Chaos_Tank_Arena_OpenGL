#pragma once

#include <memory>

#include <glm/glm.hpp>

class Shader;

namespace render
{
	class TexturedModel;

	// Test hook for TexturedModel: draws a slowly rotating brick cube
	// (diffuse + specular + normal map) next to the arena start position.
	// Remove the [render:textured] lines in main.cpp when real models use TexturedModel.
	class TexturedModelDemo
	{
	public:
		TexturedModelDemo();
		~TexturedModelDemo();

		bool Init();
		void Draw(const glm::mat4& view, const glm::mat4& projection);
		void Shutdown();

		void SetEnabled(bool value) { enabled = value; }
		void SetNormalMapEnabled(bool value) { normalMapEnabled = value; }	// for before/after comparison
		bool NormalMapEnabled() const { return normalMapEnabled; }

	private:
		std::unique_ptr<Shader> shader{};
		std::unique_ptr<TexturedModel> model{};
		glm::vec3 position{ -3.0f, 1.2f, 6.0f };
		float scale{ 2.0f };
		bool enabled{ true };
		bool normalMapEnabled{ true };
	};
}
