#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace shared
{
struct OBB
{
    glm::vec3 center{0.0f};
    glm::mat3 axes{1.0f};
    glm::vec3 halfExtents{0.5f};
};

struct TankPose
{
    glm::vec2 wheelSpinRad{0.0f};
    glm::mat4 bodyWorld{1.0f};
    glm::mat4 turretWorld{1.0f};
    glm::mat4 barrelWorld{1.0f};

    glm::mat4 bodyDraw{1.0f};
    glm::mat4 turretDraw{1.0f};
    glm::mat4 barrelDraw{1.0f};

    OBB bodyOBB{};
    OBB turretOBB{};
    OBB barrelOBB{};

    glm::vec3 barrelHingeWorld{0.0f};
    glm::vec3 muzzleOrigin{0.0f};
    glm::vec3 muzzleForward{0.0f, 0.0f, -1.0f};
    glm::mat3 muzzleAxes{1.0f};
};

struct PresentedView
{
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    glm::ivec4 viewport{0, 0, 1280, 720};
    glm::vec2 windowSize{1280.0f, 720.0f};
    bool valid{false};
};

enum class TrickshotState : std::uint8_t
{
    Idle = 0,
    TransitionIn,
    AimReady,
    TransitionOut,
};

struct CameraRequest
{
    bool active{false};
    glm::vec3 position{0.0f, 13.0f, 19.0f};
    glm::vec3 lookAt{0.0f, 0.8f, 0.0f};
    float fovDeg{45.0f};
    float blendAlpha{0.0f};
};

struct TrickshotHudState
{
    TrickshotState state{TrickshotState::Idle};
    std::uint32_t selectedTargetId{0};
    bool showClickIcon{false};
    float timeScale{1.0f};
    float aimYawOffsetRad{0.0f};
    float aimPitchOffsetRad{0.0f};
    float maxAimYawRad{0.42f};
    float maxAimPitchRad{0.32f};
};

enum class TankModelKind : std::uint8_t
{
    SandTank = 0,
    HoverEnemy,
    HoverEnemyHeavy,
};

enum class BoxModelKind : std::uint8_t
{
    Box = 0,
    BarrelIntact,
    BarrelDamaged,
    ProjectileFallback,
    // Meshy map props. The box matrix is the collision/visual footprint (unit cube -> world).
    WallFort,   // tall wall, tiled along its long axis
    WallCover,  // low/medium cover wall, tiled along its long axis
    Barricade,
    Ramp,       // drawn only when the ramp model loaded; footprint includes the back slope
    RampPart,   // deck/support boxes: fallback shown only when the ramp model is missing
    LaneMarker, // flat chevron decal, points -Z
    DebrisWood,
    DebrisConcrete,
    DebrisMetal,
    FloorTile, // arena floor slab; the renderer draws a dedicated sand plane over its top face
    // Temporary VFX meshes (assets/vfx). The render module may load the same files later.
    ExplosionCore, // fireball; box matrix = its bounds, falls back to a colored cube
    ShockRing,     // flat ring on the ground; drawn only when the mesh loaded
};

struct PreviewBoxItem
{
    glm::mat4 worldMatrix{1.0f};
    glm::vec3 color{1.0f};
    bool wireframe{false};
    bool tankFallback{false};
    bool keepOpaqueInZoom{false};
    glm::vec3 worldCenter{0.0f};
    float boundingRadius{0.5f};
    BoxModelKind modelKind{BoxModelKind::Box};
    TankModelKind fallbackTankKind{TankModelKind::SandTank};
};

struct PreviewLineItem
{
    glm::vec3 a{0.0f};
    glm::vec3 b{0.0f};
    glm::vec3 color{1.0f};
};

struct PreviewTankItem
{
    TankPose pose{};
    glm::vec3 tint{1.0f};
    bool isPlayer{false};
    bool isZoomTarget{false};
    glm::vec3 worldCenter{0.0f};
    float boundingRadius{1.8f};
    TankModelKind modelKind{TankModelKind::SandTank};
    float redOverlayAlpha{};
    float modelScale{1.0f};
    bool recolorByLuminance{false};
};

struct ShellView
{
    glm::vec3 position{};
    glm::vec3 velocity{};
};

enum class FXKind { Fired, HitTank, Impact, Explosion, Landing, Takeoff };

enum class MatchOutcome : std::uint8_t
{
    Playing = 0,
    Victory,
    Defeat,
    Title,
};

struct FXEvent
{
    FXKind kind{};
    glm::vec3 position{};
    glm::vec3 direction{0.0f, 1.0f, 0.0f};
    float scale{1.0f};
    std::uint32_t sourceId{};
    std::uint32_t targetId{};
};

struct CameraPathSample
{
    glm::vec3 requested{};
    glm::vec3 collisionSafe{};
    glm::vec3 presented{};
    glm::vec3 pivot{};
    glm::vec3 forward{0.0f, 0.0f, -1.0f};
};

struct RenderFrameSnapshot
{
    std::vector<ShellView> shells{};
    std::vector<PreviewTankItem> tanks{};
    std::vector<PreviewBoxItem> boxes{};
    std::vector<PreviewLineItem> lines{};
    glm::vec3 playerPos{0.0f};
    bool playerAirborne{false};
    float playerHeight{0.0f};
    int playerHp{100};
    int playerMaxHp{100};
    int targetHp{100};
    int targetMaxHp{100};
    std::uint32_t aliveEnemies{0};
    std::uint32_t totalEnemies{0};
    MatchOutcome matchOutcome{MatchOutcome::Playing};
    std::uint32_t totalTargetHits{0};
    std::size_t activeProjectiles{0};
    bool debugOverlay{true};
    float zoomAlphaFade{0.0f};
    bool hasZoomSubject{};
    bool aimBlockedByWall{};
    bool pickBlockedByWall{};
    glm::vec3 zoomTargetPos{0.0f, 1.0f, -10.0f};
    glm::vec3 impactPoint{};
    bool canHitEnemy{};
    bool hasImpact{};
    float boostRatio{0.0f};
    float chargeProgress{0.0f};
    glm::vec2 cursorPos{640.0f, 360.0f};
    CameraRequest cameraRequest{};
    std::vector<CameraPathSample> cameraPath{};
    TrickshotHudState trickshot{};
};
} // namespace shared
