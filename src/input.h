// Keyboard / mouse state shared by the platform layers and the game (no platform headers here).
#pragma once

enum Key {
    K_NONE = 0,
    K_W, K_A, K_S, K_D, K_Q, K_E, K_R, K_F, K_SPACE, K_CTRL, K_SHIFT, K_TAB, K_ESC, K_ENTER,
    K_F1, K_F2, K_F3, K_F11, K_1, K_2, K_3, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_C, K_V,
    K_BACKSPACE, K_MOUSE1, K_MOUSE2, K_COUNT
};

struct Input {
    bool down[K_COUNT];
    bool pressed[K_COUNT];   // went down this frame
    float mdx, mdy;          // raw mouse delta this frame (pixels / counts)
    float wheel;
    int mx, my;              // cursor position in the window (pixels)
    char text[32];           // printable characters typed this frame
    int ntext;
};

