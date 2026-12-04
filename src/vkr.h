// Minimal Vulkan renderer: one full-screen pass into a (scaled) offscreen image, blitted to the swapchain.
#pragma once
#include <stddef.h>

bool vkr_init(bool validate, bool vsync);
// Draws one frame. renderScale scales the ray-traced resolution (HUD included). If shotPath is set, the
// frame is read back and written as a 24-bit BMP.
// Returns false when the frame was skipped (minimised window etc.).
// farDiv: resolution divisor of the far layer (distant copies).
bool vkr_frame(const void *ubo, size_t size, float renderScale, int farDiv, const char *shotPath);
void vkr_render_size(float renderScale, int *w, int *h);
void vkr_shutdown();
const char *vkr_device_name();
