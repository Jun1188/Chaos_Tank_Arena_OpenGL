#pragma once
#include <render/Easing.h>
#include <game/TrickshotController.h>

namespace render
{
	class CameraController
	{
	public:
		void ZoomSpeed(float speed);
		void ZoomFrom(float from);
		void ZoomTo(float to);
		void Update(game::CameraRequest& request, float deltaTime);
		void Reset(float fov);
		float CurrentFov() const { return currentFov; }

	private:
		float zoomSpeed{ 1.0f };
		float zoomFrom{ 45.0f };
		float zoomTo{ 45.0f };
		float zoomT{ 1.0f };
		float currentFov{ 45.0f };

		bool cameraShaking{ false };
		float cameraShakeT{ 0.0f };

	};
}
