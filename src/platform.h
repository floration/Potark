// Platform layer: window, input, timing, Vulkan library + surface, audio.
// Implemented in platform_win32.cpp (Win32) and platform_x11.cpp (Linux / X11, loaded with dlopen).
#pragma once
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include <stdint.h>

#include "input.h"

struct Platform {
    int width, height;
    bool quit;
    bool focused;
    bool captured;  // mouse captured (relative mode)
    bool resized;
    Input in;
};

extern Platform g_plat;

bool plat_init(const char *title, int w, int h, bool offscreen);
void plat_shutdown();
void plat_pump();               // process events, fill g_plat.in
void plat_capture(bool on);     // relative mouse mode
void plat_toggle_fullscreen();
double plat_time();             // seconds, monotonic
void plat_sleep_ms(int ms);
void plat_set_title(const char *t);

// Vulkan loader
PFN_vkGetInstanceProcAddr plat_vk_loader();
const char *plat_vk_surface_ext();
VkResult plat_vk_create_surface(VkInstance inst, VkSurfaceKHR *out);

// Audio: the callback fills interleaved stereo float frames at 44100 Hz.
typedef void (*AudioFill)(float *stereo, int frames);
bool plat_audio_start(AudioFill fill);
void plat_audio_stop();
