#include "CameraController.h"

using namespace game;
namespace render
{

	void CameraController::ZoomSpeed(float speed)
	{
		zoomSpeed = speed;
	}

	void CameraController::ZoomFrom(float from)
	{
		zoomFrom = from;
		zoomT = 0.0f;
	}
	void CameraController::ZoomTo(float to)
	{
		zoomTo = to;
		zoomT = 0.0f;
	}

	void CameraController::Update(CameraRequest& request, float deltaTime)
	{
		zoomT = glm::min(zoomT + zoomSpeed * deltaTime, 1.0f);
		currentFov = glm::mix(zoomFrom, zoomTo, Easing::Evaluate(Easing::easeOutExpo, zoomT));
		request.fovDeg = currentFov;
	}

	void CameraController::Reset(float fov)
	{
		zoomFrom = fov;
		zoomTo = fov;
		zoomT = 1.0f;
		currentFov = fov;
	}
}
