#include "game/GameHud.h"

#include <gl/glew.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <iostream>
#include <print>
#include <string_view>

namespace game
{
namespace
{
constexpr const char* kHudVertexShader = R"(#version 460 core
layout (location = 0) in vec2 a_Pos;
layout (location = 1) in vec4 a_Color;
uniform mat4 u_Ortho;
out vec4 v_Color;
void main()
{
    gl_Position = u_Ortho * vec4(a_Pos, 0.0, 1.0);
    v_Color = a_Color;
}
)";

constexpr const char* kHudFragmentShader = R"(#version 460 core
in vec4 v_Color;
out vec4 FragColor;
void main()
{
    FragColor = v_Color;
}
)";

unsigned int compileHudStage(GLenum type, const char* src)
{
    const unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512]{};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::println(std::cerr, "[GameHud] Shader compile failed: {}", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

std::array<std::uint8_t, 7> glyphRows(char ch)
{
    switch (static_cast<char>(std::toupper(static_cast<unsigned char>(ch))))
    {
    case '0': return {14, 17, 19, 21, 25, 17, 14};
    case '1': return {4, 12, 4, 4, 4, 4, 14};
    case '2': return {14, 17, 1, 6, 8, 16, 31};
    case '3': return {30, 1, 1, 14, 1, 1, 30};
    case '4': return {2, 6, 10, 18, 31, 2, 2};
    case '5': return {31, 16, 30, 1, 1, 17, 14};
    case '6': return {6, 8, 16, 30, 17, 17, 14};
    case '7': return {31, 1, 2, 4, 8, 8, 8};
    case '8': return {14, 17, 17, 14, 17, 17, 14};
    case '9': return {14, 17, 17, 15, 1, 2, 12};
    case 'A': return {14, 17, 17, 31, 17, 17, 17};
    case 'B': return {30, 17, 17, 30, 17, 17, 30};
    case 'C': return {14, 17, 16, 16, 16, 17, 14};
    case 'D': return {30, 17, 17, 17, 17, 17, 30};
    case 'E': return {31, 16, 16, 30, 16, 16, 31};
    case 'F': return {31, 16, 16, 30, 16, 16, 16};
    case 'G': return {14, 17, 16, 23, 17, 17, 15};
    case 'H': return {17, 17, 17, 31, 17, 17, 17};
    case 'I': return {14, 4, 4, 4, 4, 4, 14};
    case 'J': return {7, 2, 2, 2, 18, 18, 12};
    case 'K': return {17, 18, 20, 24, 20, 18, 17};
    case 'L': return {16, 16, 16, 16, 16, 16, 31};
    case 'M': return {17, 27, 21, 21, 17, 17, 17};
    case 'N': return {17, 25, 21, 19, 17, 17, 17};
    case 'O': return {14, 17, 17, 17, 17, 17, 14};
    case 'P': return {30, 17, 17, 30, 16, 16, 16};
    case 'R': return {30, 17, 17, 30, 20, 18, 17};
    case 'S': return {15, 16, 16, 14, 1, 1, 30};
    case 'T': return {31, 4, 4, 4, 4, 4, 4};
    case 'U': return {17, 17, 17, 17, 17, 17, 14};
    case 'V': return {17, 17, 17, 17, 17, 10, 4};
    case 'W': return {17, 17, 17, 21, 21, 27, 17};
    case 'X': return {17, 17, 10, 4, 10, 17, 17};
    case 'Y': return {17, 17, 10, 4, 4, 4, 4};
    case 'Z': return {31, 1, 2, 4, 8, 16, 31};
    case '/': return {1, 2, 2, 4, 8, 8, 16};
    case '+': return {0, 4, 4, 31, 4, 4, 0};
    case '-': return {0, 0, 0, 31, 0, 0, 0};
    case ':': return {0, 4, 4, 0, 4, 4, 0};
    case '.': return {0, 0, 0, 0, 0, 12, 12};
    default: return {0, 0, 0, 0, 0, 0, 0};
    }
}
} // namespace

GameHud::~GameHud()
{
    shutdown();
}

bool GameHud::init()
{
    if (program_ != 0)
        return true;

    const unsigned int vs = compileHudStage(GL_VERTEX_SHADER, kHudVertexShader);
    const unsigned int fs = compileHudStage(GL_FRAGMENT_SHADER, kHudFragmentShader);
    if (vs != 0 && fs != 0)
    {
        program_ = glCreateProgram();
        glAttachShader(program_, vs);
        glAttachShader(program_, fs);
        glLinkProgram(program_);
        int linked = 0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!linked)
        {
            glDeleteProgram(program_);
            program_ = 0;
        }
    }
    if (vs != 0)
        glDeleteShader(vs);
    if (fs != 0)
        glDeleteShader(fs);
    if (program_ == 0)
        return false;

    orthoLoc_ = glGetUniformLocation(program_, "u_Ortho");

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    vboCapacity_ = 8192;
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vboCapacity_ * sizeof(Vertex2D)), nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<const void*>(offsetof(Vertex2D, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<const void*>(offsetof(Vertex2D, color)));
    glBindVertexArray(0);
    return true;
}

void GameHud::shutdown()
{
    if (vbo_ != 0)
    {
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }
    if (vao_ != 0)
    {
        glDeleteVertexArrays(1, &vao_);
        vao_ = 0;
    }
    if (program_ != 0)
    {
        glDeleteProgram(program_);
        program_ = 0;
    }
    orthoLoc_ = -1;
    vboCapacity_ = 0;
}

void GameHud::draw(const shared::RenderFrameSnapshot& frame, const shared::PresentedView& view, const HudLoopState& loop)
{
    if (program_ == 0 || vao_ == 0 || !view.valid)
        return;

    const float winW = std::max(view.windowSize.x, 1.0f);
    const float winH = std::max(view.windowSize.y, 1.0f);
    vertices_.clear();

    auto pushRect = [&](float x, float y, float w, float h, const glm::vec4& color)
    {
        const glm::vec2 p0{x, y};
        const glm::vec2 p1{x + w, y};
        const glm::vec2 p2{x + w, y + h};
        const glm::vec2 p3{x, y + h};
        vertices_.push_back({p0, color});
        vertices_.push_back({p1, color});
        vertices_.push_back({p2, color});
        vertices_.push_back({p0, color});
        vertices_.push_back({p2, color});
        vertices_.push_back({p3, color});
    };

    auto pushSegment = [&](const glm::vec2& a, const glm::vec2& b, float thickness, const glm::vec4& color)
    {
        const glm::vec2 diff = b - a;
        const float len = glm::length(diff);
        if (len < 1e-3f)
            return;
        const glm::vec2 normal = glm::vec2{-diff.y, diff.x} * (0.5f * thickness / len);
        vertices_.push_back({a - normal, color});
        vertices_.push_back({b - normal, color});
        vertices_.push_back({b + normal, color});
        vertices_.push_back({a - normal, color});
        vertices_.push_back({b + normal, color});
        vertices_.push_back({a + normal, color});
    };

    auto pushOutlineRect = [&](float x, float y, float w, float h, float t, const glm::vec4& color)
    {
        pushRect(x, y, w, t, color);
        pushRect(x, y + h - t, w, t, color);
        pushRect(x, y, t, h, color);
        pushRect(x + w - t, y, t, h, color);
    };

    auto pushArc = [&](const glm::vec2& center, float radius, float a0, float a1, int segments, float thickness, const glm::vec4& color)
    {
        for (int i = 0; i < segments; ++i)
        {
            const float u0 = static_cast<float>(i) / static_cast<float>(segments);
            const float u1 = static_cast<float>(i + 1) / static_cast<float>(segments);
            const float t0 = glm::mix(a0, a1, u0);
            const float t1 = glm::mix(a0, a1, u1);
            const glm::vec2 p0 = center + glm::vec2{std::cos(t0), std::sin(t0)} * radius;
            const glm::vec2 p1 = center + glm::vec2{std::cos(t1), std::sin(t1)} * radius;
            pushSegment(p0, p1, thickness, color);
        }
    };

    auto pushText = [&](float x, float y, float pixelSize, std::string_view text, const glm::vec4& color)
    {
        float cursorX = x;
        for (const char ch : text)
        {
            if (ch != ' ')
            {
                const auto rows = glyphRows(ch);
                for (int r = 0; r < 7; ++r)
                {
                    const std::uint8_t bits = rows[r];
                    for (int c = 0; c < 5; ++c)
                    {
                        if ((bits & (1u << (4 - c))) != 0)
                            pushRect(cursorX + static_cast<float>(c) * pixelSize, y + static_cast<float>(r) * pixelSize, pixelSize, pixelSize, color);
                    }
                }
            }
            cursorX += 6.0f * pixelSize;
        }
    };

    const bool isTitle = frame.matchOutcome == shared::MatchOutcome::Title;
    if (!isTitle)
    {
        // 1. Top-left player status panel (HP, Shift Boost, 1.2s Charge Zoom).
        const float panelX = 18.0f;
        const float panelY = 18.0f;
        const float panelW = 276.0f;
        const float panelH = 160.0f;
        pushRect(panelX, panelY, panelW, panelH, glm::vec4{0.05f, 0.07f, 0.11f, 0.78f});
        pushOutlineRect(panelX, panelY, panelW, panelH, 1.5f, glm::vec4{0.26f, 0.58f, 0.72f, 0.75f});

        const float hpRatio = (frame.playerMaxHp > 0)
            ? std::clamp(static_cast<float>(frame.playerHp) / static_cast<float>(frame.playerMaxHp), 0.0f, 1.0f)
            : 0.0f;
        const glm::vec4 hpColor = (hpRatio > 0.5f)
            ? glm::vec4{0.24f, 0.88f, 0.46f, 0.95f}
            : (hpRatio > 0.25f ? glm::vec4{0.96f, 0.76f, 0.18f, 0.95f} : glm::vec4{0.96f, 0.24f, 0.22f, 0.95f});
        pushText(panelX + 12.0f, panelY + 11.0f, 2.0f, std::format("HP {:3d}/{:3d}", frame.playerHp, frame.playerMaxHp), glm::vec4{0.92f, 0.96f, 1.0f, 0.95f});
        pushRect(panelX + 12.0f, panelY + 29.0f, panelW - 24.0f, 12.0f, glm::vec4{0.16f, 0.20f, 0.26f, 0.90f});
        pushRect(panelX + 12.0f, panelY + 29.0f, (panelW - 24.0f) * hpRatio, 12.0f, hpColor);

        const float boostRatio = std::clamp(frame.boostRatio, 0.0f, 1.0f);
        pushText(panelX + 12.0f, panelY + 48.0f, 1.8f, "BOOST", glm::vec4{0.68f, 0.90f, 1.0f, 0.90f});
        pushRect(panelX + 92.0f, panelY + 50.0f, panelW - 104.0f, 9.0f, glm::vec4{0.14f, 0.18f, 0.24f, 0.90f});
        pushRect(panelX + 92.0f, panelY + 50.0f, (panelW - 104.0f) * boostRatio, 9.0f, glm::vec4{0.22f, 0.84f, 1.0f, 0.95f});

        const bool zoomActive =
            (frame.trickshot.state == shared::TrickshotState::TransitionIn ||
             frame.trickshot.state == shared::TrickshotState::AimReady);
        const float chargeRatio = zoomActive ? 1.0f : std::clamp(frame.chargeProgress, 0.0f, 1.0f);
        pushText(panelX + 12.0f, panelY + 74.0f, 1.8f, zoomActive ? "ZOOM ON" : "CHARGE", glm::vec4{1.0f, 0.88f, 0.42f, 0.92f});
        pushRect(panelX + 92.0f, panelY + 76.0f, panelW - 104.0f, 9.0f, glm::vec4{0.14f, 0.18f, 0.24f, 0.90f});
        pushRect(
            panelX + 92.0f,
            panelY + 76.0f,
            (panelW - 104.0f) * chargeRatio,
            9.0f,
            zoomActive ? glm::vec4{1.0f, 0.56f, 0.16f, 0.96f} : glm::vec4{1.0f, 0.84f, 0.22f, 0.95f});

        // Dash gauge (fills while boosting; full = Shift+LMB missiles) and the Shift charge-dash speed.
        const float dashRatio = std::clamp(loop.dashGauge, 0.0f, 1.0f);
        const bool dashReady = dashRatio >= 1.0f;
        pushText(panelX + 12.0f, panelY + 100.0f, 1.8f, dashReady ? "MISSILE" : "DASH", glm::vec4{1.0f, 0.62f, 0.30f, 0.94f});
        pushRect(panelX + 92.0f, panelY + 102.0f, panelW - 104.0f, 9.0f, glm::vec4{0.14f, 0.18f, 0.24f, 0.90f});
        pushRect(panelX + 92.0f, panelY + 102.0f, (panelW - 104.0f) * dashRatio, 9.0f,
            dashReady ? glm::vec4{1.0f, 0.45f, 0.12f, 1.0f} : glm::vec4{0.92f, 0.52f, 0.22f, 0.92f});
        const float speedRatio = std::clamp(loop.dashCharge, 0.0f, 1.0f);
        const bool speedMax = speedRatio >= 1.0f;
        pushText(panelX + 12.0f, panelY + 126.0f, 1.8f, speedMax ? "MAX!" : "SPEED", glm::vec4{0.52f, 0.92f, 1.0f, 0.94f});
        pushRect(panelX + 92.0f, panelY + 128.0f, panelW - 104.0f, 9.0f, glm::vec4{0.14f, 0.18f, 0.24f, 0.90f});
        pushRect(panelX + 92.0f, panelY + 128.0f, (panelW - 104.0f) * speedRatio, 9.0f,
            speedMax ? glm::vec4{0.85f, 1.0f, 1.0f, 1.0f} : glm::vec4{0.30f, 0.86f, 1.0f, 0.92f});

        // 2. Top-right enemy & time-scale status card.
        const float rightW = 224.0f;
        const float rightX = winW - rightW - 18.0f;
        const float rightY = 18.0f;
        const float rightH = loop.hasGoal ? 96.0f : 74.0f;
        pushRect(rightX, rightY, rightW, rightH, glm::vec4{0.05f, 0.07f, 0.11f, 0.78f});
        pushOutlineRect(rightX, rightY, rightW, rightH, 1.5f, glm::vec4{0.78f, 0.36f, 0.28f, 0.78f});
        pushText(
            rightX + 12.0f,
            rightY + 12.0f,
            2.0f,
            std::format("ENEMY {}/{}", frame.aliveEnemies, frame.totalEnemies),
            glm::vec4{1.0f, 0.88f, 0.84f, 0.96f});

        for (std::uint32_t i = 0; i < frame.totalEnemies; ++i)
        {
            const bool alivePip = i < frame.aliveEnemies;
            const float pipX = rightX + 14.0f + static_cast<float>(i) * 26.0f;
            const float pipY = rightY + 36.0f;
            pushRect(
                pipX,
                pipY,
                18.0f,
                12.0f,
                alivePip ? glm::vec4{0.96f, 0.34f, 0.22f, 0.95f} : glm::vec4{0.24f, 0.26f, 0.30f, 0.75f});
        }

        if (loop.hasGoal)
        {
            pushText(rightX + 12.0f, rightY + 60.0f, 1.8f, std::format("FLAG {:.0f}M", loop.goalDistance),
                glm::vec4{1.0f, 0.86f, 0.30f, 0.95f});
        }

        if (frame.trickshot.timeScale < 0.98f)
        {
            pushText(
                rightX + 124.0f,
                rightY + 12.0f,
                1.8f,
                std::format("SLOW {:.2f}X", frame.trickshot.timeScale),
                glm::vec4{0.32f, 0.96f, 1.0f, 0.95f});
        }

        // 3. Cursor reticle + projected 3D muzzle impact marker.
        if (frame.matchOutcome == shared::MatchOutcome::Playing)
        {
            const glm::vec2 reticlePos{winW * 0.5f, winH * 0.5f};
            const bool blocked = frame.aimBlockedByWall || frame.pickBlockedByWall;
            const float lock = frame.hasZoomSubject ? frame.zoomAlphaFade : 0.0f;
            const glm::vec4 neutral{0.24f, 0.92f, 1.0f, 0.90f};
            const glm::vec4 locked{1.0f, 0.29f, 0.25f, 0.96f};
            const glm::vec4 aimAccent = blocked ? glm::vec4{1.0f, 0.65f, 0.18f, 0.97f}
                : glm::mix(neutral, locked, std::max(lock, frame.canHitEnemy ? 0.52f : 0.0f));

            const float gap = zoomActive ? 8.0f : 6.0f;
            const float arm = zoomActive ? 16.0f : 11.0f;
            const auto drawReticle = [&](float inset, float length, float width, const glm::vec4& color) {
                for (const glm::vec2 axis : {glm::vec2{1,0}, glm::vec2{-1,0}, glm::vec2{0,1}, glm::vec2{0,-1}})
                    pushSegment(reticlePos + axis * inset, reticlePos + axis * (inset + length), width, color);
            };

            const float trail = !blocked ? 4.0f * lock * (1.0f - lock) : 0.0f;
            if (trail > 0.02f)
            {
                for (const float sample : {3.0f, 2.0f, 1.0f})
                    drawReticle(gap + sample * 3.5f * (1.0f - lock), arm, 2.0f + sample,
                        {locked.r, locked.g, locked.b, 0.17f * trail / sample});
            }
            drawReticle(gap, arm, 2.0f, aimAccent);

            if (chargeRatio > 0.02f)
            {
                pushArc(
                    reticlePos,
                    22.0f,
                    -glm::half_pi<float>(),
                    -glm::half_pi<float>() + glm::two_pi<float>() * chargeRatio,
                    24,
                    2.5f,
                    glm::vec4{1.0f, 0.86f, 0.24f, 0.92f});
            }

            // Project true 3D muzzle impact point onto window coordinates.
            const glm::vec4 vp{
                static_cast<float>(view.viewport.x),
                static_cast<float>(view.viewport.y),
                static_cast<float>(view.viewport.z),
                static_cast<float>(view.viewport.w)};
            const glm::vec4 clip = view.projection * view.view * glm::vec4{frame.impactPoint, 1.0f};
            if (clip.w > 1e-4f && vp.z > 1.0f && vp.w > 1.0f)
            {
                const glm::vec3 fbPt = glm::project(frame.impactPoint, view.view, view.projection, vp);
                const float scaleToWinX = winW / vp.z;
                const float scaleToWinY = winH / vp.w;
                const glm::vec2 impactScreen{
                    (fbPt.x - vp.x) * scaleToWinX,
                    winH - (fbPt.y - vp.y) * scaleToWinY};

                if (impactScreen.x >= -32.0f && impactScreen.x <= winW + 32.0f &&
                    impactScreen.y >= -32.0f && impactScreen.y <= winH + 32.0f)
                {
                    const float mismatch = glm::distance(reticlePos, impactScreen);
                    if (mismatch > 18.0f)
                        pushSegment(reticlePos, impactScreen, 1.2f, glm::vec4{aimAccent.r, aimAccent.g, aimAccent.b, 0.36f});

                    const float d = frame.canHitEnemy ? 9.5f : 6.5f;
                    pushSegment(impactScreen + glm::vec2{0.0f, -d}, impactScreen + glm::vec2{d, 0.0f}, 2.0f, aimAccent);
                    pushSegment(impactScreen + glm::vec2{d, 0.0f}, impactScreen + glm::vec2{0.0f, d}, 2.0f, aimAccent);
                    pushSegment(impactScreen + glm::vec2{0.0f, d}, impactScreen + glm::vec2{-d, 0.0f}, 2.0f, aimAccent);
                    pushSegment(impactScreen + glm::vec2{-d, 0.0f}, impactScreen + glm::vec2{0.0f, -d}, 2.0f, aimAccent);
                }
            }
        }
    }

    if (frame.debugOverlay && frame.cameraPath.size() > 1 && frame.matchOutcome == shared::MatchOutcome::Playing)
    {
        const float width = std::min(300.0f, winW - 38.0f);
        const float height = 156.0f;
        if (width > 150.0f && winH > 350.0f)
        {
            const float left = winW - width - 18.0f;
            const float top = winH - height - 18.0f;
            const glm::vec4 rawColor{0.72f, 0.75f, 0.80f, 0.88f};
            const glm::vec4 clearColor{1.0f, 0.70f, 0.31f, 0.94f};
            const glm::vec4 finalColor{0.25f, 0.95f, 0.88f, 1.0f};
            const glm::vec4 pivotColor{0.80f, 0.59f, 0.96f, 0.95f};
            pushRect(left, top, width, height, {0.04f, 0.08f, 0.11f, 0.91f});
            pushOutlineRect(left, top, width, height, 1.0f, {0.39f, 0.53f, 0.60f, 0.85f});
            pushText(left + 10.0f, top + 10.0f, 1.45f, "PATH XZ", finalColor);
            pushText(left + 82.0f, top + 10.0f, 1.2f, "BASE", rawColor);
            pushText(left + 118.0f, top + 10.0f, 1.2f, "SAFE", clearColor);
            pushText(left + 155.0f, top + 10.0f, 1.2f, "FINAL", finalColor);

            const auto& samples = frame.cameraPath;
            glm::vec3 low = samples.front().presented;
            glm::vec3 high = low;
            for (const auto& sample : samples)
            {
                for (const auto point : {sample.requested, sample.collisionSafe, sample.presented, sample.pivot})
                {
                    low = glm::min(low, point);
                    high = glm::max(high, point);
                }
            }
            const glm::vec3 span = glm::max(high - low, glm::vec3{0.6f});
            const glm::vec3 center = (low + high) * 0.5f;
            const float scale = std::min((width - 24.0f) / span.x, 72.0f / span.z);
            const glm::vec2 chartCenter{left + width * 0.5f, top + 66.0f};
            const auto xz = [&](const glm::vec3& pos) {
                return chartCenter + glm::vec2{pos.x - center.x, pos.z - center.z} * scale;
            };
            const auto elevation = [&](std::size_t index, float y) {
                return glm::vec2{left + 12.0f + (width - 24.0f) *
                    static_cast<float>(index) / static_cast<float>(samples.size() - 1),
                    top + 128.0f - ((y - center.y) / span.y) * 31.0f};
            };
            pushSegment({left + 10.0f, top + 105.0f}, {left + width - 10.0f, top + 105.0f}, 1.0f,
                {0.39f, 0.53f, 0.60f, 0.65f});
            for (std::size_t i = 1; i < samples.size(); ++i)
            {
                const auto& before = samples[i - 1];
                const auto& after = samples[i];
                pushSegment(xz(before.requested), xz(after.requested), 1.0f, rawColor);
                pushSegment(xz(before.collisionSafe), xz(after.collisionSafe), 1.5f, clearColor);
                pushSegment(xz(before.presented), xz(after.presented), 1.7f, finalColor);
                pushSegment(elevation(i - 1, before.requested.y), elevation(i, after.requested.y), 1.0f, rawColor);
                pushSegment(elevation(i - 1, before.collisionSafe.y), elevation(i, after.collisionSafe.y), 1.3f, clearColor);
                pushSegment(elevation(i - 1, before.presented.y), elevation(i, after.presented.y), 1.4f, finalColor);
            }
            const auto& end = samples.back();
            const glm::vec2 eye = xz(end.presented);
            const glm::vec2 pivot = xz(end.pivot);
            pushRect(pivot.x - 2.0f, pivot.y - 2.0f, 4.0f, 4.0f, pivotColor);
            pushSegment(eye, eye + glm::vec2{end.forward.x, end.forward.z} * 13.0f, 2.0f, finalColor);
        }
    }

    if (frame.matchOutcome != shared::MatchOutcome::Playing)
    {
        const bool won = frame.matchOutcome == shared::MatchOutcome::Victory;
        const float scale = std::min({1.0f, winW / 540.0f, winH / 260.0f});
        const float bannerW = (isTitle ? 520.0f : 470.0f) * scale;
        const float bannerH = (isTitle ? 236.0f : 150.0f) * scale;
        const float bannerX = (winW - bannerW) * 0.5f;
        const float bannerY = (winH - bannerH) * 0.5f;
        const glm::vec4 accent = isTitle
            ? glm::vec4{0.40f, 0.87f, 0.98f, 1.0f}
            : won ? glm::vec4{0.26f, 0.94f, 0.56f, 1.0f} : glm::vec4{0.98f, 0.37f, 0.30f, 1.0f};
        const glm::vec4 caption{0.92f, 0.95f, 1.0f, 0.95f};
        const auto centerText = [&](std::string_view text, float offsetY, float size, const glm::vec4& color) {
            const float pixelSize = size * scale;
            const float width = (static_cast<float>(text.size()) * 6.0f - 1.0f) * pixelSize;
            pushText((winW - width) * 0.5f, bannerY + offsetY * scale, pixelSize, text, color);
        };

        pushRect(0.0f, 0.0f, winW, winH, glm::vec4{0.02f, 0.03f, 0.07f, 0.34f});
        pushRect(bannerX, bannerY, bannerW, bannerH, glm::vec4{0.04f, 0.06f, 0.10f, 0.95f});
        pushOutlineRect(bannerX, bannerY, bannerW, bannerH, 2.0f * scale, accent);
        if (isTitle)
        {
            centerText("CHAOS TANK ARENA", 22.0f, 4.0f, accent);
            centerText(std::format("REACH THE FLAG OR DEFEAT ALL {} ENEMIES", frame.totalEnemies), 64.0f, 2.0f, caption);
            centerText("WASD MOVE  /  MOUSE AIM", 97.0f, 1.9f, caption);
            centerText("LMB FIRE  /  HOLD RMB TO ZOOM", 118.0f, 1.9f, caption);
            centerText("SPACE JUMP  /  SHIFT+SPACE BLAST DASH", 139.0f, 1.9f, caption);
            centerText("HOLD SHIFT CHARGE  /  SHIFT+LMB MISSILES  /  RMB AIM+LMB MEGA SHELL", 160.0f, 1.9f, caption);
            centerText("ENTER START  /  ESC QUIT", 192.0f, 2.5f, accent);
        }
        else
        {
            centerText(won ? "VICTORY" : "DEFEAT", 24.0f, 4.8f, accent);
            centerText(won ? (loop.goalReached ? "FLAG CAPTURED" : "ALL ENEMIES DEFEATED") : "TANK DESTROYED",
                72.0f, 2.2f, caption);
            centerText("ENTER RETRY  /  ESC QUIT", 104.0f, 2.4f, caption);
        }
    }

    if (loop.paused && frame.matchOutcome == shared::MatchOutcome::Playing)
    {
        const float scale = std::min({1.0f, winW / 540.0f, winH / 260.0f});
        const float bannerW = 360.0f * scale;
        const float bannerH = 110.0f * scale;
        const float bannerX = (winW - bannerW) * 0.5f;
        const float bannerY = (winH - bannerH) * 0.5f;
        const glm::vec4 accent{1.0f, 0.84f, 0.30f, 1.0f};
        const auto centerText = [&](std::string_view text, float offsetY, float size, const glm::vec4& color) {
            const float pixelSize = size * scale;
            const float width = (static_cast<float>(text.size()) * 6.0f - 1.0f) * pixelSize;
            pushText((winW - width) * 0.5f, bannerY + offsetY * scale, pixelSize, text, color);
        };
        pushRect(0.0f, 0.0f, winW, winH, glm::vec4{0.02f, 0.03f, 0.07f, 0.40f});
        pushRect(bannerX, bannerY, bannerW, bannerH, glm::vec4{0.04f, 0.06f, 0.10f, 0.95f});
        pushOutlineRect(bannerX, bannerY, bannerW, bannerH, 2.0f * scale, accent);
        centerText("PAUSED", 22.0f, 4.4f, accent);
        centerText("P RESUME  /  ESC QUIT", 70.0f, 2.0f, glm::vec4{0.92f, 0.95f, 1.0f, 0.95f});
    }

    if (vertices_.empty())
        return;

    const GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevDepthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const glm::mat4 ortho = glm::ortho(0.0f, winW, winH, 0.0f, -1.0f, 1.0f);
    glUseProgram(program_);
    if (orthoLoc_ >= 0)
        glUniformMatrix4fv(orthoLoc_, 1, GL_FALSE, glm::value_ptr(ortho));

    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    if (vertices_.size() > vboCapacity_)
    {
        vboCapacity_ = vertices_.size() * 2;
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vboCapacity_ * sizeof(Vertex2D)), nullptr, GL_DYNAMIC_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(vertices_.size() * sizeof(Vertex2D)), vertices_.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices_.size()));
    glBindVertexArray(0);
    glUseProgram(0);

    glDepthMask(prevDepthMask);
    if (!prevBlend)
        glDisable(GL_BLEND);
    if (prevDepthTest)
        glEnable(GL_DEPTH_TEST);
}
} // namespace game
