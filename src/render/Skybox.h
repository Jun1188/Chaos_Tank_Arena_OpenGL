#pragma once

#include <glm/glm.hpp>

#include <memory>
#include <string>

class Shader;

namespace render
{
// Cubemap skybox.
// - init(): sets up shader, cube VAO and cubemap. Generates a gradient cubemap if no images are found.
// - draw(): call before other objects. Strips view translation, pins depth to 1.0 (xyww)
//           and disables depth write, so everything drawn later covers it.
class Skybox
{
public:
    Skybox();
    ~Skybox();

    bool init();
    void draw(const glm::mat4& view, const glm::mat4& projection);
    void shutdown();

    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }
    // Sky brightness (1.0 = original). Lower it if the sky blooms too much.
    void setIntensity(float intensity) { intensity_ = intensity; }
    // Sky rotation around Y (radians), to align the sun with the directional light.
    void setYawRad(float yawRad) { yawRad_ = yawRad; }
    bool usingPlaceholder() const { return usingPlaceholder_; }

private:
    bool loadCubemapFromFolder(const std::string& folder);
    void createGradientCubemap();

    std::unique_ptr<Shader> shader_{};
    unsigned int vao_{0};
    unsigned int vbo_{0};
    unsigned int cubemap_{0};
    bool initialized_{false};
    bool enabled_{true};
    bool usingPlaceholder_{false};
    float intensity_{1.0f};
    float yawRad_{0.0f};
};
} // namespace render
