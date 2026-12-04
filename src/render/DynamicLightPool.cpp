#include "render/DynamicLightPool.h"

#include <GL/glew.h>
#include <algorithm>

namespace render
{
	namespace
	{
		// std140 layout, matches GLSL DynamicLightBlock 1:1.
		struct GpuPointLight
		{
			glm::vec4 positionRadius;   // xyz = position, w = radius
			glm::vec4 colorIntensity;   // rgb = color, a = intensity
		};

		struct GpuLightBlock
		{
			glm::ivec4 count;           // x = light count
			GpuPointLight lights[kMaxDynamicLights];
		};

		static_assert(sizeof(GpuPointLight) == 32, "std140 PointLight size mismatch");
		static_assert(sizeof(GpuLightBlock) == 16 + 32 * kMaxDynamicLights, "std140 block size mismatch");
	}

	DynamicLightPool::DynamicLightPool()
	{
		Clear();
	}

	void DynamicLightPool::Init()
	{
		if (ubo != 0)
			return;
		glGenBuffers(1, &ubo);
		glBindBuffer(GL_UNIFORM_BUFFER, ubo);
		glBufferData(GL_UNIFORM_BUFFER, sizeof(GpuLightBlock), nullptr, GL_DYNAMIC_DRAW);
		glBindBuffer(GL_UNIFORM_BUFFER, 0);
		glBindBufferBase(GL_UNIFORM_BUFFER, kDynamicLightBinding, ubo);
		Upload();   // Initialize with zero lights.
	}

	void DynamicLightPool::Shutdown()
	{
		if (ubo != 0)
			glDeleteBuffers(1, &ubo);
		ubo = 0;
		Clear();
	}

	void DynamicLightPool::Clear()
	{
		for (std::uint32_t i = 0; i < kMaxDynamicLights; ++i)
		{
			if (slots[i].denseIndex != kInvalidLightIndex)
				++slots[i].generation;
			slots[i].denseIndex = kInvalidLightIndex;
			// Push in reverse so slot 0 is handed out first.
			freeStack[i] = kMaxDynamicLights - 1 - i;
		}
		freeTop = kMaxDynamicLights;
		activeCount = 0;
	}

	LightHandle DynamicLightPool::Allocate(const PointLightDesc& desc)
	{
		if (freeTop == 0)
			return {};   // Full. Dropping one short flash is barely visible.

		const std::uint32_t index = freeStack[--freeTop];
		Slot& slot = slots[index];
		slot.desc = desc;
		slot.baseIntensity = desc.intensity;
		slot.age = 0.0f;
		slot.denseIndex = activeCount;
		dense[activeCount++] = index;
		return { index, slot.generation };
	}

	bool DynamicLightPool::Free(LightHandle handle)
	{
		if (!IsAlive(handle))
			return false;
		ReleaseSlot(handle.index);
		return true;
	}

	bool DynamicLightPool::IsAlive(LightHandle handle) const
	{
		if (handle.index >= kMaxDynamicLights)
			return false;
		const Slot& slot = slots[handle.index];
		return slot.denseIndex != kInvalidLightIndex && slot.generation == handle.generation;
	}

	PointLightDesc* DynamicLightPool::Get(LightHandle handle)
	{
		return IsAlive(handle) ? &slots[handle.index].desc : nullptr;
	}

	void DynamicLightPool::ReleaseSlot(std::uint32_t index)
	{
		Slot& slot = slots[index];

		// O(1) removal: swap with the last dense element.
		const std::uint32_t hole = slot.denseIndex;
		const std::uint32_t lastIndex = dense[--activeCount];
		dense[hole] = lastIndex;
		slots[lastIndex].denseIndex = hole;

		slot.denseIndex = kInvalidLightIndex;
		++slot.generation;
		freeStack[freeTop++] = index;
	}

	LightHandle DynamicLightPool::SpawnFlash(const glm::vec3& pos, const glm::vec3& color, float intensity, float ttl, float radius)
	{
		PointLightDesc desc{};
		desc.position = pos;
		desc.color = color;
		desc.intensity = intensity;
		desc.ttl = ttl;
		desc.radius = radius;
		return Allocate(desc);
	}

	// Preset values below are eyeballed; tune on screen.
	LightHandle DynamicLightPool::SpawnMuzzleFlash(const glm::vec3& pos)
	{
		return SpawnFlash(pos, glm::vec3{ 1.0f, 0.72f, 0.35f }, 3.0f, 0.12f, 5.0f);
	}

	LightHandle DynamicLightPool::SpawnExplosion(const glm::vec3& pos)
	{
		return SpawnFlash(pos + glm::vec3{ 0.0f, 0.5f, 0.0f }, glm::vec3{ 1.0f, 0.45f, 0.15f }, 5.0f, 0.45f, 9.0f);
	}

	LightHandle DynamicLightPool::SpawnDrumExplosion(const glm::vec3& pos)
	{
		return SpawnFlash(pos + glm::vec3{ 0.0f, 0.8f, 0.0f }, glm::vec3{ 1.0f, 0.5f, 0.18f }, 6.5f, 0.7f, 12.0f);
	}

	void DynamicLightPool::Update(float deltaTime)
	{
		// Iterate backwards so ReleaseSlot's swap does not skip elements.
		for (std::uint32_t i = activeCount; i-- > 0;)
		{
			const std::uint32_t index = dense[i];
			Slot& slot = slots[index];
			if (slot.desc.ttl <= 0.0f)
				continue;   // Persistent light.

			slot.age += deltaTime;
			if (slot.age >= slot.desc.ttl)
			{
				ReleaseSlot(index);
				continue;
			}

			if (slot.desc.fadeOut)
			{
				const float remain = 1.0f - slot.age / slot.desc.ttl;
				slot.desc.intensity = slot.baseIntensity * remain * remain;   // Bright start, quick falloff.
			}
		}
	}

	void DynamicLightPool::Upload()
	{
		if (ubo == 0)
			return;

		GpuLightBlock block{};
		block.count = glm::ivec4{ static_cast<int>(activeCount), 0, 0, 0 };
		for (std::uint32_t i = 0; i < activeCount; ++i)
		{
			const PointLightDesc& d = slots[dense[i]].desc;
			block.lights[i].positionRadius = glm::vec4{ d.position, std::max(d.radius, 1e-3f) };
			block.lights[i].colorIntensity = glm::vec4{ d.color, d.intensity };
		}

		// Upload only the used range.
		const GLsizeiptr bytes = 16 + static_cast<GLsizeiptr>(sizeof(GpuPointLight)) * activeCount;
		glBindBuffer(GL_UNIFORM_BUFFER, ubo);
		glBufferSubData(GL_UNIFORM_BUFFER, 0, bytes, &block);
		glBindBuffer(GL_UNIFORM_BUFFER, 0);
		glBindBufferBase(GL_UNIFORM_BUFFER, kDynamicLightBinding, ubo);
	}
}
