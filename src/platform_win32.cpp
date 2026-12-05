// Win32 platform layer (user32, gdi32, winmm only).
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include "platform.h"
#include <string.h>
#include <stdio.h>

typedef struct VkWin32SurfaceCreateInfoKHR_ {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    HINSTANCE hinstance;
    HWND hwnd;
} VkWin32SurfaceCreateInfoKHR_;
typedef VkResult(VKAPI_PTR *PFN_vkCreateWin32SurfaceKHR_)(VkInstance, const VkWin32SurfaceCreateInfoKHR_ *,
                                                           const VkAllocationCallbacks *, VkSurfaceKHR *);

Platform g_plat;
static HWND s_hwnd;
static HINSTANCE s_hinst;
static HMODULE s_vklib;
static LARGE_INTEGER s_freq, s_t0;
static bool s_fullscreen;
static WINDOWPLACEMENT s_prevPlace = {sizeof(s_prevPlace)};

static Key map_vk(WPARAM vk) {
    switch (vk) {
    case 'W': return K_W; case 'A': return K_A; case 'S': return K_S; case 'D': return K_D;
    case 'Q': return K_Q; case 'E': return K_E; case 'R': return K_R; case 'F': return K_F;
    case 'C': return K_C; case 'V': return K_V;
    case '1': return K_1; case '2': return K_2; case '3': return K_3;
    case VK_SPACE: return K_SPACE; case VK_CONTROL: return K_CTRL; case VK_SHIFT: return K_SHIFT;
    case VK_BACK: return K_BACKSPACE;
    case VK_TAB: return K_TAB; case VK_ESCAPE: return K_ESC; case VK_RETURN: return K_ENTER;
    case VK_F1: return K_F1; case VK_F2: return K_F2; case VK_F3: return K_F3; case VK_F11: return K_F11;
    case VK_UP: return K_UP; case VK_DOWN: return K_DOWN; case VK_LEFT: return K_LEFT; case VK_RIGHT: return K_RIGHT;
    }
    return K_NONE;
}

static void set_key(Key k, bool d) {
    if (!k) return;
    if (d && !g_plat.in.down[k]) g_plat.in.pressed[k] = true;
    g_plat.in.down[k] = d;
}

static void clip_cursor() {
    RECT r;
    GetClientRect(s_hwnd, &r);
    POINT a = {r.left, r.top}, b = {r.right, r.bottom};
    ClientToScreen(s_hwnd, &a);
    ClientToScreen(s_hwnd, &b);
    RECT c = {a.x, a.y, b.x, b.y};
    ClipCursor(&c);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CLOSE: g_plat.quit = true; return 0;
    case WM_SIZE: {
        int nw = LOWORD(l), nh = HIWORD(l);
        if (nw != g_plat.width || nh != g_plat.height) g_plat.resized = true;
        g_plat.width = nw; g_plat.height = nh;
        if (g_plat.captured) clip_cursor();
        return 0;
    }
    case WM_ACTIVATE:
        g_plat.focused = LOWORD(w) != WA_INACTIVE;
        if (!g_plat.focused) { plat_capture(false); memset(g_plat.in.down, 0, sizeof(g_plat.in.down)); }
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (w == VK_F4 && (GetKeyState(VK_MENU) & 0x8000)) { g_plat.quit = true; return 0; }
        if (w == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000)) { plat_toggle_fullscreen(); return 0; }
        set_key(map_vk(w), true);
        return 0;
    case WM_KEYUP: case WM_SYSKEYUP: set_key(map_vk(w), false); return 0;
    case WM_LBUTTONDOWN:
        set_key(K_MOUSE1, true); return 0;
    case WM_LBUTTONUP: set_key(K_MOUSE1, false); return 0;
    case WM_RBUTTONDOWN: set_key(K_MOUSE2, true); return 0;
    case WM_RBUTTONUP: set_key(K_MOUSE2, false); return 0;
    case WM_MOUSEMOVE:
        g_plat.in.mx = (short)LOWORD(l);
        g_plat.in.my = (short)HIWORD(l);
        return 0;
    case WM_CHAR:
        if (w >= 32 && w < 127 && g_plat.in.ntext < 31) g_plat.in.text[g_plat.in.ntext++] = (char)w;
        return 0;
    case WM_MOUSEWHEEL: g_plat.in.wheel += (short)HIWORD(w) / 120.0f; return 0;
    case WM_INPUT: {
        RAWINPUT ri;
        UINT sz = sizeof(ri);
        if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            if (g_plat.captured) {
                g_plat.in.mdx += (float)ri.data.mouse.lLastX;
                g_plat.in.mdy += (float)ri.data.mouse.lLastY;
            }
        }
        break;
    }
    case WM_SETCURSOR:
        if (g_plat.captured && LOWORD(l) == HTCLIENT) { SetCursor(NULL); return TRUE; }
        break;
    }
    return DefWindowProcA(h, m, w, l);
}

bool plat_init(const char *title, int w, int h, bool offscreen) {
    memset(&g_plat, 0, sizeof(g_plat));
    QueryPerformanceFrequency(&s_freq);
    QueryPerformanceCounter(&s_t0);
    timeBeginPeriod(1);
    SetProcessDPIAware();
    s_hinst = GetModuleHandleA(NULL);
    WNDCLASSA wc = {};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = s_hinst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.lpszClassName = "PotarkWnd";
    RegisterClassA(&wc);
    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT r = {0, 0, w, h};
    AdjustWindowRect(&r, style, FALSE);
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (offscreen) { x = -8000; y = -8000; }
    s_hwnd = CreateWindowExA(offscreen ? WS_EX_TOOLWINDOW : 0, "PotarkWnd", title, style, x, y,
                             r.right - r.left, r.bottom - r.top, NULL, NULL, s_hinst, NULL);
    if (!s_hwnd) return false;
    g_plat.width = w; g_plat.height = h;
    ShowWindow(s_hwnd, offscreen ? SW_SHOWNOACTIVATE : SW_SHOW);
    RAWINPUTDEVICE rid = {0x01, 0x02, 0, s_hwnd};
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
    g_plat.focused = !offscreen;
    s_vklib = LoadLibraryA("vulkan-1.dll");
    return s_vklib != NULL;
}

void plat_shutdown() {
    plat_capture(false);
    if (s_hwnd) DestroyWindow(s_hwnd);
    timeEndPeriod(1);
}

void plat_pump() {
    memset(g_plat.in.pressed, 0, sizeof(g_plat.in.pressed));
    g_plat.in.mdx = g_plat.in.mdy = 0;
    g_plat.in.wheel = 0;
    g_plat.in.ntext = 0;
    memset(g_plat.in.text, 0, sizeof(g_plat.in.text));
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) g_plat.quit = true;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

void plat_capture(bool on) {
    if (on == g_plat.captured) return;
    g_plat.captured = on;
    if (on) {
        clip_cursor();
        SetCursor(NULL);
        while (ShowCursor(FALSE) >= 0) {}
    } else {
        ClipCursor(NULL);
        while (ShowCursor(TRUE) < 0) {}
    }
}

void plat_toggle_fullscreen() {
    DWORD style = GetWindowLongA(s_hwnd, GWL_STYLE);
    if (!s_fullscreen) {
        MONITORINFO mi = {sizeof(mi)};
        if (GetWindowPlacement(s_hwnd, &s_prevPlace) &&
            GetMonitorInfoA(MonitorFromWindow(s_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongA(s_hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(s_hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
        s_fullscreen = true;
    } else {
        SetWindowLongA(s_hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(s_hwnd, &s_prevPlace);
        SetWindowPos(s_hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        s_fullscreen = false;
    }
    if (g_plat.captured) clip_cursor();
}

double plat_time() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - s_t0.QuadPart) / (double)s_freq.QuadPart;
}
void plat_sleep_ms(int ms) { Sleep(ms); }
void plat_set_title(const char *t) { SetWindowTextA(s_hwnd, t); }

PFN_vkGetInstanceProcAddr plat_vk_loader() {
    return (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(s_vklib, "vkGetInstanceProcAddr");
}
const char *plat_vk_surface_ext() { return "VK_KHR_win32_surface"; }
VkResult plat_vk_create_surface(VkInstance inst, VkSurfaceKHR *out) {
    auto fn = (PFN_vkCreateWin32SurfaceKHR_)plat_vk_loader()(inst, "vkCreateWin32SurfaceKHR");
    if (!fn) return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkWin32SurfaceCreateInfoKHR_ ci = {};
    ci.sType = (VkStructureType)1000009000; // VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR
    ci.hinstance = s_hinst;
    ci.hwnd = s_hwnd;
    return fn(inst, &ci, NULL, out);
}

// ---- audio (waveOut, 4 buffers of 512 frames) ----
static HWAVEOUT s_wo;
static HANDLE s_athread;
static volatile bool s_arun;
static AudioFill s_afill;
enum { ABUF = 4, AFRAMES = 512 };
static WAVEHDR s_hdr[ABUF];
static short s_pcm[ABUF][AFRAMES * 2];
static HANDLE s_aevent;

static DWORD WINAPI audio_thread(LPVOID) {
    float tmp[AFRAMES * 2];
    while (s_arun) {
        for (int i = 0; i < ABUF; i++) {
            if (s_hdr[i].dwFlags & WHDR_DONE || !(s_hdr[i].dwFlags & WHDR_PREPARED)) {
                if (s_hdr[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(s_wo, &s_hdr[i], sizeof(WAVEHDR));
                s_afill(tmp, AFRAMES);
                for (int k = 0; k < AFRAMES * 2; k++) {
                    float v = tmp[k];
                    v = v > 1 ? 1 : (v < -1 ? -1 : v);
                    s_pcm[i][k] = (short)(v * 32000);
                }
                memset(&s_hdr[i], 0, sizeof(WAVEHDR));
                s_hdr[i].lpData = (LPSTR)s_pcm[i];
                s_hdr[i].dwBufferLength = sizeof(s_pcm[i]);
                waveOutPrepareHeader(s_wo, &s_hdr[i], sizeof(WAVEHDR));
                waveOutWrite(s_wo, &s_hdr[i], sizeof(WAVEHDR));
            }
        }
        WaitForSingleObject(s_aevent, 20);
    }
    return 0;
}

bool plat_audio_start(AudioFill fill) {
    s_afill = fill;
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = 44100;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = 44100 * 4;
    s_aevent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (waveOutOpen(&s_wo, WAVE_MAPPER, &f, (DWORD_PTR)s_aevent, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) return false;
    s_arun = true;
    s_athread = CreateThread(NULL, 0, audio_thread, NULL, 0, NULL);
    SetThreadPriority(s_athread, THREAD_PRIORITY_TIME_CRITICAL);
    return true;
}

void plat_audio_stop() {
    if (!s_arun) return;
    s_arun = false;
    SetEvent(s_aevent);
    WaitForSingleObject(s_athread, 1000);
    waveOutReset(s_wo);
    for (int i = 0; i < ABUF; i++)
        if (s_hdr[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(s_wo, &s_hdr[i], sizeof(WAVEHDR));
    waveOutClose(s_wo);
}
#endif
