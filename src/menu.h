// Main menu, online join screen, settings and pause menu, drawn with the HUD text grid.
#pragma once
#include "input.h"

struct Settings {
    float fov;        // horizontal, degrees
    float sens;       // radians per mouse count
    int quality;      // 0 low (50%), 1 medium (75%), 2 high (100%), 3 ultra (150%)
    int bots;
    float skill;
    bool trails;
    float volume;     // 0..1
    bool fullscreen;
    char name[16];
    char server[64];
    int map;
    int style;        // 0 Bryce (ray traced), 1 PSX
};
extern Settings g_set;
void settings_load();
void settings_save();

enum MenuScreen { SCR_NONE, SCR_MAIN, SCR_ONLINE, SCR_SETTINGS, SCR_PAUSE };
enum MenuAction { MA_NONE, MA_PLAY_LOCAL, MA_CONNECT, MA_RESUME, MA_MAIN_MENU, MA_QUIT, MA_MAP_CHANGED, MA_SET_MAP, MA_VOTE_MAP };

void menu_show(MenuScreen s);
MenuScreen menu_screen();
void menu_set_status(const char *msg);
int menu_picked_map();   // the map chosen on the pause screen
// Draws the open screen into the HUD grid and handles input. glyph = HUD glyph scale in pixels.
MenuAction menu_frame(const Input &in, int glyph, bool online);

// HUD text grid (main.cpp)
void hud_put(int col, int row, const char *t, bool alt = false);
void hud_center(int row, const char *t, bool alt = false);
int hud_cols();
int hud_rows();
