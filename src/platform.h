// Platform layer: window, input, timing, Vulkan library + surface, audio.
// Implemented in platform_win32.cpp (Win32) and platform_x11.cpp (Linux / X11, loaded with dlopen).
#pragma once
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include <stdint.h>

enum Key {
    K_NONE = 0,
    K_W, K_A, K_S, K_D, K_Q, K_E, K_R, K_F, K_SPACE, K_CTRL, K_SHIFT, K_TAB, K_ESC, K_ENTER,
    K_F1, K_F2, K_F3, K_F11, K_1, K_2, K_3, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_C, K_V,
    K_MOUSE1, K_MOUSE2, K_COUNT
};

struct Input {
    bool down[K_COUNT];
    bool pressed[K_COUNT];   // went down this frame
    float mdx, mdy;          // raw mouse delta this frame (pixels / counts)
    float wheel;
};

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
