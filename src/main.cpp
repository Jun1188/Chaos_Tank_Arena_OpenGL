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
    float midQuarterYaw{0.0f};
    float currentQuarterYaw{0.0f};
    float smoothedAirHeight{0.0f};
    float smoothedMotionSpread{0.0f};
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

    bool middleMouseHeld{false};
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

void computeAimQuarterViewTarget(
    const glm::vec3& anchorPos,
    const game::AimCameraContext& ctx,
    float camYaw,
    float smoothedAirHeight,
    float smoothedSpread,
    glm::vec3& outPos,
    glm::vec3& outLookAt)
{
    const glm::vec3 fwd{-std::sin(camYaw), 0.0f, -std::cos(camYaw)};
    const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3{0.0f, 1.0f, 0.0f}));

    const glm::vec3 toAim = ctx.aimPoint - anchorPos;
    const float aimDistXZ = std::clamp(glm::length(glm::vec2{toAim.x, toAim.z}), 4.0f, 24.0f);
    const float leadDist = std::clamp(aimDistXZ * 0.20f, 1.4f, 3.8f);

    const float pullback = 13.5f + smoothedAirHeight * 0.42f + smoothedSpread;
    const float camHeight = 10.6f + smoothedAirHeight * 0.32f + smoothedSpread * 0.35f;

    outPos = anchorPos - fwd * pullback + right * 1.6f + glm::vec3{0.0f, camHeight, 0.0f};
    outPos.y = std::max(outPos.y, 3.0f);

    const glm::vec3 subtleTankOffset = (ctx.playerPos - anchorPos) * 0.18f;
    const float baseFocusY = glm::mix(anchorPos.y, ctx.playerPos.y, 0.25f) + 0.90f;
    const float airAimWeight = std::clamp(smoothedAirHeight / 7.0f, 0.0f, 0.38f);
    const float lookY = glm::mix(baseFocusY, ctx.aimPoint.y, airAimWeight);

    outLookAt = glm::vec3{
        anchorPos.x + subtleTankOffset.x + fwd.x * leadDist,
        lookY,
        anchorPos.z + subtleTankOffset.z + fwd.z * leadDist};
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
                runtime.cameraKick = 1.8f;
            break;
        case shared::FXKind::Explosion:
        case shared::FXKind::HitTank:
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
    const bool debugDown = window && glfwGetKey(window, GLFW_KEY_F11) == GLFW_PRESS;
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
    const glm::vec2 toAimXZ{ctx.aimPoint.x - ctx.playerPos.x, ctx.aimPoint.z - ctx.playerPos.z};
    const float initYaw = (glm::length(toAimXZ) > 1e-3f) ? std::atan2(-toAimXZ.x, -toAimXZ.y) : 0.0f;
    g_Runtime.midQuarterYaw = initYaw;
    g_Runtime.currentQuarterYaw = initYaw;
    g_Runtime.smoothedAirHeight = 0.0f;
    g_Runtime.smoothedMotionSpread = 0.0f;
    g_Runtime.mainCamFovDeg = 45.0f;
    g_Runtime.cameraController.Reset(g_Runtime.mainCamFovDeg);
    g_Runtime.prevZoomActive = false;
    computeAimQuarterViewTarget(
        g_Runtime.quarterAnchorPos,
        ctx,
        g_Runtime.currentQuarterYaw,
        0.0f,
        0.0f,
        g_Runtime.mainCamPos,
        g_Runtime.mainCamLookAt);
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
    mouseActiveCamera = 0;
    glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    glfwSetInputMode(m_Window, GLFW_LOCK_KEY_MODS, GLFW_TRUE);

    double cx = 0.0;
    double cy = 0.0;
    glfwGetCursorPos(m_Window, &cx, &cy);
    m_MousePos = glm::vec2{static_cast<float>(cx), static_cast<float>(cy)};
    g_Runtime.input.onCursorPos(m_MousePos.x, m_MousePos.y);

    g_Runtime.previewRenderer.init();
    g_Runtime.hud.init();
    g_Runtime.particleFx.Init(); // [render:particles]
    render::MainLightShadow().Init(2048); // [render:shadow] 2048 depth map covering the whole arena.
    render::MainLightShadow().SetCoverage(glm::vec3{0.0f, 1.5f, 0.0f}, 54.0f);
    g_Runtime.dynamicLights.Init(); // [render:dynamiclight]
    g_Runtime.skybox.init(); // [render:skybox]
    g_Runtime.texturedDemo.Init(); // [render:textured]
    g_Runtime.bloom.Init(static_cast<int>(m_ScreenSize.x), static_cast<int>(m_ScreenSize.y)); // [render:bloom]
    g_Runtime.input.reset();
    g_Runtime.timeManager.reset();
    g_Runtime.scene.reset();
    resetArenaCamera(m_Cameras[0]);
    g_Runtime.latestFrame = g_Runtime.scene.buildFrame(0.0f);

    std::println(
        "[Controls] WASD: 4-Way Move | r: Align Hull Pose & Forward Basis | Shift+R / F5: Scene Reset | Shift: Boost | Hold RMB: Zoom+Slow -> LMB: Fire | Hold LMB >=1.2s: Charge Zoom | B: Explosion Jump | T / F1: Debug Boxes Toggle | F2: QA | F3: QA-12 | ESC: Quit");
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
    if (button == GLFW_MOUSE_BUTTON_MIDDLE)
    {
        g_Runtime.middleMouseHeld = (action != GLFW_RELEASE);
        if (!g_Runtime.middleMouseHeld && m_Window != nullptr)
            glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        return;
    }

    g_Runtime.input.onMouseButton(button, action);
}

void Application::OnCursorMoveEvent(float xPos, float yPos)
{
    if (!g_Runtime.middleMouseHeld && m_Window != nullptr &&
        glfwGetInputMode(m_Window, GLFW_CURSOR) != GLFW_CURSOR_NORMAL)
    {
        glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        double restoredX = 0.0;
        double restoredY = 0.0;
        glfwGetCursorPos(m_Window, &restoredX, &restoredY);
        m_MousePos = glm::vec2{static_cast<float>(restoredX), static_cast<float>(restoredY)};
        g_Runtime.input.onCursorPos(m_MousePos.x, m_MousePos.y);
        return;
    }

    if (!g_Runtime.middleMouseHeld)
        g_Runtime.input.onCursorPos(xPos, yPos);
}

void Application::Update()
{
    if (!g_Runtime.middleMouseHeld && m_Window != nullptr &&
        glfwGetInputMode(m_Window, GLFW_CURSOR) != GLFW_CURSOR_NORMAL)
    {
        glfwSetInputMode(m_Window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }

    const glm::vec2 rawMouseDelta = g_Runtime.input.consumeRawMouseDelta();

    g_Runtime.timeManager.beginFrame(deltaTime, g_Runtime.scene.timeScale());
    while (g_Runtime.timeManager.consumeStep())
    {
        const game::TickCommand cmd = g_Runtime.input.peekCommand();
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
            g_Runtime.particleFx.Reset(); // [render:particles]
            if (!m_Cameras.empty())
                resetArenaCamera(m_Cameras[0]);
            break;
        }
    }

    const float renderAlpha = g_Runtime.timeManager.alpha();
    const float clampedRawDt = std::clamp(deltaTime, 0.0f, 0.1f);

    // Quarter-view camera that smoothly orbits along the (Player -> World Aim / Enemy) sightline during WASD movement,
    // while filtering subtle recoil hops and accommodating airborne elevation.
    const game::AimCameraContext camCtx = g_Runtime.scene.cameraAimContext(renderAlpha);

    const glm::vec2 deltaXZ{
        camCtx.playerPos.x - g_Runtime.quarterAnchorPos.x,
        camCtx.playerPos.z - g_Runtime.quarterAnchorPos.z};
    const float distXZ = glm::length(deltaXZ);
    const float deadzoneT = std::clamp((distXZ - 1.1f) / 3.6f, 0.0f, 1.0f);
    const float smoothDeadzone = deadzoneT * deadzoneT * (3.0f - 2.0f * deadzoneT);
    const float outerLeashT = std::clamp((distXZ - 5.0f) / 3.2f, 0.0f, 1.0f);
    const float anchorHorizRate = glm::mix(0.65f, 2.75f, smoothDeadzone) + outerLeashT * 2.2f;
    const float anchorHorizBlend = 1.0f - std::exp(-anchorHorizRate * clampedRawDt);
    g_Runtime.quarterAnchorPos.x = glm::mix(g_Runtime.quarterAnchorPos.x, camCtx.playerPos.x, anchorHorizBlend);
    g_Runtime.quarterAnchorPos.z = glm::mix(g_Runtime.quarterAnchorPos.z, camCtx.playerPos.z, anchorHorizBlend);

    // Filter out compact ground-recoil hops (< 0.85m above floor) from vertical camera bounce while tracking high B/ramp jumps.
    const bool highAirborne = camCtx.airborne && (camCtx.heightAboveGround > 0.85f);
    const float rawDeltaY = camCtx.playerPos.y - g_Runtime.quarterAnchorPos.y;
    const float verticalTargetY = (!highAirborne && std::abs(rawDeltaY) < 0.85f)
        ? g_Runtime.quarterAnchorPos.y
        : (highAirborne ? (camCtx.playerPos.y * 0.62f) : camCtx.playerPos.y);
    const float anchorVertRate = highAirborne ? 1.65f : 2.15f;
    g_Runtime.quarterAnchorPos.y = glm::mix(
        g_Runtime.quarterAnchorPos.y,
        verticalTargetY,
        1.0f - std::exp(-anchorVertRate * clampedRawDt));

    const float targetAirH = highAirborne ? camCtx.heightAboveGround : 0.0f;
    const float airSmoothRate = (targetAirH > g_Runtime.smoothedAirHeight) ? 1.75f : 2.35f;
    g_Runtime.smoothedAirHeight = glm::mix(
        g_Runtime.smoothedAirHeight,
        targetAirH,
        1.0f - std::exp(-airSmoothRate * clampedRawDt));

    const float targetSpread = std::clamp((distXZ - 1.2f) * 0.45f, 0.0f, 2.2f);
    g_Runtime.smoothedMotionSpread = glm::mix(
        g_Runtime.smoothedMotionSpread,
        targetSpread,
        1.0f - std::exp(-1.90f * clampedRawDt));

    // Blend 78% live player XZ so WASD strafing (e.g. WA while aiming at enemy) immediately & progressively rotates the sightline.
    const glm::vec2 sightOriginXZ = glm::mix(
        glm::vec2{g_Runtime.quarterAnchorPos.x, g_Runtime.quarterAnchorPos.z},
        glm::vec2{camCtx.playerPos.x, camCtx.playerPos.z},
        0.78f);
    const glm::vec2 aimVecXZ{
        camCtx.aimPoint.x - sightOriginXZ.x,
        camCtx.aimPoint.z - sightOriginXZ.y};
    if (glm::length(aimVecXZ) > 1.5f)
    {
        const float rawAimYaw = std::atan2(-aimVecXZ.x, -aimVecXZ.y);
        const float diff = wrapAnglePiMain(rawAimYaw - g_Runtime.currentQuarterYaw);
        const bool activeOrbit = camCtx.hasTargetFocus || (camCtx.planarSpeed > 0.45f);
        const float microDeadzone = activeOrbit ? 0.0f : 0.06f;

        float yawDrive = 0.0f;
        if (std::abs(diff) <= microDeadzone)
        {
            yawDrive = diff * 0.25f;
        }
        else
        {
            const float excess = diff - std::copysign(microDeadzone, diff);
            yawDrive = std::copysign(microDeadzone * 0.25f, diff) + excess * (activeOrbit ? 0.94f : 0.80f);
        }

        const float desiredYaw = wrapAnglePiMain(g_Runtime.currentQuarterYaw + yawDrive);
        const float midRate = activeOrbit ? 2.15f : 1.25f;
        const float midDiff = wrapAnglePiMain(desiredYaw - g_Runtime.midQuarterYaw);
        g_Runtime.midQuarterYaw = wrapAnglePiMain(
            g_Runtime.midQuarterYaw + midDiff * (1.0f - std::exp(-midRate * clampedRawDt)));
    }

    const float finalRate = (camCtx.hasTargetFocus || camCtx.planarSpeed > 0.45f) ? 2.55f : 1.65f;
    const float finalYawDiff = wrapAnglePiMain(g_Runtime.midQuarterYaw - g_Runtime.currentQuarterYaw);
    g_Runtime.currentQuarterYaw = wrapAnglePiMain(
        g_Runtime.currentQuarterYaw + finalYawDiff * (1.0f - std::exp(-finalRate * clampedRawDt)));

    glm::vec3 targetMainPos{};
    glm::vec3 targetMainLookAt{};
    computeAimQuarterViewTarget(
        g_Runtime.quarterAnchorPos,
        camCtx,
        g_Runtime.currentQuarterYaw,
        g_Runtime.smoothedAirHeight,
        g_Runtime.smoothedMotionSpread,
        targetMainPos,
        targetMainLookAt);

    const float posBlend = 1.0f - std::exp(-2.65f * clampedRawDt);
    const float lookBlend = 1.0f - std::exp(-3.10f * clampedRawDt);
    g_Runtime.mainCamPos = glm::mix(g_Runtime.mainCamPos, targetMainPos, posBlend);
    g_Runtime.mainCamLookAt = glm::mix(g_Runtime.mainCamLookAt, targetMainLookAt, lookBlend);

    g_Runtime.scene.updateRealTime(
        clampedRawDt,
        renderAlpha,
        rawMouseDelta,
        g_Runtime.input.isRmbHeld(),
        g_Runtime.input.isLmbHeld(),
        g_Runtime.mainCamPos,
        g_Runtime.mainCamLookAt,
        g_Runtime.mainCamFovDeg);

    g_Runtime.latestFrame = g_Runtime.scene.buildFrame(renderAlpha);
    g_Runtime.latestFrame.cursorPos = g_Runtime.input.peekCommand().cursorPos;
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

    if (!m_Cameras.empty() && !g_Runtime.middleMouseHeld)
    {
        if (camReq.active)
        {
            m_Cameras[0].PlaceAt(camReq.position);
            m_Cameras[0].Zoom(camReq.fovDeg);
            m_Cameras[0].FocusAt(camReq.lookAt);
        }
        else
        {
            m_Cameras[0].PlaceAt(g_Runtime.mainCamPos);
            m_Cameras[0].Zoom(camReq.fovDeg);
            m_Cameras[0].FocusAt(g_Runtime.mainCamLookAt);
        }
    }

    const auto& ts = g_Runtime.latestFrame.trickshot;
    const std::string_view outcomeLabel =
        (g_Runtime.latestFrame.matchOutcome == shared::MatchOutcome::Victory) ? "VICTORY"
        : (g_Runtime.latestFrame.matchOutcome == shared::MatchOutcome::Defeat) ? "DEFEAT"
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
    g_Runtime.texturedDemo.Draw(viewMatrix, projectionMatrix); // [render:textured] multi-texture test cube
    g_Runtime.particleFx.Draw(viewMatrix, projectionMatrix); // [render:particles] After opaque objects, depth write off.

    // [render:bloom] All 3D drawing above this line, HUD below.
    if (cameraIdx == static_cast<int>(m_Cameras.size()) - 1)
    {
        g_Runtime.bloom.EndFrame();
        g_Runtime.hud.draw(g_Runtime.latestFrame, g_Runtime.presentedView);
    }
}
