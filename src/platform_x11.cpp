// Linux platform layer. Xlib, Vulkan and ALSA are loaded at runtime with dlopen, so building
// needs only a C++ compiler and the Vulkan headers (no X11/ALSA development packages).
#if !defined(_WIN32) || defined(POTARK_X11_CHECK)
#include "platform.h"
#include <dlfcn.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <string.h>
#include <stdio.h>

// ---- minimal Xlib ABI declarations (x86_64 / aarch64 LP64) ----
typedef struct _XDisplay Display;
typedef unsigned long XID, Window, Atom, Cursor, Pixmap, Drawable, KeySym, Time_;
typedef int Bool;
struct XAnyEvent { int type; unsigned long serial; Bool send_event; Display *display; Window window; };
struct XKeyEvent {
    int type; unsigned long serial; Bool send_event; Display *display; Window window, root, subwindow; Time_ time;
    int x, y, x_root, y_root; unsigned int state, keycode; Bool same_screen;
};
struct XButtonEvent {
    int type; unsigned long serial; Bool send_event; Display *display; Window window, root, subwindow; Time_ time;
    int x, y, x_root, y_root; unsigned int state, button; Bool same_screen;
};
struct XMotionEvent {
    int type; unsigned long serial; Bool send_event; Display *display; Window window, root, subwindow; Time_ time;
    int x, y, x_root, y_root; unsigned int state; char is_hint; Bool same_screen;
};
struct XConfigureEvent {
    int type; unsigned long serial; Bool send_event; Display *display; Window event, window;
    int x, y, width, height, border_width; Window above; Bool override_redirect;
};
struct XClientMessageEvent {
    int type; unsigned long serial; Bool send_event; Display *display; Window window; Atom message_type; int format;
    union { char b[20]; short s[10]; long l[5]; } data;
};
union XEvent {
    int type; XAnyEvent xany; XKeyEvent xkey; XButtonEvent xbutton; XMotionEvent xmotion;
    XConfigureEvent xconfigure; XClientMessageEvent xclient; long pad[24];
};
struct XColor { unsigned long pixel; unsigned short red, green, blue; char flags, pad; };

#define X_FUNCS(F) \
    F(Display *, XOpenDisplay, (const char *)) \
    F(int, XCloseDisplay, (Display *)) \
    F(int, XDefaultScreen, (Display *)) \
    F(Window, XRootWindow, (Display *, int)) \
    F(Window, XCreateSimpleWindow, (Display *, Window, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long)) \
    F(int, XSelectInput, (Display *, Window, long)) \
    F(int, XMapWindow, (Display *, Window)) \
    F(int, XStoreName, (Display *, Window, const char *)) \
    F(Atom, XInternAtom, (Display *, const char *, Bool)) \
    F(int, XSetWMProtocols, (Display *, Window, Atom *, int)) \
    F(int, XPending, (Display *)) \
    F(int, XNextEvent, (Display *, XEvent *)) \
    F(KeySym, XLookupKeysym, (XKeyEvent *, int)) \
    F(int, XWarpPointer, (Display *, Window, Window, int, int, unsigned, unsigned, int, int)) \
    F(int, XFlush, (Display *)) \
    F(int, XGrabPointer, (Display *, Window, Bool, unsigned, int, int, Window, Cursor, Time_)) \
    F(int, XUngrabPointer, (Display *, Time_)) \
    F(int, XDefineCursor, (Display *, Window, Cursor)) \
    F(int, XUndefineCursor, (Display *, Window)) \
    F(Pixmap, XCreateBitmapFromData, (Display *, Drawable, const char *, unsigned, unsigned)) \
    F(Cursor, XCreatePixmapCursor, (Display *, Pixmap, Pixmap, XColor *, XColor *, unsigned, unsigned)) \
    F(int, XFreePixmap, (Display *, Pixmap)) \
    F(int, XSendEvent, (Display *, Window, Bool, long, XEvent *)) \
    F(int, XDestroyWindow, (Display *, Window)) \
    F(int, XMoveWindow, (Display *, Window, int, int)) \
    F(Bool, XkbSetDetectableAutoRepeat, (Display *, Bool, Bool *)) \
    F(int, XLookupString, (XKeyEvent *, char *, int, KeySym *, void *))

#define DECL(r, n, a) typedef r(*PFN_##n) a; static PFN_##n p##n;
X_FUNCS(DECL)
#undef DECL

typedef struct {
    VkStructureType sType; const void *pNext; VkFlags flags; Display *dpy; Window window;
} VkXlibSurfaceCreateInfoKHR_;
typedef VkResult (*PFN_vkCreateXlibSurfaceKHR_)(VkInstance, const VkXlibSurfaceCreateInfoKHR_ *,
                                                const VkAllocationCallbacks *, VkSurfaceKHR *);

Platform g_plat;
static void *s_xlib, *s_vklib;
static Display *s_dpy;
static Window s_win, s_root;
static Atom s_wmDelete, s_netState, s_netFull;
static Cursor s_blank;
static int s_lastX, s_lastY;
static bool s_warped;
static bool s_fullscreen;
static struct timespec s_t0;

static Key map_sym(KeySym s) {
    switch (s) {
    case 'w': return K_W; case 'a': return K_A; case 's': return K_S; case 'd': return K_D;
    case 'q': return K_Q; case 'e': return K_E; case 'r': return K_R; case 'f': return K_F;
    case 'c': return K_C; case 'v': return K_V;
    case '1': return K_1; case '2': return K_2; case '3': return K_3;
    case ' ': return K_SPACE;
    case 0xffe3: case 0xffe4: return K_CTRL;
    case 0xffe1: case 0xffe2: return K_SHIFT;
    case 0xff08: return K_BACKSPACE;
    case 0xff09: return K_TAB; case 0xff1b: return K_ESC; case 0xff0d: return K_ENTER;
    case 0xffbe: return K_F1; case 0xffbf: return K_F2; case 0xffc0: return K_F3; case 0xffc8: return K_F11;
    case 0xff52: return K_UP; case 0xff54: return K_DOWN; case 0xff51: return K_LEFT; case 0xff53: return K_RIGHT;
    }
    return K_NONE;
}

static void set_key(Key k, bool d) {
    if (!k) return;
    if (d && !g_plat.in.down[k]) g_plat.in.pressed[k] = true;
    g_plat.in.down[k] = d;
}

bool plat_init(const char *title, int w, int h, bool offscreen) {
    memset(&g_plat, 0, sizeof(g_plat));
    clock_gettime(CLOCK_MONOTONIC, &s_t0);
    s_xlib = dlopen("libX11.so.6", RTLD_NOW);
    if (!s_xlib) { fprintf(stderr, "cannot load libX11.so.6\n"); return false; }
#define LOAD(r, n, a) p##n = (PFN_##n)dlsym(s_xlib, #n); if (!p##n) { fprintf(stderr, "missing %s\n", #n); return false; }
    X_FUNCS(LOAD)
#undef LOAD
    s_dpy = pXOpenDisplay(NULL);
    if (!s_dpy) { fprintf(stderr, "cannot open X display\n"); return false; }
    int scr = pXDefaultScreen(s_dpy);
    s_root = pXRootWindow(s_dpy, scr);
    s_win = pXCreateSimpleWindow(s_dpy, s_root, offscreen ? -8000 : 0, offscreen ? -8000 : 0, w, h, 0, 0, 0);
    pXSelectInput(s_dpy, s_win, 1 | 2 | 4 | 8 | 64 | (1L << 17) | (1L << 21));
    pXStoreName(s_dpy, s_win, title);
    s_wmDelete = pXInternAtom(s_dpy, "WM_DELETE_WINDOW", 0);
    s_netState = pXInternAtom(s_dpy, "_NET_WM_STATE", 0);
    s_netFull = pXInternAtom(s_dpy, "_NET_WM_STATE_FULLSCREEN", 0);
    pXSetWMProtocols(s_dpy, s_win, &s_wmDelete, 1);
    pXkbSetDetectableAutoRepeat(s_dpy, 1, NULL);
    pXMapWindow(s_dpy, s_win);
    if (offscreen) pXMoveWindow(s_dpy, s_win, -8000, -8000);
    static const char zero[8] = {0};
    Pixmap pm = pXCreateBitmapFromData(s_dpy, s_win, zero, 8, 8);
    XColor black = {};
    s_blank = pXCreatePixmapCursor(s_dpy, pm, pm, &black, &black, 0, 0);
    pXFreePixmap(s_dpy, pm);
    pXFlush(s_dpy);
    g_plat.width = w; g_plat.height = h;
    g_plat.focused = !offscreen;
    s_vklib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!s_vklib) s_vklib = dlopen("libvulkan.so", RTLD_NOW);
    if (!s_vklib) { fprintf(stderr, "cannot load libvulkan.so.1\n"); return false; }
    return true;
}

void plat_shutdown() {
    plat_capture(false);
    if (s_dpy) { pXDestroyWindow(s_dpy, s_win); pXCloseDisplay(s_dpy); }
}

void plat_pump() {
    memset(g_plat.in.pressed, 0, sizeof(g_plat.in.pressed));
    g_plat.in.mdx = g_plat.in.mdy = 0;
    g_plat.in.wheel = 0;
    g_plat.in.ntext = 0;
    memset(g_plat.in.text, 0, sizeof(g_plat.in.text));
    while (pXPending(s_dpy)) {
        XEvent e;
        pXNextEvent(s_dpy, &e);
        switch (e.type) {
        case 2: case 3: {
            KeySym s = pXLookupKeysym(&e.xkey, 0);
            bool d = e.type == 2;
            if (d && s == 0xff0d && (e.xkey.state & 8)) { plat_toggle_fullscreen(); break; }
            if (d && s == 0xffc1 && (e.xkey.state & 8)) { g_plat.quit = true; break; } // Alt+F4
            set_key(map_sym(s), d);
            if (d) {
                char tb[8];
                int n = pXLookupString(&e.xkey, tb, sizeof(tb), NULL, NULL);
                for (int i = 0; i < n; i++)
                    if (tb[i] >= 32 && tb[i] < 127 && g_plat.in.ntext < 31) g_plat.in.text[g_plat.in.ntext++] = tb[i];
            }
            break;
        }
        case 4: case 5: {
            bool d = e.type == 4;
            unsigned b = e.xbutton.button;
            if (b == 1) {
                set_key(K_MOUSE1, d);
            } else if (b == 3) set_key(K_MOUSE2, d);
            else if (b == 4 && d) g_plat.in.wheel += 1;
            else if (b == 5 && d) g_plat.in.wheel -= 1;
            break;
        }
        case 6:
            if (g_plat.captured) {
                int cx = g_plat.width / 2, cy = g_plat.height / 2;
                if (s_warped && e.xmotion.x == cx && e.xmotion.y == cy) { s_warped = false; }
                else {
                    g_plat.in.mdx += (float)(e.xmotion.x - s_lastX);
                    g_plat.in.mdy += (float)(e.xmotion.y - s_lastY);
                }
            }
            s_lastX = e.xmotion.x; s_lastY = e.xmotion.y;
            g_plat.in.mx = e.xmotion.x; g_plat.in.my = e.xmotion.y;
            break;
        case 9: g_plat.focused = true; break;
        case 10:
            g_plat.focused = false;
            plat_capture(false);
            memset(g_plat.in.down, 0, sizeof(g_plat.in.down));
            break;
        case 22:
            if (e.xconfigure.width != g_plat.width || e.xconfigure.height != g_plat.height) g_plat.resized = true;
            g_plat.width = e.xconfigure.width; g_plat.height = e.xconfigure.height;
            break;
        case 33:
            if ((Atom)e.xclient.data.l[0] == s_wmDelete) g_plat.quit = true;
            break;
        }
    }
    if (g_plat.captured) {
        int cx = g_plat.width / 2, cy = g_plat.height / 2;
        if (s_lastX != cx || s_lastY != cy) {
            pXWarpPointer(s_dpy, 0, s_win, 0, 0, 0, 0, cx, cy);
            s_lastX = cx; s_lastY = cy;
            s_warped = true;
            pXFlush(s_dpy);
        }
    }
}

void plat_capture(bool on) {
    if (on == g_plat.captured || !s_dpy) return;
    g_plat.captured = on;
    if (on) {
        pXDefineCursor(s_dpy, s_win, s_blank);
        pXGrabPointer(s_dpy, s_win, 1, 4 | 8 | 64, 1, 1, s_win, s_blank, 0);
        int cx = g_plat.width / 2, cy = g_plat.height / 2;
        pXWarpPointer(s_dpy, 0, s_win, 0, 0, 0, 0, cx, cy);
        s_lastX = cx; s_lastY = cy; s_warped = true;
    } else {
        pXUngrabPointer(s_dpy, 0);
        pXUndefineCursor(s_dpy, s_win);
    }
    pXFlush(s_dpy);
}

void plat_toggle_fullscreen() {
    s_fullscreen = !s_fullscreen;
    XEvent e;
    memset(&e, 0, sizeof(e));
    e.xclient.type = 33;
    e.xclient.window = s_win;
    e.xclient.message_type = s_netState;
    e.xclient.format = 32;
    e.xclient.data.l[0] = s_fullscreen ? 1 : 0;
    e.xclient.data.l[1] = (long)s_netFull;
    e.xclient.data.l[3] = 1;
    pXSendEvent(s_dpy, s_root, 0, (1L << 20) | (1L << 19), &e);
    pXFlush(s_dpy);
}

double plat_time() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)(t.tv_sec - s_t0.tv_sec) + (double)(t.tv_nsec - s_t0.tv_nsec) * 1e-9;
}
void plat_sleep_ms(int ms) { usleep(ms * 1000); }
void plat_set_title(const char *t) { pXStoreName(s_dpy, s_win, t); }

PFN_vkGetInstanceProcAddr plat_vk_loader() {
    return (PFN_vkGetInstanceProcAddr)dlsym(s_vklib, "vkGetInstanceProcAddr");
}
const char *plat_vk_surface_ext() { return "VK_KHR_xlib_surface"; }
VkResult plat_vk_create_surface(VkInstance inst, VkSurfaceKHR *out) {
    auto fn = (PFN_vkCreateXlibSurfaceKHR_)plat_vk_loader()(inst, "vkCreateXlibSurfaceKHR");
    if (!fn) return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkXlibSurfaceCreateInfoKHR_ ci = {};
    ci.sType = (VkStructureType)1000004000; // VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR
    ci.dpy = s_dpy;
    ci.window = s_win;
    return fn(inst, &ci, NULL, out);
}

// ---- audio: ALSA via dlopen (optional; silently disabled when missing) ----
typedef struct _snd_pcm snd_pcm_t;
static int (*p_snd_pcm_open)(snd_pcm_t **, const char *, int, int);
static int (*p_snd_pcm_set_params)(snd_pcm_t *, int, int, unsigned, unsigned, int, unsigned);
static long (*p_snd_pcm_writei)(snd_pcm_t *, const void *, unsigned long);
static int (*p_snd_pcm_recover)(snd_pcm_t *, int, int);
static int (*p_snd_pcm_close)(snd_pcm_t *);
static snd_pcm_t *s_pcm;
static pthread_t s_athr;
static volatile bool s_arun;
static AudioFill s_afill;

static void *audio_thread(void *) {
    enum { N = 512 };
    float tmp[N * 2];
    short pcm[N * 2];
    while (s_arun) {
        s_afill(tmp, N);
        for (int i = 0; i < N * 2; i++) {
            float v = tmp[i];
            v = v > 1 ? 1 : (v < -1 ? -1 : v);
            pcm[i] = (short)(v * 32000);
        }
        long r = p_snd_pcm_writei(s_pcm, pcm, N);
        if (r < 0) p_snd_pcm_recover(s_pcm, (int)r, 1);
    }
    return NULL;
}

bool plat_audio_start(AudioFill fill) {
    void *lib = dlopen("libasound.so.2", RTLD_NOW);
    if (!lib) return false;
    *(void **)&p_snd_pcm_open = dlsym(lib, "snd_pcm_open");
    *(void **)&p_snd_pcm_set_params = dlsym(lib, "snd_pcm_set_params");
    *(void **)&p_snd_pcm_writei = dlsym(lib, "snd_pcm_writei");
    *(void **)&p_snd_pcm_recover = dlsym(lib, "snd_pcm_recover");
    *(void **)&p_snd_pcm_close = dlsym(lib, "snd_pcm_close");
    if (!p_snd_pcm_open || !p_snd_pcm_set_params || !p_snd_pcm_writei) return false;
    if (p_snd_pcm_open(&s_pcm, "default", 0 /*PLAYBACK*/, 0) < 0) return false;
    // format S16_LE = 2, access RW_INTERLEAVED = 3, 2 ch, 44100 Hz, resample, 40 ms latency
    if (p_snd_pcm_set_params(s_pcm, 2, 3, 2, 44100, 1, 40000) < 0) return false;
    s_afill = fill;
    s_arun = true;
    pthread_create(&s_athr, NULL, audio_thread, NULL);
    return true;
}

void plat_audio_stop() {
    if (!s_arun) return;
    s_arun = false;
    pthread_join(s_athr, NULL);
    p_snd_pcm_close(s_pcm);
}
#endif
