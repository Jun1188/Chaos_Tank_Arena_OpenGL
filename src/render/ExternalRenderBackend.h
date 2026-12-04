#pragma once

// Not implemented: placeholder with no members and no call sites (render namespace owner decides its use).
// Intended API sketch, if a renderer outside the framework (e.g. a separate GL context or tool view)
// is plugged in later:
//   bool Init(int width, int height);                 // create its own targets/context resources
//   void Shutdown();                                  // release everything Init created
//   void Resize(int width, int height);               // recreate size-dependent targets
//   void Render(const shared::RenderFrameSnapshot& frame,
//               const glm::mat4& view, const glm::mat4& projection); // draw one frame snapshot
// Until then nothing constructs this class.
class ExternalRenderBackend
{
};

