#pragma once

#include <array>
#include <cstdint>
#include <glm/glm.hpp>

// Dynamic point light pool for short-lived lights (muzzle flash, explosions).
// - Fixed capacity, O(1) Allocate/Free, freed slots reused via free list.
// - Live lights kept dense so update/upload cost is O(active).
// - One UBO at kDynamicLightBinding; every shader declaring the block sees the same lights.
//   GLSL side: src/render/shaders/DynamicLights.glsl.
namespace render
{
	inline constexpr unsigned int kDynamicLightBinding = 3;   // Must match GLSL layout(binding = 3).
	inline constexpr std::uint32_t kMaxDynamicLights = 16;    // Must match GLSL MAX_DYNAMIC_LIGHTS.
	inline constexpr std::uint32_t kInvalidLightIndex = 0xFFFFFFFFu;

	// Slot index + generation, so stale handles cannot touch a reused slot.
	struct LightHandle
	{
		std::uint32_t index{ kInvalidLightIndex };
		std::uint32_t generation{ 0 };

		bool Valid() const { return index != kInvalidLightIndex; }
	};

	struct PointLightDesc
	{
		glm::vec3 position{ 0.0f };
		glm::vec3 color{ 1.0f };
		float intensity{ 1.0f };
		float radius{ 6.0f };   // Light reaches zero at this distance.
		float ttl{ 0.2f };      // Lifetime in seconds. <= 0 means persistent (Free manually).
		bool fadeOut{ true };   // Fade intensity over lifetime.
	};

	class DynamicLightPool
	{
	public:
		DynamicLightPool();

		void Init();        // Call after GL context creation (creates UBO).
		void Shutdown();    // Call while the GL context is alive.
		void Clear();       // Free all lights (scene reset).

		LightHandle Allocate(const PointLightDesc& desc);   // O(1). Returns an invalid handle when full.
		bool Free(LightHandle handle);                      // O(1)
		bool IsAlive(LightHandle handle) const;
		PointLightDesc* Get(LightHandle handle);            // For direct edits such as moving. nullptr for dead handles.

		// Spec interface: spawnFlash(pos, color, intensity, ttl).
		LightHandle SpawnFlash(const glm::vec3& pos, const glm::vec3& color, float intensity, float ttl, float radius = 6.0f);
		LightHandle SpawnMuzzleFlash(const glm::vec3& pos);
		LightHandle SpawnExplosion(const glm::vec3& pos);
		LightHandle SpawnDrumExplosion(const glm::vec3& pos); // Bigger and longer than SpawnExplosion.

		void Update(float deltaTime);   // Ages, fades and frees expired lights.
		void Upload();                  // Updates and binds the UBO (every frame before drawing).

		std::uint32_t ActiveCount() const { return activeCount; }
		std::uint32_t Capacity() const { return kMaxDynamicLights; }

	private:
		struct Slot
		{
			PointLightDesc desc{};
			float baseIntensity{ 0.0f };
			float age{ 0.0f };
			std::uint32_t generation{ 0 };
			std::uint32_t denseIndex{ kInvalidLightIndex };   // kInvalidLightIndex = empty slot.
		};

		void ReleaseSlot(std::uint32_t index);

		std::array<Slot, kMaxDynamicLights> slots{};
		std::array<std::uint32_t, kMaxDynamicLights> freeStack{};   // Free slot index stack.
		std::uint32_t freeTop{ 0 };
		std::array<std::uint32_t, kMaxDynamicLights> dense{};       // Live slot indices.
		std::uint32_t activeCount{ 0 };

		unsigned int ubo{ 0 };
	};
}
