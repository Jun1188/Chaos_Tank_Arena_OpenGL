#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#define CG_APPLICATION_CUSTOM_CALLBACK_KEY
#define CG_APPLICATION_CUSTOM_CALLBACK_MOUSE_BUTTON
#define CG_APPLICATION_CUSTOM_CALLBACK_CURSOR_POS
#include <Application.inl>

#include "game/ArenaScene.h"
#include "game/GameHud.h"
#include "game/TimeManager.h"
#include "render/CameraController.h"
#include "render/ParticleFx.h" // [render:particles]
#include "render/DynamicLightPool.h" // [render:dynamiclight]
#include "render/Skybox.h" // [render:skybox]
#include "render/TexturedModelDemo.h" // [render:textured]
#include "render/Bloom.h" // [render:bloom]
#include "render/ShadowMap.h" // [render:shadow]
#include "tmpBoxing/PreviewRenderer.h"

namespace
{
struct RuntimeState
{
    game::InputBuffer input{};
    game::TimeManager timeManager{};
    game::ArenaScene scene{};
    game::GameHud hud{};
    tmpBoxing::PreviewRenderer previewRenderer{};
    render::Skybox skybox{}; // [render:skybox]
    render::TexturedModelDemo texturedDemo{}; // [render:textured]
    render::Bloom bloom{}; // [render:bloom]
    game::PreviewFrame latestFrame{};
    game::PresentedView presentedView{};

    glm::vec3 quarterAnchorPos{0.0f, 0.0f, 10.0f};
    float aimYaw{0.0f};
    float aimPitch{-0.12f};
    glm::vec2 pendingZoomDelta{0.0f};
    bool waitForMouseSample{true};
    bool mouseCaptured{false};
    float smoothedAirHeight{0.0f};
    float smoothedMotionSpread{0.0f};
    float cameraArmLength{-1.0f};
    float zoomArmLength{-1.0f};
    glm::vec3 mainCamPos{1.6f, 10.6f, 23.5f};
    glm::vec3 mainCamLookAt{0.0f, 0.9f, 6.2f};
    float mainCamFovDeg{45.0f};
    render::CameraController cameraController{};
    render::ParticleFx particleFx{}; // [render:particles]
    render::DynamicLightPool dynamicLights{}; // [render:dynamiclight]
    float trailTimer{};
    float cameraKick{};
    bool debugBurstHeld{};
    bool prevZoomActive{false};

    std::string lastWindowTitle{};

    void shutdown()
    {
        hud.shutdown();
        previewRenderer.shutdown();
        particleFx.Shutdown(); // [render:particles]
        render::MainLightShadow().Shutdown(); // [render:shadow]
        dynamicLights.Shutdown(); // [render:dynamiclight]
        skybox.shutdown(); // [render:skybox]
        texturedDemo.Shutdown(); // [render:textured]
        bloom.Shutdown(); // [render:bloom]
    }
};

RuntimeState g_Runtime{};

float wrapAnglePiMain(float angle)
{
    constexpr float kPi = 3.14159265358979323846f;
    while (angle > kPi)
        angle -= 2.0f * kPi;
    while (angle < -kPi)
        angle += 2.0f * kPi;
    return angle;
}

glm::vec3 manualAimDirection()
{
    const float yaw = g_Runtime.aimYaw;
    const float pitch = g_Runtime.aimPitch;
    return {-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}

void updateManualCamera(float rawDt)
{
    auto& runtime = g_Runtime;
    const float alpha = runtime.scene.matchOutcome() == shared::MatchOutcome::Playing
        ? runtime.timeManager.alpha() : 1.0f;
    const game::AimCameraContext ctx = runtime.scene.cameraAimContext(alpha);
    const glm::vec3 aim = manualAimDirection();
    const glm::vec3 forward = glm::normalize(glm::vec3{aim.x, 0.0f, aim.z});
    const glm::vec3 right = glm::cross(forward, glm::vec3{0.0f, 1.0f, 0.0f});
    const bool highAirborne = ctx.airborne && ctx.heightAboveGround > 0.85f;
    const float height = highAirborne ? ctx.heightAboveGround : 0.0f;
    const float blend = 1.0f - std::exp(-6.0f * rawDt);
    const glm::vec3 anchor = ctx.playerPos - glm::vec3{0.0f, height * 0.38f, 0.0f};
    if (rawDt > 0.0f)
    {
        runtime.quarterAnchorPos = glm::mix(runtime.quarterAnchorPos, anchor, blend);
        const glm::vec3 error = anchor - runtime.quarterAnchorPos;
        const float distance = glm::length(error);
        if (distance > 2.7f)
            runtime.quarterAnchorPos += error * ((distance - 2.7f) / distance);
    }
    runtime.smoothedAirHeight = glm::mix(runtime.smoothedAirHeight, height, blend);
    runtime.smoothedMotionSpread = glm::mix(
        runtime.smoothedMotionSpread, std::clamp(ctx.planarSpeed * 0.08f, 0.0f, 1.4f), blend);

    const glm::vec3 pivot = runtime.quarterAnchorPos + forward * 2.0f + glm::vec3{0.0f, 1.55f, 0.0f};
    runtime.mainCamPos = pivot - aim * (10.0f + runtime.smoothedAirHeight * 0.22f
        + runtime.smoothedMotionSpread) + right * 0.9f;
    runtime.mainCamPos.y = std::max(runtime.mainCamPos.y, 1.25f);
    const glm::vec3 visualAnchor = ctx.playerPos + glm::vec3{0.0f, 2.05f, 0.0f};
    float probeArm = runtime.cameraArmLength;
    float& arm = rawDt > 0.0f ? runtime.cameraArmLength : probeArm;
    runtime.mainCamPos = runtime.scene.fitCamera(visualAnchor, runtime.mainCamPos, arm, rawDt);
    runtime.mainCamLookAt = runtime.scene.constrainCameraLook(
        runtime.mainCamPos, runtime.mainCamPos + aim * 22.0f, visualAnchor);
}

// Fixed ticks own burst creation. Drawing another camera only reads the resulting pools.
void updateFrameEffects(float rawDt)
{
    auto& runtime = g_Runtime;
    auto& particles = runtime.particleFx.System();
    const float scaledDt = rawDt * runtime.latestFrame.trickshot.timeScale;
    particles.Update(scaledDt);
    runtime.cameraKick *= std::exp(-18.0f * rawDt);
    for (const auto& event : runtime.scene.consumeEffects())
    {
        render::FxKind kind = render::FxKind::ImpactSpark;
        switch (event.kind)
        {
        case shared::FXKind::Fired:
            kind = render::FxKind::MuzzleFlash;
            runtime.dynamicLights.SpawnMuzzleFlash(event.position);
            if (event.sourceId == runtime.scene.player().id())
                runtime.cameraKick = 3.2f;
            break;
        case shared::FXKind::Takeoff:
            runtime.cameraKick = std::max(runtime.cameraKick, event.scale);
            [[fallthrough]];
        case shared::FXKind::HitTank:
            if (event.targetId == runtime.scene.player().id())
                runtime.cameraKick = std::max(runtime.cameraKick, 2.0f);
            [[fallthrough]];
        case shared::FXKind::Explosion:
            kind = render::FxKind::Explosion;
            runtime.dynamicLights.SpawnExplosion(event.position);
            break;
        case shared::FXKind::Landing:
            kind = render::FxKind::Dust;
            if (event.sourceId == runtime.scene.player().id())
                runtime.cameraKick = std::max(runtime.cameraKick, 1.1f);
            break;
        case shared::FXKind::Impact: break;
        }
        particles.EmitBurst({kind, event.position, event.direction, event.scale});
    }
    runtime.trailTimer += scaledDt;
    const bool emitSmoke = runtime.trailTimer >= 0.015f;
    if (emitSmoke)
        runtime.trailTimer = std::fmod(runtime.trailTimer, 0.015f);
    for (const auto& shell : runtime.latestFrame.shells)
    {
        particles.AddBillboard(shell.position, 0.55f, {1, 0.8f, 0.4f, 1});
        if (emitSmoke)
            particles.EmitBurst({render::FxKind::Smoke, shell.position, -shell.velocity, 1.0f});
    }
    GLFWwindow* window = glfwGetCurrentContext();
    const bool debugDown = runtime.latestFrame.matchOutcome == shared::MatchOutcome::Playing
        && window && glfwGetKey(window, GLFW_KEY_F11) == GLFW_PRESS;
    if (debugDown && !runtime.debugBurstHeld)
        particles.EmitBurst({render::FxKind::Explosion, runtime.latestFrame.playerPos +
            runtime.scene.playerInterpolatedForwardXZ(1.0f) * 6.0f + glm::vec3{0, 0.5f, 0}, {0, 1, 0}, 1.5f});
    runtime.debugBurstHeld = debugDown;
    runtime.dynamicLights.Update(scaledDt);
    runtime.dynamicLights.Upload();
}

void resetArenaCamera(Camera& cam)
{
    const game::AimCameraContext ctx = g_Runtime.scene.cameraAimContext(0.0f);
    g_Runtime.quarterAnchorPos = ctx.playerPos;
    const glm::vec3 facing = g_Runtime.scene.playerInterpolatedForwardXZ(1.0f);
    g_Runtime.aimYaw = std::atan2(-facing.x, -facing.z);
    g_Runtime.cameraArmLength = -1.0f;
    g_Runtime.zoomArmLength = -1.0f;
    g_Runtime.aimPitch = -0.12f;
    g_Runtime.pendingZoomDelta = glm::vec2{0.0f};
    g_Runtime.waitForMouseSample = true;
    g_Runtime.smoothedAirHeight = 0.0f;
    g_Runtime.smoothedMotionSpread = 0.0f;
    g_Runtime.mainCamFovDeg = 45.0f;
    g_Runtime.cameraController.Reset(g_Runtime.mainCamFovDeg);
    g_Runtime.prevZoomActive = false;
    updateManualCamera(0.0f);
    cam.PlaceAt(g_Runtime.mainCamPos);
    cam.Zoom(g_Runtime.mainCamFovDeg);
    cam.FocusAt(g_Runtime.mainCamLookAt);
}

std::string_view trickshotStateLabel(game::TrickshotState state)
{
    switch (state)
    {
    case game::TrickshotState::TransitionIn:
        return "ZOOM_IN";
    case game::TrickshotState::AimReady:
        return "ZOOM_AIM";
    case game::TrickshotState::TransitionOut:
        return "RETURN";
    default:
        return "IDLE";
    }
}
} // namespace

int main()
{
    Application app{1280, 720};
    const int result = app.Init("Chaos Tank Arena");
    if (result != 0)
        return result;

    app.Run();
    g_Runtime.shutdown();
    return 0;
}

void Application::OnInit()
{
    AppendCamera(g_Runtime.mainCamPos, glm::vec3{0.0f, 1.0f, 0.0f}, g_Runtime.mainCamFovDeg, -90.0f, -35.0f);
    mouseActiveCamera = -1;
    glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    glfwSetInputMode(m_Window, GLFW_LOCK_KEY_MODS, GLFW_TRUE);

    // The framework's default mouse button callback captures the cursor and activates its own camera.
    glfwSetMouseButtonCallback(m_Window, [](GLFWwindow* window, int button, int action, int mods) {
        auto* app = static_cast<Application*>(glfwGetWindowUserPointer(window));
        if (app) app->OnMouseButtonEvent(button, action, mods);
    });
    glfwSetCursorPosCallback(m_Window, [](GLFWwindow* window, double x, double y) {
        auto* app = static_cast<Application*>(glfwGetWindowUserPointer(window));
        if (app) app->OnCursorMoveEvent(static_cast<float>(x), static_cast<float>(y));
    });
    glfwSetWindowFocusCallback(m_Window, [](GLFWwindow*, int focused) {
        if (!focused)
            g_Runtime.input.reset();
        g_Runtime.waitForMouseSample = true;
        g_Runtime.pendingZoomDelta = glm::vec2{0.0f};
    });

    g_Runtime.previewRenderer.init();
    g_Runtime.hud.init();
    g_Runtime.particleFx.Init(); // [render:particles]
    render::MainLightShadow().Init(2048); // [render:shadow] 2048 depth map covering the whole arena.

    g_Runtime.dynamicLights.Init(); // [render:dynamiclight]
    g_Runtime.skybox.init(); // [render:skybox]
    g_Runtime.texturedDemo.Init(); // [render:textured]
    g_Runtime.bloom.Init(static_cast<int>(m_ScreenSize.x), static_cast<int>(m_ScreenSize.y)); // [render:bloom]
    g_Runtime.input.reset();
    g_Runtime.timeManager.reset();
    g_Runtime.scene.reset(shared::MatchOutcome::Title);
    const glm::vec2 mapExtent = g_Runtime.scene.mapHalfExtents();
    render::MainLightShadow().SetCoverage({0.0f, 1.5f, 0.0f}, std::max(mapExtent.x, mapExtent.y) + 6.0f);
    resetArenaCamera(m_Cameras[0]);
    g_Runtime.latestFrame = g_Runtime.scene.buildFrame(0.0f);

    std::println(
        "[Controls] Enter: Start/Retry | Mouse: Camera & Aim | WASD: Aim-Relative Move | r: Align Hull | Shift+R / F5: Scene Reset | Shift: Boost | Hold RMB: Zoom+Slow -> LMB: Fire | Hold LMB >=1.2s: Charge Zoom | Space: Explosion Jump | Shift+Space: Enhanced Jump | T / F1: Debug Boxes Toggle | F2: QA | F3: QA-12 | ESC: Quit");
}

void Application::OnKeyEvent(int key, int action, int mods)
{
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
    {
        glfwSetWindowShouldClose(m_Window, GLFW_TRUE);
        return;
    }

    // [render:bloom] F6: toggle bloom, F7: tone map mode, F8: bloom-only view.
    if (action == GLFW_PRESS && (key == GLFW_KEY_F6 || key == GLFW_KEY_F7 || key == GLFW_KEY_F8))
    {
        if (key == GLFW_KEY_F6) g_Runtime.bloom.ToggleEnabled();
        if (key == GLFW_KEY_F7) g_Runtime.bloom.CycleToneMap();
        if (key == GLFW_KEY_F8) g_Runtime.bloom.CycleDebugView();
        return;
    }

    // [render:shadow] F9: toggle shadows, F10: PCF kernel 1x1/3x3/5x5.
    if (render::MainLightShadow().HandleKey(key, action))
        return;

    if (key == GLFW_KEY_F2 && action == GLFW_PRESS)
    {
        game::runCp01UnitChecks();
        game::runCp02UnitChecks();
        game::runCp04UnitChecks();
        game::runCp05UnitChecks();
        return;
    }

    g_Runtime.input.onKey(key, action, mods);
}

void Application::OnMouseButtonEvent(int button, int action, int /*mods*/)
{
    if (g_Runtime.mouseCaptured)
    {
        if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS)
            g_Runtime.scene.queueZoomPick(g_Runtime.presentedView);
        g_Runtime.input.onMouseButton(button, action);
    }
}

void Application::OnCursorMoveEvent(float xPos, float yPos)
{
    if (!g_Runtime.mouseCaptured)
        return;

    if (g_Runtime.waitForMouseSample)
    {
        g_Runtime.input.resyncCursor();
        g_Runtime.waitForMouseSample = false;
    }
    g_Runtime.input.onCursorPos(xPos, yPos);
}

void Application::Update()
{
    const float clampedRawDt = std::clamp(deltaTime, 0.0f, 0.1f);
    const glm::vec2 rawMouseDelta = g_Runtime.input.consumeRawMouseDelta();
    if (g_Runtime.scene.trickshot().isZoomActive())
        g_Runtime.scene.adjustZoomAim(rawMouseDelta);
    else if (g_Runtime.input.peekCommand().selectTargetRequested)
        g_Runtime.pendingZoomDelta += rawMouseDelta;
    else
    {
        g_Runtime.aimYaw = wrapAnglePiMain(g_Runtime.aimYaw - rawMouseDelta.x * 0.0032f);
        g_Runtime.aimPitch = std::clamp(g_Runtime.aimPitch - rawMouseDelta.y * 0.0018f, -0.72f, 0.34f);
    }
    updateManualCamera(0.0f);

    g_Runtime.timeManager.beginFrame(deltaTime, g_Runtime.scene.timeScale());
    while (g_Runtime.timeManager.consumeStep())
    {
        game::TickCommand cmd = g_Runtime.input.peekCommand();
        cmd.centralAim = true;
        cmd.aimRayOrigin = g_Runtime.mainCamPos;
        cmd.aimDirection = glm::normalize(g_Runtime.mainCamLookAt - g_Runtime.mainCamPos);
        cmd.zoomMouseDelta = g_Runtime.pendingZoomDelta;
        g_Runtime.pendingZoomDelta = glm::vec2{0.0f};
        const bool restarted = g_Runtime.scene.fixedUpdate(
            g_Runtime.timeManager.fixedDt(),
            cmd,
            g_Runtime.presentedView);
        g_Runtime.input.consumeOneShot();

        if (restarted)
        {
            g_Runtime.input.reset();
            g_Runtime.timeManager.reset();
            g_Runtime.trailTimer = g_Runtime.cameraKick = 0.0f;
            g_Runtime.presentedView.valid = false;
            g_Runtime.dynamicLights.Clear(); // [render:dynamiclight]
            g_Runtime.particleFx.Reset();
            g_Runtime.previewRenderer.clearPlayerMotion(); // [render:particles]
            if (!m_Cameras.empty())
                resetArenaCamera(m_Cameras[0]);
            break;
        }
    }

    const bool inCombat = g_Runtime.scene.matchOutcome() == shared::MatchOutcome::Playing;
    if (inCombat != g_Runtime.mouseCaptured)
    {
        g_Runtime.mouseCaptured = inCombat;
        g_Runtime.input.reset();
        g_Runtime.pendingZoomDelta = glm::vec2{0.0f};
        g_Runtime.waitForMouseSample = true;
        glfwSetInputMode(m_Window, GLFW_CURSOR, inCombat ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    }

    updateManualCamera(clampedRawDt);
    const float renderAlpha = inCombat ? g_Runtime.timeManager.alpha() : 1.0f;
    const game::TickCommand pending = g_Runtime.input.peekCommand();
    g_Runtime.scene.updateRealTime(
        clampedRawDt,
        renderAlpha,
        glm::vec2{0.0f},
        pending.rmbHeld || pending.rmbReleased,
        pending.lmbHeld || (pending.lmbReleased && g_Runtime.scene.trickshot().isLeftHoldZoom()),
        g_Runtime.mainCamPos,
        g_Runtime.mainCamLookAt,
        g_Runtime.mainCamFovDeg);

    g_Runtime.latestFrame = g_Runtime.scene.buildFrame(renderAlpha);
    g_Runtime.previewRenderer.recordPlayerMotion(g_Runtime.latestFrame, clampedRawDt);
    updateFrameEffects(clampedRawDt);
    g_Runtime.scene.clearFrameHits();

    // Start FOV blend on trickshot zoom enter/exit (uses rawDt, unaffected by slow-mo).
    game::CameraRequest camReq = g_Runtime.latestFrame.cameraRequest;
    const game::TrickshotState zoomState = g_Runtime.latestFrame.trickshot.state;
    const bool zoomIn = (zoomState == game::TrickshotState::TransitionIn || zoomState == game::TrickshotState::AimReady);
    if (zoomIn != g_Runtime.prevZoomActive)
    {
        const game::TrickshotConfig& tsConfig = g_Runtime.scene.trickshot().config();
        const float durationSec = zoomIn ? tsConfig.transitionInDurationSec : tsConfig.transitionOutDurationSec;
        g_Runtime.cameraController.ZoomFrom(g_Runtime.cameraController.CurrentFov());
        g_Runtime.cameraController.ZoomTo(zoomIn ? camReq.fovDeg : g_Runtime.mainCamFovDeg);
        g_Runtime.cameraController.ZoomSpeed(1.0f / std::max(durationSec, 1e-4f));
        g_Runtime.prevZoomActive = zoomIn;
    }
    g_Runtime.cameraController.Update(camReq, clampedRawDt);
    camReq.fovDeg += g_Runtime.cameraKick;

    if (!m_Cameras.empty())
    {
        if (camReq.active)
        {
            const glm::vec3 playerAnchor = g_Runtime.scene.playerInterpolatedPosition(renderAlpha)
                + glm::vec3{0.0f, 2.05f, 0.0f};
            const glm::vec3 eye = g_Runtime.scene.fitCamera(
                playerAnchor, camReq.position, g_Runtime.zoomArmLength, clampedRawDt);
            m_Cameras[0].PlaceAt(eye);
            m_Cameras[0].Zoom(camReq.fovDeg);
            m_Cameras[0].FocusAt(g_Runtime.scene.constrainCameraLook(eye, camReq.lookAt, playerAnchor));
        }
        else
        {
            g_Runtime.zoomArmLength = -1.0f;
            m_Cameras[0].PlaceAt(g_Runtime.mainCamPos);
            m_Cameras[0].Zoom(camReq.fovDeg);
            m_Cameras[0].FocusAt(g_Runtime.mainCamLookAt);
        }
    }

    const auto& ts = g_Runtime.latestFrame.trickshot;
    const std::string_view outcomeLabel =
        (g_Runtime.latestFrame.matchOutcome == shared::MatchOutcome::Victory) ? "VICTORY"
        : (g_Runtime.latestFrame.matchOutcome == shared::MatchOutcome::Defeat) ? "DEFEAT"
        : (g_Runtime.latestFrame.matchOutcome == shared::MatchOutcome::Title) ? "ENTER TO START"
        : "COMBAT";
    std::string nextTitle = std::format(
        "Chaos Tank Arena | {} | HP: {}/{} | Enemies: {}/{} | Focus: {} | Zoom: {} ({:.2f}x, {:.0f}deg) | Shift+R:Reset",
        outcomeLabel,
        g_Runtime.latestFrame.playerHp,
        g_Runtime.latestFrame.playerMaxHp,
        g_Runtime.latestFrame.aliveEnemies,
        g_Runtime.latestFrame.totalEnemies,
        ts.selectedTargetId == game::kInvalidEntityId ? std::string{"None"} : std::format("ID={}", ts.selectedTargetId),
        trickshotStateLabel(ts.state),
        ts.timeScale,
        g_Runtime.cameraController.CurrentFov());
    if (nextTitle != g_Runtime.lastWindowTitle)
    {
        g_Runtime.lastWindowTitle = std::move(nextTitle);
        glfwSetWindowTitle(m_Window, g_Runtime.lastWindowTitle.c_str());
    }
}

void Application::Clear()
{
    glClearColor(0.08f, 0.09f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    g_Runtime.bloom.BeginFrame(static_cast<int>(m_ScreenSize.x), static_cast<int>(m_ScreenSize.y)); // [render:bloom] 3D drawn after this goes to the HDR FBO.
}

void Application::Render(const glm::mat4& viewMatrix, const glm::mat4& projectionMatrix, int cameraIdx)
{
    if (cameraIdx == 0 && !m_CameraViewports.empty())
    {
        const glm::ivec4 rawVp = m_CameraViewports[0];
        const int vpW = rawVp.z - rawVp.x;
        const int vpH = rawVp.w - rawVp.y;
        const int vpBottomY = static_cast<int>(m_ScreenSize.y) - rawVp.w;

        int winW = static_cast<int>(m_ScreenSize.x);
        int winH = static_cast<int>(m_ScreenSize.y);
        if (m_Window != nullptr)
            glfwGetWindowSize(m_Window, &winW, &winH);

        g_Runtime.presentedView.view = viewMatrix;
        g_Runtime.presentedView.projection = projectionMatrix;
        g_Runtime.presentedView.viewport = glm::ivec4{rawVp.x, vpBottomY, vpW, vpH};
        g_Runtime.presentedView.windowSize = glm::vec2{static_cast<float>(winW), static_cast<float>(winH)};
        g_Runtime.presentedView.valid = (vpW > 0 && vpH > 0 && winW > 0 && winH > 0);
    }

    // [render:shadow] Light-view depth pass (once per frame on camera 0; restores FBO/viewport).
    if (cameraIdx == 0)
        render::MainLightShadow().RenderDepthPass([](const glm::mat4& lightView, const glm::mat4& lightProjection) {
            g_Runtime.previewRenderer.drawShadowCasters(g_Runtime.latestFrame, lightView, lightProjection);
        });

    g_Runtime.skybox.draw(viewMatrix, projectionMatrix); // [render:skybox] Draw before other objects.
    g_Runtime.previewRenderer.draw(g_Runtime.latestFrame, viewMatrix, projectionMatrix);
    if (g_Runtime.latestFrame.debugOverlay)
        g_Runtime.texturedDemo.Draw(viewMatrix, projectionMatrix); // [render:textured] multi-texture test cube
    g_Runtime.particleFx.Draw(viewMatrix, projectionMatrix); // [render:particles] After opaque objects, depth write off.

    // [render:bloom] All 3D drawing above this line, HUD below.
    if (cameraIdx == static_cast<int>(m_Cameras.size()) - 1)
    {
        g_Runtime.bloom.EndFrame();
        g_Runtime.hud.draw(g_Runtime.latestFrame, g_Runtime.presentedView);
    }
}
