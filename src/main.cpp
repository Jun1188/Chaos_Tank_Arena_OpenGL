#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <limits>
#include <print>
#include <random>
#include <unordered_map>
#include <string>
#include <string_view>
#include <vector>

#define CG_APPLICATION_CUSTOM_CALLBACK_KEY
#define CG_APPLICATION_CUSTOM_CALLBACK_MOUSE_BUTTON
#define CG_APPLICATION_CUSTOM_CALLBACK_CURSOR_POS
#include <Application.inl>

#include "game/ArenaScene.h"
#include "game/CameraMotion.h"
#include "game/GameHud.h"
#include "game/LiveLink.h"
#include "game/LiveTuning.h"
#include "game/TimeManager.h"
#include "render/ParticleFx.h" // [render:particles]
#include "render/DynamicLightPool.h" // [render:dynamiclight]
#include "render/Skybox.h" // [render:skybox]
#include "render/TexturedModelDemo.h" // [render:textured]
#include "render/Bloom.h" // [render:bloom]
#include "render/ShadowMap.h" // [render:shadow]
#include "render/CameraController.h" // [render:camera] eased zoom-lens blend
#include "render/Easing.h" // [render:easing] Sinc lens-kick envelope
#include "render/ScreenVignette.h" // [render:vignette]
#include "render/ScorchDecals.h" // [render:scorch]
#include "render/PropDebris.h" // [render:props]
#include "tmpBoxing/PreviewRenderer.h"
#include "tmpBoxing/AssetPath.h"
#include "game/SoundBank.h" // [game:audio] effects, engine loop and music on XAudio2
#include "game/AmbientDust.h" // [game:dust] slow-falling motes that make the dash slow visible
#include "game/DebugToolLauncher.h" // [game:debug] T opens the live editor

namespace
{
struct SmogCursor
{
    glm::vec3 lastPos{0.0f};
    float travelled{0.0f};
    int puffs{0};
    bool seen{false};
};

struct DeathSmogDebt
{
    float pending{0.0f};
    bool seen{false};
};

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
    render::ScreenVignette vignette{}; // [render:vignette]
    render::ScorchDecals scorch{}; // [render:scorch]
    render::PropDebris propDebris{}; // [render:props] Meshy debris chunks
    game::PreviewFrame latestFrame{};
    game::PresentedView presentedView{};
    std::unordered_map<std::uint32_t, SmogCursor> smogCursors{}; // [game:smog] per-projectile trail cursor
    std::unordered_map<std::uint32_t, DeathSmogDebt> deathSmogDebt{}; // [game:smog] per dying enemy
    game::SoundBank sound{}; // [game:audio]
    game::AmbientDust ambientDust{}; // [game:dust]
    bool userPaused{false}; // [game:pause] P key: simulation and effects stop, HUD shows PAUSED

    glm::vec3 quarterAnchorPos{0.0f, 0.0f, 10.0f};
    float aimYaw{0.0f};
    float aimPitch{-0.12f};
    float camYaw{0.0f};
    float camPitch{-0.12f};
    glm::vec2 pendingZoomDelta{0.0f};
    bool waitForMouseSample{true};
    bool mouseCaptured{false};
    float smoothedAirHeight{0.0f};
    float smoothedMotionSpread{0.0f};
    float cameraArmLength{-1.0f};
    glm::vec3 followVelocity{0.0f};
    glm::vec3 followEye{0.0f};
    glm::vec3 blendedAimEye{0.0f};
    glm::vec3 blendedAimDirection{0.0f, 0.0f, -1.0f};
    float cameraBlendPhase{};
    float cameraBlendVelocity{};
    float presentedFov{45.0f};
    float boostFov{0.0f}; // smoothed dash FOV widening (degrees)
    game::CameraShake cameraShake{};
    // [render:camera] Zoom lens blend 0 (wide) .. 1 (trickshot), eased with Easing::easeOutExpo.
    render::CameraController zoomLens{};
    bool zoomLensIn{false};
    // [render:easing] Lens kick: a decaying sinc bounce instead of a plain spring.
    float lensKickAmp{0.0f};
    float lensKickTime{10.0f};
    // [render:dynamiclight] Persistent warm light that follows the player during a comic knockback.
    render::LightHandle comicLight{};
    std::deque<shared::CameraPathSample> cameraPath{};
    float cameraPathTimer{};
    glm::vec3 mainCamPos{1.6f, 10.6f, 23.5f};
    glm::vec3 mainCamLookAt{0.0f, 0.9f, 6.2f};
    float mainCamFovDeg{45.0f};
    render::ParticleFx particleFx{}; // [render:particles]
    render::DynamicLightPool dynamicLights{}; // [render:dynamiclight]
    bool debugBurstHeld{};
    game::LiveLink liveLink{}; // live editor bridge (docs/editor/LIVE_PROTOCOL.md)
    bool livePaused{false};
    bool liveStepRequested{false};
    bool liveWireframe{false};
    bool liveParticles{true};
    std::string liveDebugView{"none"};
    int frameTicks{0};

    std::string lastWindowTitle{};
    float titleRefreshTimer{1.0f}; // seconds since the title was last rebuilt (starts due)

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
        vignette.Shutdown(); // [render:vignette]
        scorch.Shutdown(); // [render:scorch]
        sound.shutdown(); // [game:audio]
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

glm::vec3 orbitDirection(float yaw, float pitch)
{
    return {-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}

// Max offset of the player from the screen center in the wide follow view (radians).
constexpr float kFrameYaw = 0.40f;
constexpr float kFramePitch = 0.24f;

void updateManualCamera(float rawDt)
{
    auto& runtime = g_Runtime;
    const float alpha = runtime.scene.matchOutcome() == shared::MatchOutcome::Playing
        ? runtime.timeManager.alpha() : 1.0f;
    const game::AimCameraContext ctx = runtime.scene.cameraAimContext(alpha);
    const game::LiveTuning::Camera& tune = game::liveTuning().camera;
    const float angleBlend = 1.0f - std::exp(-tune.angleFollowRate * rawDt);
    const float yawStep = glm::radians(tune.yawRateDeg) * rawDt;
    const float pitchStep = glm::radians(tune.pitchRateDeg) * rawDt;
    runtime.camYaw = wrapAnglePiMain(runtime.camYaw + std::clamp(
        wrapAnglePiMain(runtime.aimYaw - runtime.camYaw) * angleBlend, -yawStep, yawStep));
    const float pitchTarget = std::clamp(runtime.aimPitch, -0.55f, 0.20f);
    runtime.camPitch += std::clamp((pitchTarget - runtime.camPitch) * angleBlend, -pitchStep, pitchStep);
    const glm::vec3 orbit = orbitDirection(runtime.camYaw, runtime.camPitch);
    const glm::vec3 forward = glm::normalize(glm::vec3{orbit.x, 0.0f, orbit.z});
    const glm::vec3 right = glm::cross(forward, glm::vec3{0.0f, 1.0f, 0.0f});
    const bool recoilHop = runtime.scene.player().isInRecoilHop();
    const float height = ctx.airborne && !recoilHop ? std::max(0.0f, ctx.heightAboveGround - 0.85f) : 0.0f;
    const float blend = 1.0f - std::exp(-tune.airBlendRate * rawDt);
    runtime.smoothedAirHeight = glm::mix(runtime.smoothedAirHeight, height, blend);
    const float hopSuppression = recoilHop ? ctx.heightAboveGround * 0.85f : 0.0f;
    const glm::vec3 anchor = ctx.playerPos - glm::vec3{0.0f, runtime.smoothedAirHeight * 0.38f + hopSuppression, 0.0f};
    // Knockback launches move the hull far faster than driving: tighten the rig so it never falls behind.
    const bool launched = runtime.scene.player().isComicLaunched();
    game::stepFollowSpline(runtime.quarterAnchorPos, runtime.followVelocity, anchor, rawDt,
        launched ? 0.20f : 0.30f, launched ? 1.1f : 2.2f);
    runtime.smoothedMotionSpread = glm::mix(
        runtime.smoothedMotionSpread, std::clamp(ctx.planarSpeed / 12.0f, 0.0f, 1.0f), blend);

    const float radius = tune.radius + tune.radiusSpread * runtime.smoothedMotionSpread;
    glm::vec3 pivot = runtime.quarterAnchorPos + forward * 2.0f + glm::vec3{0.0f, tune.pivotHeight, 0.0f};
    // eyeY = pivotY - radius*sin(pitch); at -0.55 and radius 13 the rise is 6.80.
    pivot.y = std::min(pivot.y, tune.maxEyeHeight + radius * orbit.y);
    runtime.followEye = runtime.scene.boundFollowEye(pivot - orbit * radius + right * tune.sideOffset, ctx.playerPos);
    runtime.followEye.y = std::max(runtime.followEye.y, 1.25f);
    const glm::vec3 visualAnchor = ctx.playerPos + glm::vec3{0.0f, 2.05f, 0.0f};
    float probeArm = runtime.cameraArmLength;
    runtime.mainCamPos = runtime.scene.fitCamera(visualAnchor, runtime.followEye, probeArm, 0.0f);
    // The mouse steers the view, but the player always stays framed (no staring at the outer walls).
    const glm::vec3 aim = game::keepSubjectInFrame(runtime.mainCamPos,
        orbitDirection(runtime.aimYaw, runtime.aimPitch), visualAnchor, kFrameYaw, kFramePitch);
    // Do not bank hidden pitch beyond the frame limit, so reversing the mouse responds at once.
    const float framedPitchLimit = std::asin(std::clamp(aim.y, -1.0f, 1.0f)) + 0.02f;
    runtime.aimPitch = std::max(-0.72f, std::min(runtime.aimPitch, framedPitchLimit));
    runtime.mainCamLookAt = runtime.scene.constrainCameraLook(
        runtime.mainCamPos, runtime.mainCamPos + aim * 22.0f, visualAnchor);
}

// Shake budget: only moments that change the player's situation shake the view (getting hit,
// a nearby blast, an explosion jump, a hard landing). Routine actions such as firing get a lens
// kick at most, so the frame stays steady while driving and shooting.
// Positional shake stays on game::CameraShake; the lens kick uses a Sinc envelope (render/Easing.h).
void kickCamera(RuntimeState& runtime, float amount, float lensKick)
{
    runtime.cameraShake.impulse(amount, 0.0f);
    if (lensKick <= 0.0f)
        return;
    const float remaining = runtime.lensKickAmp * std::exp(-6.0f * runtime.lensKickTime);
    runtime.lensKickAmp = std::max(remaining, lensKick);
    runtime.lensKickTime = 0.0f;
}

float lensKickDegrees(const RuntimeState& runtime)
{
    // Sinc(freq 6, decay 5): full kick at t=0, then a small opposite bounce that settles in ~0.6 s.
    constexpr Sinc kLensBounce{6.0f, 5.0f};
    if (runtime.lensKickTime > 0.9f)
        return 0.0f;
    return runtime.lensKickAmp * Easing::Evaluate(kLensBounce, runtime.lensKickTime);
}

float blastShakeFor(const glm::vec3& blast, const glm::vec3& player)
{
    constexpr float kReach = 11.0f;
    const float distance = glm::distance(blast, player);
    if (distance >= kReach)
        return 0.0f;
    const float falloff = 1.0f - distance / kReach;
    return 0.55f * falloff * falloff;
}

// [render:scorch] Floor/ramp point under p and its surface normal (slope from finite differences).
void probeGround(const glm::vec3& p, glm::vec3& point, glm::vec3& normal)
{
    const auto& scene = g_Runtime.scene;
    constexpr float kStep = 0.35f;
    const float dx = scene.groundHeightAt(p + glm::vec3{kStep, 0.0f, 0.0f}) - scene.groundHeightAt(p - glm::vec3{kStep, 0.0f, 0.0f});
    const float dz = scene.groundHeightAt(p + glm::vec3{0.0f, 0.0f, kStep}) - scene.groundHeightAt(p - glm::vec3{0.0f, 0.0f, kStep});
    point = {p.x, scene.groundHeightAt(p), p.z};
    normal = glm::normalize(glm::vec3{-dx / (2.0f * kStep), 1.0f, -dz / (2.0f * kStep)});
    if (normal.y < 0.7f) // Probe straddled a ramp edge: fall back to flat.
        normal = {0.0f, 1.0f, 0.0f};
}

// [render:scorch] Burn mark on the ground below a blast. Weaker and smaller the higher the blast was.
void spawnGroundScorch(const glm::vec3& blastPos, float radius, float strength, float maxHeight)
{
    glm::vec3 point{};
    glm::vec3 normal{};
    probeGround(blastPos, point, normal);
    const float height = blastPos.y - point.y;
    if (height < -0.5f || height > maxHeight)
        return;
    const float falloff = 1.0f - 0.6f * std::clamp(height / maxHeight, 0.0f, 1.0f);
    g_Runtime.scorch.Spawn(point, normal, radius * falloff, strength * falloff);
}

// [game:smog] Fog-particle smoke trails (after FerrialDrive's missile smoke: a continuous band from
// trail points that widens ~age^0.62, fades ~(1-age)^1.45, drifts up and fades in behind the nozzle).
// Here the band is dense distance-spaced Smoke/Dust sprite puffs from render's procedural sprite array.
struct SmogStyle
{
    float spacing;      // metres between puffs along the path
    glm::vec3 color;
    float alpha;
    float sizeStart;
    float sizeEnd;
    float lifeLo;
    float lifeHi;
    float hazeEvery;    // every Nth puff also leaves a wide faint haze (0 = never)
};

SmogStyle smogStyleFor(const game::ShellTrailView& shell)
{
    switch (shell.kind)
    {
    case game::ProjectileKind::Missile:
        return {0.45f, {0.94f, 0.93f, 0.91f}, 0.55f, 0.30f, 2.2f, 1.3f, 1.8f, 3.0f};
    case game::ProjectileKind::MegaShell:
        return {0.35f, {0.66f, 0.75f, 0.98f}, 0.55f, 0.45f, 2.8f, 1.2f, 1.7f, 2.0f};
    case game::ProjectileKind::Shell:
    default:
        return shell.fromPlayer
            ? SmogStyle{0.55f, {0.92f, 0.91f, 0.88f}, 0.42f, 0.22f, 1.5f, 0.8f, 1.2f, 0.0f}
            : SmogStyle{0.55f, {0.50f, 0.46f, 0.44f}, 0.48f, 0.22f, 1.6f, 0.8f, 1.2f, 0.0f};
    }
}

void emitSmogTrails(RuntimeState& runtime)
{
    auto& particles = runtime.particleFx.System();
    static std::minstd_rand rng{0xC0FFEEu};
    const auto rand01 = [] { return std::uniform_real_distribution<float>{0.0f, 1.0f}(rng); };
    constexpr int kMaxPuffsPerFrame = 24;

    for (auto& [serial, cursor] : runtime.smogCursors)
        cursor.seen = false;
    for (const game::ShellTrailView& shell : runtime.latestFrame.shellTrails)
    {
        // Head glow (replaces render's EmitShellTrails head billboard).
        const bool missile = shell.kind == game::ProjectileKind::Missile;
        const bool mega = shell.kind == game::ProjectileKind::MegaShell;
        particles.AddBillboard(shell.position, mega ? 1.1f : (missile ? 0.75f : 0.55f),
            mega ? glm::vec4{0.45f, 0.65f, 1.0f, 1.0f} : glm::vec4{1.0f, 0.75f, 0.35f, 1.0f});

        auto [it, inserted] = runtime.smogCursors.try_emplace(shell.serial);
        SmogCursor& cursor = it->second;
        cursor.seen = true;
        if (inserted)
        {
            cursor.lastPos = shell.position;
            continue;
        }
        const SmogStyle style = smogStyleFor(shell);
        const glm::vec3 delta = shell.position - cursor.lastPos;
        const float length = glm::length(delta);
        if (length < style.spacing)
            continue;
        const glm::vec3 dir = delta / length;
        const int count = std::min(static_cast<int>(length / style.spacing), kMaxPuffsPerFrame);
        for (int i = 1; i <= count; ++i)
        {
            const glm::vec3 at = cursor.lastPos + dir * (style.spacing * static_cast<float>(i));
            cursor.travelled += style.spacing;
            ++cursor.puffs;
            // Fade in over the first metres behind the muzzle, like FerrialDrive's smoothstep(0, 48px).
            const float fadeIn = glm::smoothstep(0.0f, 3.0f, cursor.travelled);
            render::Particle p{};
            p.position = at + glm::vec3{rand01() - 0.5f, rand01() - 0.5f, rand01() - 0.5f} * 0.12f;
            p.velocity = -dir * 0.6f + glm::vec3{rand01() - 0.5f, 0.2f + 0.3f * rand01(), rand01() - 0.5f} * 0.5f;
            p.colorStart = {style.color, style.alpha * fadeIn};
            p.colorEnd = {style.color * 0.8f, 0.0f};
            p.sizeStart = style.sizeStart;
            p.sizeEnd = style.sizeEnd * (0.85f + 0.3f * rand01());
            p.maxLife = style.lifeLo + (style.lifeHi - style.lifeLo) * rand01();
            p.gravity = -0.45f; // drifts up as it ages
            p.drag = 1.6f;
            p.rotation = rand01() * 6.2831853f;
            p.rotationSpeed = (rand01() - 0.5f) * 0.8f;
            p.blend = render::ParticleBlend::Alpha;
            p.shape = render::ParticleShape::Smoke;
            particles.Emit(p);
            if (style.hazeEvery > 0.0f && cursor.puffs % static_cast<int>(style.hazeEvery) == 0)
            {
                render::Particle haze = p;
                haze.colorStart.a *= 0.35f;
                haze.sizeStart = style.sizeEnd * 0.6f;
                haze.sizeEnd = style.sizeEnd * 1.6f;
                haze.maxLife *= 1.4f;
                haze.shape = render::ParticleShape::Dust;
                particles.Emit(haze);
            }
            if (missile && (cursor.puffs & 1) == 0)
            {
                // Short exhaust flame right behind the missile.
                render::Particle flame{};
                flame.position = shell.position - dir * 0.35f;
                flame.velocity = -dir * 3.0f;
                flame.colorStart = {1.0f, 0.72f, 0.30f, 0.9f};
                flame.colorEnd = {1.0f, 0.25f, 0.05f, 0.0f};
                flame.sizeStart = 0.55f;
                flame.sizeEnd = 0.15f;
                flame.maxLife = 0.12f;
                flame.blend = render::ParticleBlend::Additive;
                flame.shape = render::ParticleShape::Fire;
                particles.Emit(flame);
            }
        }
        cursor.lastPos += dir * (style.spacing * static_cast<float>(count));
        if (count == kMaxPuffsPerFrame)
            cursor.lastPos = shell.position; // a long hitch: skip ahead instead of back-filling
    }
    std::erase_if(runtime.smogCursors, [](const auto& entry) { return !entry.second.seen; });
}

// [game:smog] Dying enemy: a thick column of smoke that peaks while the wreck is still drawn and
// thins out after it is hidden, so the tank never pops out of view.
void emitDeathSmog(RuntimeState& runtime, float frameDt)
{
    auto& particles = runtime.particleFx.System();
    static std::minstd_rand rng{0xD3A7u};
    const auto rand01 = [] { return std::uniform_real_distribution<float>{0.0f, 1.0f}(rng); };
    constexpr float kSmogSeconds = 2.4f;
    for (auto& [id, debt] : runtime.deathSmogDebt)
        debt.seen = false;
    for (const auto& smog : runtime.latestFrame.deathSmogs)
    {
        auto& debt = runtime.deathSmogDebt[smog.id];
        debt.seen = true;
        const float rate = smog.age < 0.3f ? 150.0f : 55.0f * std::max(0.0f, 1.0f - smog.age / kSmogSeconds);
        debt.pending += rate * frameDt;
        int count = std::min(static_cast<int>(debt.pending), 14);
        debt.pending -= static_cast<float>(count);
        for (int i = 0; i < count; ++i)
        {
            const float a = rand01() * 6.2831853f;
            const float r = 1.6f * std::sqrt(rand01());
            const glm::vec3 out{std::cos(a), 0.0f, std::sin(a)};
            render::Particle p{};
            p.position = smog.position + out * r + glm::vec3{0.0f, 0.2f + 1.6f * rand01(), 0.0f};
            p.velocity = out * (0.4f + 0.8f * rand01()) + glm::vec3{0.0f, 0.9f + 1.4f * rand01(), 0.0f};
            const float gray = 0.30f + 0.18f * rand01();
            p.colorStart = {gray, gray, gray * 1.03f, 0.78f};
            p.colorEnd = {gray * 0.8f, gray * 0.8f, gray * 0.8f, 0.0f};
            p.sizeStart = 1.1f + 0.6f * rand01();
            p.sizeEnd = 4.2f + 1.4f * rand01();
            p.maxLife = 2.2f + 1.0f * rand01();
            p.gravity = -0.5f;
            p.drag = 1.2f;
            p.rotation = rand01() * 6.2831853f;
            p.rotationSpeed = (rand01() - 0.5f) * 0.6f;
            p.blend = render::ParticleBlend::Alpha;
            p.shape = (i % 3 == 0) ? render::ParticleShape::Dust : render::ParticleShape::Smoke;
            particles.Emit(p);
        }
    }
    std::erase_if(runtime.deathSmogDebt, [](const auto& entry) { return !entry.second.seen; });
}

// Fixed ticks own burst creation. Drawing another camera only reads the resulting pools.
void updateFrameEffects(float rawDt)
{
    auto& runtime = g_Runtime;
    auto& particles = runtime.particleFx.System();
    const float fxDt = runtime.userPaused ? 0.0f : rawDt; // [game:pause]
    const float scaledDt = fxDt * runtime.latestFrame.trickshot.timeScale;
    runtime.particleFx.Update(scaledDt);
    runtime.scorch.Update(scaledDt); // [render:scorch]
    runtime.propDebris.Update(scaledDt, [&scene = runtime.scene](const glm::vec3& p) { return scene.groundHeightAt(p); }); // [render:props]
    runtime.cameraShake.advance(fxDt);
    runtime.lensKickTime += fxDt;
    // [game:audio] Trickshot slow also slows the sound (pitch), the music dips slightly.
    runtime.sound.setTimeScale(runtime.latestFrame.trickshot.timeScale);
    // [game:audio] Sound cues from the fixed ticks, heard from the player's position.
    for (const game::SoundCue& soundCue : runtime.scene.consumeSoundCues())
        runtime.sound.play(soundCue, runtime.latestFrame.playerPos);
    for (const auto& event : runtime.scene.consumeEffects())
    {
        render::FxKind kind = render::FxKind::ImpactSpark;
        switch (event.kind)
        {
        case shared::FXKind::Fired:
        {
            kind = render::FxKind::MuzzleFlash;
            runtime.dynamicLights.SpawnMuzzleFlash(event.position);
            if (event.sourceId == runtime.scene.player().id())
                kickCamera(runtime, 0.0f, 0.35f); // lens kick only: firing is routine
            // [render:debris] Muzzle blast kicks up dust when the barrel is close to the ground.
            constexpr float kMuzzleDustHeight = 2.4f;
            glm::vec3 ground{};
            glm::vec3 groundNormal{};
            probeGround(event.position, ground, groundNormal);
            const float muzzleHeight = event.position.y - ground.y;
            if (muzzleHeight >= 0.0f && muzzleHeight < kMuzzleDustHeight)
                particles.EmitBurst({render::FxKind::MuzzleDust, ground, event.direction,
                    event.scale * (1.0f - 0.5f * muzzleHeight / kMuzzleDustHeight)});
            break;
        }
        case shared::FXKind::Takeoff:
            kickCamera(runtime, 0.22f * event.scale, 0.30f);
            if (event.sourceId == runtime.scene.player().id())
                runtime.previewRenderer.notifyPlayerTakeoff(); // [render:jumpblur]
            spawnGroundScorch(event.position, 1.4f * event.scale, 0.8f, 3.0f); // [render:scorch]
            [[fallthrough]];
        case shared::FXKind::HitTank:
            if (event.kind == shared::FXKind::HitTank && event.targetId == runtime.scene.player().id())
                kickCamera(runtime, 0.60f, 0.55f); // the big one: the player got hit
            if (event.kind == shared::FXKind::HitTank)
            {
                particles.EmitBurst({render::FxKind::MetalShards, event.position, event.direction, event.scale}); // [render:debris]
                runtime.propDebris.Spawn({.mesh = render::PropMesh::DebrisMetal, .origin = event.position,
                    .direction = event.direction, .count = 2, .sizeMin = 0.12f, .sizeMax = 0.22f,
                    .speedMin = 3.0f, .speedMax = 6.0f, .spread = 0.7f}); // [render:props]
                spawnGroundScorch(event.position, 1.1f * event.scale, 0.7f, 1.8f); // [render:scorch]
            }
            [[fallthrough]];
        case shared::FXKind::Explosion:
            if (event.kind == shared::FXKind::Explosion)
                kickCamera(runtime, blastShakeFor(event.position, runtime.latestFrame.playerPos), 0.0f);
            kind = render::FxKind::Explosion;
            runtime.dynamicLights.SpawnExplosion(event.position);
            break;
        case shared::FXKind::DrumExplosion:
        {
            kind = render::FxKind::DrumExplosion;
            runtime.dynamicLights.SpawnDrumExplosion(event.position);
            spawnGroundScorch(event.position, 2.6f * event.scale, 1.0f, 3.0f); // [render:scorch]
            // Barrel planks/plates come from the game (ArenaScene::explodeDrum debris), not render::PropDebris.
            // Shake fades out with distance from the player (none beyond 25 m).
            const float distance = glm::distance(event.position, runtime.latestFrame.playerPos);
            const float falloff = glm::clamp(1.0f - distance / 25.0f, 0.0f, 1.0f);
            if (falloff > 0.0f)
                kickCamera(runtime, 0.5f * falloff, 0.0f);
            break;
        }
        case shared::FXKind::Landing:
            kind = render::FxKind::Dust;
            // Landing events are only emitted for hard slams (descent > 7.5 m/s).
            if (event.sourceId == runtime.scene.player().id())
                kickCamera(runtime, 0.25f, 0.20f);
            break;
        case shared::FXKind::Impact:
            // [render:debris] Chunks off the hit surface. [render:scorch] Burn mark only on static
            // world surfaces (walls, floor, ramps); movable props would leave a floating decal.
            particles.EmitBurst({render::FxKind::ImpactDebris, event.position, event.direction, event.scale});
            if (event.targetId == game::kInvalidEntityId)
            {
                runtime.scorch.Spawn(event.position, event.direction, 0.95f * event.scale, 1.0f);
                // [render:props] Concrete chips off static walls, floor and ramps.
                runtime.propDebris.Spawn({.mesh = render::PropMesh::DebrisConcrete, .origin = event.position,
                    .direction = event.direction, .count = 3, .sizeMin = 0.10f * event.scale, .sizeMax = 0.22f * event.scale,
                    .speedMin = 3.0f, .speedMax = 6.5f, .spread = 0.75f});
            }
            break;
        }
        particles.EmitBurst({kind, event.position, event.direction, event.scale});
    }
    // [game:smog] Per-kind fog smoke trails replace render's timed shell smoke (same particle pool).
    emitSmogTrails(runtime);
    emitDeathSmog(runtime, scaledDt);
    // [game:dust] Motes fall in world time (dash slow x trickshot slow): slowed, they hang in the air,
    // and they read stronger the slower the world runs.
    {
        const game::PreviewFrame& frame = runtime.latestFrame;
        const float worldScale = std::clamp(frame.trickshot.timeScale * frame.worldTimeScale, 0.0f, 1.0f);
        runtime.ambientDust.update(fxDt * worldScale, frame.playerPos);
        const float slow = 1.0f - worldScale;
        const glm::vec4 moteColor{0.95f, 0.88f, 0.74f, 0.20f + 0.40f * slow};
        for (const game::AmbientDust::Mote& mote : runtime.ambientDust.motes())
            particles.AddBillboard(mote.position, mote.size * (1.0f + 0.7f * slow), moteColor, render::ParticleBlend::Alpha);
    }
    // [game:audio] Engine loop follows the player's speed and throttle.
    runtime.sound.updateEngine(runtime.latestFrame.playerSpeedRatio, runtime.latestFrame.playerThrottle,
        !runtime.userPaused && runtime.latestFrame.matchOutcome == shared::MatchOutcome::Playing
            && runtime.latestFrame.playerHp > 0, rawDt);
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
    g_Runtime.followVelocity = glm::vec3{0.0f};
    g_Runtime.cameraBlendPhase = g_Runtime.cameraBlendVelocity = 0.0f;
    g_Runtime.cameraShake = {};
    g_Runtime.lensKickAmp = 0.0f;
    g_Runtime.lensKickTime = 10.0f;
    g_Runtime.zoomLens.ZoomSpeed(2.6f);
    g_Runtime.zoomLens.Reset(0.0f);
    g_Runtime.zoomLensIn = false;
    g_Runtime.cameraPath.clear();
    g_Runtime.cameraPathTimer = 0.0f;
    g_Runtime.aimPitch = -0.12f;
    g_Runtime.camYaw = g_Runtime.aimYaw;
    g_Runtime.camPitch = g_Runtime.aimPitch;
    g_Runtime.pendingZoomDelta = glm::vec2{0.0f};
    g_Runtime.waitForMouseSample = true;
    g_Runtime.smoothedAirHeight = 0.0f;
    g_Runtime.smoothedMotionSpread = 0.0f;
    g_Runtime.mainCamFovDeg = 45.0f;
    g_Runtime.presentedFov = g_Runtime.mainCamFovDeg;
    g_Runtime.boostFov = 0.0f;
    cam.RefWorldUp({0.0f, 1.0f, 0.0f});
    updateManualCamera(0.0f);
    cam.PlaceAt(g_Runtime.mainCamPos);
    cam.Zoom(g_Runtime.mainCamFovDeg);
    cam.FocusAt(g_Runtime.mainCamLookAt);
}

void presentArenaCamera(Camera& camera, float renderAlpha, float dt)
{
    auto& runtime = g_Runtime;
    auto& frame = runtime.latestFrame;
    const glm::vec3 playerAnchor = runtime.scene.playerInterpolatedPosition(renderAlpha)
        + glm::vec3{0.0f, 2.05f, 0.0f};
    const auto state = frame.trickshot.state;
    const bool zoomRequested = state == game::TrickshotState::TransitionIn || state == game::TrickshotState::AimReady;
    game::stepCameraSpring(runtime.cameraBlendPhase, runtime.cameraBlendVelocity,
        zoomRequested ? 1.0f : 0.0f, 21.0f, dt);

    constexpr game::CameraSpline<game::OrbitCameraPath> zoomSpline{game::easeCameraTime, game::orbitCameraPath};
    const glm::vec3 followPivot = runtime.quarterAnchorPos + glm::vec3{0.0f, 2.05f, 0.0f};
    constexpr game::CameraSpline<game::CubicCameraPath> pivotSpline{game::easeCameraTime, game::cubicCameraPath};
    const glm::vec3 pivotGoal = glm::mix(followPivot, playerAnchor, 0.55f);
    game::CameraPose pose{};
    pose.pivot = pivotSpline.sample({followPivot, followPivot, pivotGoal, pivotGoal},
        runtime.cameraBlendPhase).value;

    const auto& request = frame.cameraRequest;
    const auto zoom = zoomSpline.sample({pose.pivot, runtime.followEye, request.position}, runtime.cameraBlendPhase);
    frame.zoomAlphaFade = zoom.weight;
    const glm::vec3 safeEye = runtime.scene.fitCamera(playerAnchor, zoom.value, runtime.cameraArmLength, dt,
        1.0f - zoom.weight);
    const glm::vec3 wideDir = game::keepSubjectInFrame(safeEye,
        orbitDirection(runtime.aimYaw, runtime.aimPitch), playerAnchor, kFrameYaw, kFramePitch);
    const glm::vec3 wideLook = runtime.scene.constrainCameraLook(safeEye, safeEye + wideDir * 22.0f, playerAnchor);
    const glm::vec3 tightLook = runtime.scene.constrainCameraLook(safeEye, request.lookAt, playerAnchor);
    const glm::quat wideRotation = game::cameraOrientation(safeEye, wideLook);
    const glm::quat tightRotation = game::cameraOrientation(safeEye, tightLook);
    constexpr game::CameraSpline<game::OrientationCameraPath, glm::quat> gazeSpline{
        game::linearCameraTime, game::orientationCameraPath};
    const glm::quat baseRotation = gazeSpline.sample({wideRotation, tightRotation}, zoom.weight).value;
    runtime.blendedAimEye = safeEye;
    runtime.blendedAimDirection = baseRotation * glm::vec3{0.0f, 0.0f, -1.0f};

    // Impulses are view-space offsets. They never feed the follow pivot or game aim.
    const glm::vec2 shake = runtime.cameraShake.sample();
    // Shake fires only at key moments, so each one may read clearly (low-frequency, quick decay).
    const glm::quat angularShake = glm::angleAxis(0.0085f * shake.x, glm::vec3{0, 1, 0})
        * glm::angleAxis(0.0095f * shake.y, glm::vec3{1, 0, 0}); // no roll: the horizon stays level
    pose.rotation = glm::normalize(baseRotation * angularShake);
    pose.position = safeEye;
    if (glm::dot(shake, shake) > 1e-6f)
    {
        const glm::vec3 offset = baseRotation * glm::vec3{0.07f * shake.x, 0.08f * shake.y, 0.0f};
        float shakeArm = -1.0f;
        pose.position = runtime.scene.fitCamera(safeEye, safeEye + offset, shakeArm, 0.0f);
    }

    const float zoomFov = runtime.scene.trickshot().config().subFovDeg;
    // Dash speed reads through a smooth lens widening rather than extra shake.
    // Dash acceleration (charge build-up, Shift+Space shove) widens it further and adds a low rumble.
    const float accelFeel = std::clamp(frame.playerAccelBlur, 0.0f, 1.0f);
    const float boostFovTarget = 8.0f * std::clamp(frame.boostRatio, 0.0f, 1.0f)
        * std::clamp(runtime.smoothedMotionSpread * 1.4f, 0.0f, 1.0f) + 9.0f * accelFeel;
    if (accelFeel > 0.05f)
        runtime.cameraShake.impulse(2.0f * accelFeel * dt, 0.0f);
    runtime.boostFov = glm::mix(runtime.boostFov, boostFovTarget, 1.0f - std::exp(-(boostFovTarget > runtime.boostFov ? 6.0f : 3.0f) * dt));
    // [render:camera] The lens narrows with easeOutExpo (fast in, soft stop) while the eye follows the spline.
    if (zoomRequested != runtime.zoomLensIn)
    {
        runtime.zoomLensIn = zoomRequested;
        runtime.zoomLens.ZoomFrom(runtime.zoomLens.CurrentFov());
        runtime.zoomLens.ZoomTo(zoomRequested ? 1.0f : 0.0f);
    }
    game::CameraRequest lensScratch{};
    runtime.zoomLens.Update(lensScratch, dt);
    const float lensBlend = std::clamp(runtime.zoomLens.CurrentFov(), 0.0f, 1.0f);
    runtime.presentedFov = glm::mix(runtime.mainCamFovDeg + runtime.boostFov, zoomFov, lensBlend)
        + lensKickDegrees(runtime);
    // [render:skybox] Dim the sky while zoomed so the target reads against it.
    runtime.skybox.setIntensity(glm::mix(1.0f, 0.72f, lensBlend));
    camera.PlaceAt(pose.position);
    camera.RefWorldUp(pose.up());
    camera.FocusAt(pose.position + pose.forward());
    camera.Zoom(runtime.presentedFov);

    if (frame.debugOverlay)
    {
        runtime.cameraPathTimer += dt;
        if (runtime.cameraPath.empty() || runtime.cameraPathTimer >= 1.0f / 30.0f)
        {
            runtime.cameraPathTimer = 0.0f;
            runtime.cameraPath.push_back({zoom.value, safeEye, pose.position, pose.pivot, pose.forward()});
            if (runtime.cameraPath.size() > 72)
                runtime.cameraPath.pop_front();
        }
        frame.cameraPath.assign(runtime.cameraPath.begin(), runtime.cameraPath.end());
    }
    else
    {
        runtime.cameraPath.clear();
        runtime.cameraPathTimer = 0.0f;
    }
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
    g_Runtime.previewRenderer.setPropDebris(&g_Runtime.propDebris); // [render:props]
    g_Runtime.hud.init();
    g_Runtime.particleFx.Init(); // [render:particles]
    render::MainLightShadow().Init(2048); // [render:shadow] 2048 depth map covering the whole arena.

    g_Runtime.dynamicLights.Init(); // [render:dynamiclight]
    g_Runtime.skybox.init(); // [render:skybox]
    g_Runtime.texturedDemo.Init(); // [render:textured]
    g_Runtime.bloom.Init(static_cast<int>(m_ScreenSize.x), static_cast<int>(m_ScreenSize.y)); // [render:bloom]
    g_Runtime.vignette.Init(); // [render:vignette]
    g_Runtime.scorch.Init(); // [render:scorch]
    g_Runtime.sound.init([](std::string_view path) { return tmpBoxing::resolveRepoPath(path); }); // [game:audio]
    g_Runtime.input.reset();
    g_Runtime.timeManager.reset();
    g_Runtime.scene.reset(shared::MatchOutcome::Title);
    const glm::vec2 mapExtent = g_Runtime.scene.mapHalfExtents();
    render::MainLightShadow().SetCoverage({0.0f, 1.5f, 0.0f}, std::max(mapExtent.x, mapExtent.y) + 6.0f);
    // [render:shadow] One sun for shadows and diffuse: tank.fs / floor.fs read u_ShadowLightDir,
    // so changing this direction moves both the lit sides and the shadows together.
    render::MainLightShadow().SetLightDirection({-0.5f, 1.0f, 0.7f});
    resetArenaCamera(m_Cameras[0]);
    g_Runtime.latestFrame = g_Runtime.scene.buildFrame(0.0f);

    std::println(
        "[Controls] Enter: Start/Retry | Mouse: Camera & Aim | WASD: Aim-Relative Move | r: Align Hull | Shift+R / F5: Scene Reset | Shift: Boost | Hold RMB: Zoom+Slow -> LMB: Fire | Hold LMB >=1.2s: Charge Zoom | Space: Explosion Jump | Shift+Space: Enhanced Jump | P: Pause | T: Debug Boxes + Live Editor | F1: Debug Boxes Toggle | F2: QA | F3: QA-12 | ESC: Quit");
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

    // [game:pause] P pauses or resumes a running match; the cursor is freed while paused.
    if (key == GLFW_KEY_P && action == GLFW_PRESS)
    {
        if (g_Runtime.scene.matchOutcome() == shared::MatchOutcome::Playing)
        {
            g_Runtime.userPaused = !g_Runtime.userPaused;
            g_Runtime.input.reset();
            g_Runtime.pendingZoomDelta = glm::vec2{0.0f};
            g_Runtime.waitForMouseSample = true;
            glfwSetInputMode(m_Window, GLFW_CURSOR, g_Runtime.userPaused ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
            std::println("[game] {}", g_Runtime.userPaused ? "paused" : "resumed");
        }
        return;
    }
    if (g_Runtime.userPaused)
        return; // no game input while paused (ESC and the render toggles above still work)

    // [game:debug] T also opens the live editor when the debug boxes are being turned on.
    if (key == GLFW_KEY_T && action == GLFW_PRESS && !g_Runtime.latestFrame.debugOverlay)
        game::launchLiveEditor(tmpBoxing::resolveRepoPath("ChaosTankArena.vcxproj").parent_path());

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

// Live editor bridge: applies editor commands and publishes telemetry 4 times per second.
void serviceLiveEditor(float frameMs)
{
    auto& runtime = g_Runtime;
    const float sceneScale = runtime.scene.timeScale() * game::liveTuning().sim.editorTimeScale;
    runtime.liveLink.recordFrame(frameMs, runtime.frameTicks, runtime.livePaused ? 0.0f : sceneScale);
    const double now = glfwGetTime();
    if (!runtime.liveLink.poll(now))
        return;

    for (const game::json::Value& c : runtime.liveLink.takeCommands())
    {
        const std::string op = c.str("op");
        if (op == "pause")
            runtime.livePaused = true;
        else if (op == "resume")
            runtime.livePaused = false;
        else if (op == "step")
        {
            runtime.livePaused = true;
            runtime.liveStepRequested = true;
        }
        else if (op == "set_time_scale")
            game::liveTuning().sim.editorTimeScale = std::clamp(static_cast<float>(c.num("value", 1.0)), 0.05f, 2.0f);
        else if (op == "set_render_flag")
        {
            const std::string key = c.str("key");
            const bool on = c.flag("value", true);
            if (key == "wireframe")
                runtime.liveWireframe = on;
            else if (key == "particles")
                runtime.liveParticles = on;
            else if (key == "bloom" && runtime.bloom.Settings().enabled != on)
                runtime.bloom.ToggleEnabled();
            else if (key == "shadow" && render::MainLightShadow().Enabled() != on)
                render::MainLightShadow().HandleKey(GLFW_KEY_F9, GLFW_PRESS);
        }
        else if (op == "set_debug_view")
        {
            runtime.liveDebugView = c.str("value", "none");
            if (runtime.liveDebugView != "none")
                runtime.liveLink.log("debug view '" + runtime.liveDebugView + "' needs renderer support (pending team review)");
        }
        else if (!runtime.liveLink.applySceneCommand(runtime.scene, c))
            runtime.liveLink.log("command not supported yet: " + op);
    }

    game::json::Value render = game::json::Value::object();
    render["debug_view"] = runtime.liveDebugView;
    render["wireframe"] = runtime.liveWireframe;
    render["shadow"] = render::MainLightShadow().Enabled();
    render["bloom"] = runtime.bloom.Settings().enabled;
    render["particles"] = runtime.liveParticles;
    render["culling"] = "none";
    render["paused"] = runtime.livePaused;
    game::json::Value counters = game::json::Value::object();
    counters["entities"] = static_cast<double>(1 + runtime.scene.enemies().size());
    counters["projectiles"] = static_cast<double>(runtime.scene.projectiles().size());
    runtime.liveLink.publish(now, runtime.scene, render, game::json::Value::object(), counters);
}

void Application::Update()
{
    // [game:pause] While paused the game clock is 0: no ticks, no blur/trickshot timers, frozen effects.
    if (g_Runtime.userPaused && g_Runtime.scene.matchOutcome() != shared::MatchOutcome::Playing)
        g_Runtime.userPaused = false;
    const float clampedRawDt = g_Runtime.userPaused ? 0.0f : std::clamp(deltaTime, 0.0f, 0.1f);
    glm::vec2 rawMouseDelta = g_Runtime.input.consumeRawMouseDelta();
    if (g_Runtime.userPaused)
        rawMouseDelta = glm::vec2{0.0f};
    if (g_Runtime.scene.trickshot().isZoomActive())
        g_Runtime.scene.adjustZoomAim(rawMouseDelta);
    else if (g_Runtime.input.peekCommand().selectTargetRequested)
        g_Runtime.pendingZoomDelta += rawMouseDelta;
    else
    {
        g_Runtime.aimYaw = wrapAnglePiMain(g_Runtime.aimYaw - rawMouseDelta.x * 0.0032f);
        g_Runtime.aimPitch = std::clamp(g_Runtime.aimPitch - rawMouseDelta.y * 0.0018f, -0.72f, 0.26f);
    }
    updateManualCamera(0.0f);

    // Live editor: pause, single step and time scale act on the simulation clock only.
    float simDelta = deltaTime * game::liveTuning().sim.editorTimeScale;
    if (g_Runtime.livePaused)
        simDelta = g_Runtime.liveStepRequested ? game::kFixedDt / std::max(g_Runtime.scene.timeScale(), 1e-3f) : 0.0f;
    if (g_Runtime.userPaused)
        simDelta = 0.0f;
    g_Runtime.liveStepRequested = false;
    g_Runtime.frameTicks = 0;
    g_Runtime.timeManager.beginFrame(simDelta, g_Runtime.scene.timeScale());
    while (g_Runtime.timeManager.consumeStep())
    {
        ++g_Runtime.frameTicks;
        game::TickCommand cmd = g_Runtime.input.peekCommand();
        cmd.centralAim = true;
        const bool returningFromZoom = g_Runtime.cameraBlendPhase > 0.04f
            && !g_Runtime.scene.trickshot().isZoomActive();
        cmd.aimRayOrigin = returningFromZoom ? g_Runtime.blendedAimEye : g_Runtime.mainCamPos;
        cmd.aimDirection = returningFromZoom ? g_Runtime.blendedAimDirection
            : glm::normalize(g_Runtime.mainCamLookAt - g_Runtime.mainCamPos);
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
            g_Runtime.presentedView.valid = false;
            g_Runtime.dynamicLights.Clear(); // [render:dynamiclight]
            g_Runtime.particleFx.Reset();
            g_Runtime.scorch.Clear(); // [render:scorch]
            g_Runtime.propDebris.Clear(); // [render:props]
            g_Runtime.previewRenderer.clearPlayerMotion(); // [render:particles]
            if (!m_Cameras.empty())
                resetArenaCamera(m_Cameras[0]);
            break;
        }
    }

    const bool inCombat = g_Runtime.scene.matchOutcome() == shared::MatchOutcome::Playing && !g_Runtime.userPaused;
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
        g_Runtime.mainCamFovDeg);

    g_Runtime.latestFrame = g_Runtime.scene.buildFrame(renderAlpha);
    g_Runtime.previewRenderer.recordPlayerMotion(g_Runtime.latestFrame, clampedRawDt);
    {
        // [game:comic-bloom] Uses render::BloomSettings::strength: stronger bloom while the player flies a
        // comic knockback (the HDR spin trail glows), eased back to the default strength afterward.
        static const float kBaseBloomStrength = render::BloomSettings{}.strength;
        float& bloomStrength = g_Runtime.bloom.Settings().strength;
        const float bloomTarget = kBaseBloomStrength + 0.55f * g_Runtime.latestFrame.playerComicLaunch;
        const float bloomRate = bloomTarget > bloomStrength ? 10.0f : 3.0f;
        bloomStrength += (bloomTarget - bloomStrength) * (1.0f - std::exp(-bloomRate * clampedRawDt));

        // [render:dynamiclight] Persistent light (ttl <= 0, freed manually) riding with the comic launch.
        const float comic = g_Runtime.latestFrame.playerComicLaunch;
        render::PointLightDesc* glow = g_Runtime.dynamicLights.Get(g_Runtime.comicLight); // null after Clear()
        if (comic > 0.01f && g_Runtime.latestFrame.playerHp > 0)
        {
            if (!glow)
            {
                render::PointLightDesc desc{};
                desc.color = glm::vec3{1.0f, 0.62f, 0.28f};
                desc.radius = 7.5f;
                desc.ttl = 0.0f;
                desc.fadeOut = false;
                g_Runtime.comicLight = g_Runtime.dynamicLights.Allocate(desc);
                glow = g_Runtime.dynamicLights.Get(g_Runtime.comicLight);
            }
            if (glow)
            {
                glow->position = g_Runtime.latestFrame.playerPos + glm::vec3{0.0f, 1.2f, 0.0f};
                glow->intensity = 2.4f * comic;
            }
        }
        else if (glow)
        {
            g_Runtime.dynamicLights.Free(g_Runtime.comicLight);
            g_Runtime.comicLight = {};
        }
    }
    updateFrameEffects(std::clamp(deltaTime, 0.0f, 0.1f)); // pause is applied inside (fxDt)
    g_Runtime.scene.clearFrameHits();

    if (!m_Cameras.empty())
        presentArenaCamera(m_Cameras[0], renderAlpha, clampedRawDt);
    serviceLiveEditor(deltaTime * 1000.0f);

    // Rebuilding the title (std::format) and SetWindowText cost a little every frame, and zoom FOV/time
    // scale change every frame while aiming, so the title refreshes at most 4 times per second.
    g_Runtime.titleRefreshTimer += clampedRawDt;
    if (g_Runtime.titleRefreshTimer < 0.25f)
        return;
    g_Runtime.titleRefreshTimer = 0.0f;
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
        g_Runtime.presentedFov);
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
    // The dungeon is far larger than one 2048 map can cover sharply, so the shadow box follows the
    // player (snapped to 2 m steps so shadow edges do not shimmer while driving).
    if (cameraIdx == 0)
    {
        constexpr float kShadowFollowRadius = 72.0f;
        const glm::vec3 focus = g_Runtime.latestFrame.playerPos;
        render::MainLightShadow().SetCoverage(
            {std::round(focus.x * 0.5f) * 2.0f, 1.5f, std::round(focus.z * 0.5f) * 2.0f}, kShadowFollowRadius);
    }
    if (cameraIdx == 0)
        render::MainLightShadow().RenderDepthPass([](const glm::mat4& lightView, const glm::mat4& lightProjection) {
            g_Runtime.previewRenderer.drawShadowCasters(g_Runtime.latestFrame, lightView, lightProjection);
        });

    g_Runtime.skybox.draw(viewMatrix, projectionMatrix); // [render:skybox] Draw before other objects.
    if (g_Runtime.liveWireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE); // live editor wireframe view
    g_Runtime.previewRenderer.draw(g_Runtime.latestFrame, viewMatrix, projectionMatrix);
    if (g_Runtime.liveWireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    if (!g_Runtime.liveWireframe)
        g_Runtime.scorch.Draw(viewMatrix, projectionMatrix); // [render:scorch] After opaque, before particles.
    if (g_Runtime.latestFrame.debugOverlay)
        g_Runtime.texturedDemo.Draw(viewMatrix, projectionMatrix); // [render:textured] multi-texture test cube
    if (g_Runtime.liveParticles)
        g_Runtime.particleFx.Draw(viewMatrix, projectionMatrix); // [render:particles] After opaque objects, depth write off.

    // [render:bloom] All 3D drawing above this line, HUD below.
    if (cameraIdx == static_cast<int>(m_Cameras.size()) - 1)
    {
        g_Runtime.bloom.EndFrame();
        // [render:vignette] Over the final image (bloom on or off), under the HUD.
        const auto& frame = g_Runtime.latestFrame;
        g_Runtime.vignette.Draw(frame.zoomAlphaFade, frame.chargeProgress, frame.canHitEnemy,
            static_cast<int>(m_ScreenSize.x), static_cast<int>(m_ScreenSize.y));
        game::HudLoopState hudLoop = g_Runtime.latestFrame.loop;
        hudLoop.paused = g_Runtime.userPaused; // [game:pause]
        g_Runtime.hud.draw(g_Runtime.latestFrame, g_Runtime.presentedView, hudLoop);
    }
}
