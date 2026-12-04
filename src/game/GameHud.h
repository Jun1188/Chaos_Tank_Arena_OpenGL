#pragma once

#include "shared/RenderBridge.h"

#include <vector>

namespace game
{
class GameHud
{
public:
    GameHud() = default;
    ~GameHud();
    GameHud(const GameHud&) = delete;
    GameHud& operator=(const GameHud&) = delete;

    bool init();
    void draw(const shared::RenderFrameSnapshot& frame, const shared::PresentedView& view);
    void shutdown();

private:
    struct Vertex2D
    {
        glm::vec2 pos{0.0f};
        glm::vec4 color{1.0f};
    };

    unsigned int program_{0};
    int orthoLoc_{-1};
    unsigned int vao_{0};
    unsigned int vbo_{0};
    std::size_t vboCapacity_{0};
    std::vector<Vertex2D> vertices_{};
};
} // namespace game
