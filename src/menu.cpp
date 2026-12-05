#include "menu.h"
#include "platform.h"
#include "font.h"
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

Settings g_set = {120.0f, 0.0011f, 2, 5, 0.5f, true, 0.8f, false, "Player", "play.quark.casa", 0, 0};
static const char *CFG = "potark.cfg";

void settings_load() {
    FILE *f = fopen(CFG, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(line, "fov")) g_set.fov = (float)atof(v);
        else if (!strcmp(line, "sens")) g_set.sens = (float)atof(v);
        else if (!strcmp(line, "quality")) g_set.quality = atoi(v);
        else if (!strcmp(line, "bots")) g_set.bots = atoi(v);
        else if (!strcmp(line, "skill")) g_set.skill = (float)atof(v);
        else if (!strcmp(line, "trails")) g_set.trails = atoi(v) != 0;
        else if (!strcmp(line, "volume")) g_set.volume = (float)atof(v);
        else if (!strcmp(line, "fullscreen")) g_set.fullscreen = atoi(v) != 0;
        else if (!strcmp(line, "name")) snprintf(g_set.name, sizeof(g_set.name), "%s", v);
        else if (!strcmp(line, "map")) g_set.map = atoi(v);
        else if (!strcmp(line, "style")) g_set.style = atoi(v) == 1 ? 1 : 0;
        else if (!strcmp(line, "server")) snprintf(g_set.server, sizeof(g_set.server), "%s", v);
    }
    fclose(f);
    if (g_set.quality < 0 || g_set.quality > 3) g_set.quality = 2;
    if (g_set.fov < 60 || g_set.fov > 150) g_set.fov = 120;
    if (g_set.sens < 0.0001f || g_set.sens > 0.01f) g_set.sens = 0.0011f;
    if (g_set.bots < 0 || g_set.bots > 11) g_set.bots = 5;
}

void settings_save() {
    FILE *f = fopen(CFG, "w");
    if (!f) return;
    fprintf(f, "fov=%g\nsens=%g\nquality=%d\nbots=%d\nskill=%g\ntrails=%d\nvolume=%g\nfullscreen=%d\nname=%s\nserver=%s\nmap=%d\nstyle=%d\n",
            g_set.fov, g_set.sens, g_set.quality, g_set.bots, g_set.skill, g_set.trails ? 1 : 0, g_set.volume,
            g_set.fullscreen ? 1 : 0, g_set.name, g_set.server, g_set.map, g_set.style);
    fclose(f);
}

static MenuScreen s_scr = SCR_NONE, s_settingsBack = SCR_MAIN, s_onlineBack = SCR_MAIN;
static int s_sel;
static int s_focus = -1;   // focused text field on the online screen
static char s_status[64];
static float s_blink;
static int s_pickMap;
int menu_picked_map() { return s_pickMap; }

void menu_show(MenuScreen s) {
    if (s == SCR_SETTINGS && s_scr != SCR_SETTINGS && s_scr != SCR_ONLINE) s_settingsBack = s_scr == SCR_NONE ? SCR_MAIN : s_scr;
    if (s == SCR_ONLINE && s_scr != SCR_ONLINE) s_onlineBack = s_scr == SCR_NONE ? SCR_MAIN : s_scr;
    s_scr = s;
    s_sel = 0;
    s_focus = s == SCR_ONLINE ? 0 : -1;
    if (s == SCR_PAUSE) s_pickMap = G.map;
}
MenuScreen menu_screen() { return s_scr; }
void menu_set_status(const char *msg) { snprintf(s_status, sizeof(s_status), "%s", msg); }

// big block letters for the title, built from the HUD font
static void big_text(int row, const char *t) {
    int n = (int)strlen(t);
    int width = n * 6 - 1;
    int col0 = (hud_cols() - width) / 2;
    for (int i = 0; i < n; i++) {
        int g = (unsigned char)t[i] - 32;
        if (g < 0 || g >= 64) continue;
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 5; x++)
                if (FONT5X7[g][y] & (16 >> x)) {
                    char blk[2] = {(char)127, 0};
                    hud_put(col0 + i * 6 + x, row + y, blk, (y + i) % 2 == 0);
                }
    }
}

struct Item {
    char label[96];
    int row;
};

// Draws a centred, clickable list. Returns the index clicked or activated with Enter, or -1.
static int list(Item *items, int n, const Input &in, int mcol, int mrow, bool *hoverLeft = NULL) {
    int hit = -1;
    for (int i = 0; i < n; i++) {
        int len = (int)strlen(items[i].label) + 4;
        int c0 = (hud_cols() - len) / 2;
        bool hover = mrow == items[i].row && mcol >= c0 - 2 && mcol < c0 + len + 2;
        if (hover && (in.mdx != 0 || in.mdy != 0 || in.pressed[K_MOUSE1])) s_sel = i;
        if (hover && in.pressed[K_MOUSE1]) {
            hit = i;
            if (hoverLeft) *hoverLeft = mcol < hud_cols() / 2;
        }
    }
    if (in.pressed[K_UP] || (in.pressed[K_W] && s_focus < 0)) s_sel = (s_sel + n - 1) % n;
    if (in.pressed[K_DOWN] || (in.pressed[K_S] && s_focus < 0)) s_sel = (s_sel + 1) % n;
    if (s_sel >= n) s_sel = n - 1;
    for (int i = 0; i < n; i++) {
        char b[80];
        if (i == s_sel) snprintf(b, sizeof(b), "> %s <", items[i].label);
        else snprintf(b, sizeof(b), "  %s  ", items[i].label);
        hud_center(items[i].row, b, i == s_sel);
    }
    if (in.pressed[K_ENTER] && hit < 0) hit = s_sel;
    return hit;
}

static void edit_field(char *buf, int cap, const Input &in) {
    int n = (int)strlen(buf);
    for (int i = 0; i < in.ntext && n < cap - 1; i++) buf[n++] = in.text[i];
    buf[n] = 0;
    if (in.pressed[K_BACKSPACE] && n > 0) buf[n - 1] = 0;
}

MenuAction menu_frame(const Input &in, int glyph, bool online) {
    if (s_scr == SCR_NONE) return MA_NONE;
    s_blink += 0.016f;
    int mcol = in.mx / (6 * glyph), mrow = in.my / (9 * glyph);
    int rows = hud_rows();
    int top = rows / 2 - 11;
    if (top < 1) top = 1;
    MenuAction act = MA_NONE;
    Item it[12];
    char b[96];

    if (s_scr == SCR_MAIN) {
        big_text(top, "POTARK");
        hud_center(top + 9, "INSTAGIB IN A WRAPPING ROOM");
        snprintf(it[0].label, sizeof(it[0].label), "MAP  < %s >", map_name(g_set.map));
        const char *labels[] = {"PLAY LOCAL", "PLAY ONLINE", "SETTINGS", "QUIT"};
        for (int i = 0; i < 4; i++) snprintf(it[i + 1].label, sizeof(it[0].label), "%s", labels[i]);
        for (int i = 0; i < 5; i++) it[i].row = top + 12 + i * 2 + (i > 0 ? 1 : 0);
        bool left = false;
        int h = list(it, 5, in, mcol, mrow, &left);
        int dir = 0;
        if (h == 0) dir = (in.pressed[K_MOUSE1] && left) ? -1 : 1;
        if (s_sel == 0 && (in.pressed[K_LEFT] || in.pressed[K_A])) dir = -1;
        if (s_sel == 0 && (in.pressed[K_RIGHT] || in.pressed[K_D])) dir = 1;
        if (dir) {
            g_set.map = (g_set.map + dir + map_count()) % map_count();
            settings_save();
            act = MA_MAP_CHANGED;
        }
        snprintf(b, sizeof(b), "(%s)", map_shape(g_set.map));
        hud_center(top + 13, b);
        if (h == 1) act = MA_PLAY_LOCAL;
        if (h == 2 && g_set.server[0]) act = MA_CONNECT;   // straight to the configured server; it picks the map
        if (h == 3) menu_show(SCR_SETTINGS);
        if (h == 4) act = MA_QUIT;
        if (s_status[0]) hud_center(top + 24, s_status, true);
        hud_center(rows - 2, "ARROWS OR MOUSE TO PICK, ENTER OR CLICK TO CHOOSE");
    } else if (s_scr == SCR_PAUSE) {
        big_text(top, "PAUSED");
        snprintf(it[0].label, sizeof(it[0].label), "RESUME");
        snprintf(it[1].label, sizeof(it[0].label), "MAP  < %s >", map_name(s_pickMap));
        snprintf(it[2].label, sizeof(it[0].label), online ? "VOTE FOR %s" : "SWITCH TO %s", map_name(s_pickMap));
        snprintf(it[3].label, sizeof(it[0].label), "SETTINGS");
        snprintf(it[4].label, sizeof(it[0].label), "MAIN MENU");
        snprintf(it[5].label, sizeof(it[0].label), "QUIT");
        for (int i = 0; i < 6; i++) it[i].row = top + 10 + i * 2;
        bool left = false;
        int h = list(it, 6, in, mcol, mrow, &left);
        int dir = 0;
        if (h == 1) dir = (in.pressed[K_MOUSE1] && left) ? -1 : 1;
        if (s_sel == 1 && (in.pressed[K_LEFT] || in.pressed[K_A])) dir = -1;
        if (s_sel == 1 && (in.pressed[K_RIGHT] || in.pressed[K_D])) dir = 1;
        if (dir) s_pickMap = (s_pickMap + dir + map_count()) % map_count();
        if (h == 0 || in.pressed[K_ESC]) act = MA_RESUME;
        if (h == 2) act = online ? MA_VOTE_MAP : MA_SET_MAP;
        if (h == 3) menu_show(SCR_SETTINGS);
        if (h == 4) act = MA_MAIN_MENU;
        if (h == 5) act = MA_QUIT;
        snprintf(b, sizeof(b), "(%s)", map_shape(s_pickMap));
        hud_center(top + 13, b);
        hud_center(top + 23, online ? "A MAJORITY OF PLAYERS CHANGES THE MAP AT ONCE" : "(THE MATCH IS PAUSED)");
    } else if (s_scr == SCR_ONLINE) {
        hud_center(top + 1, "SERVER AND NAME", true);
        bool caret = fmodf(s_blink, 1.0f) < 0.5f;
        snprintf(it[0].label, sizeof(it[0].label), "SERVER  %s%s", g_set.server, s_focus == 0 && caret ? "_" : " ");
        snprintf(it[1].label, sizeof(it[0].label), "NAME    %s%s", g_set.name, s_focus == 1 && caret ? "_" : " ");
        snprintf(it[2].label, sizeof(it[0].label), "CONNECT");
        snprintf(it[3].label, sizeof(it[0].label), "BACK");
        for (int i = 0; i < 4; i++) it[i].row = top + 5 + i * 2 + (i >= 2 ? 1 : 0);
        if (in.pressed[K_TAB]) { s_focus = (s_focus + 1) % 2; s_sel = s_focus; }
        int prevSel = s_sel;
        int h = list(it, 4, in, mcol, mrow);
        if (s_sel != prevSel) s_focus = s_sel < 2 ? s_sel : -1;
        if (h == 0 || h == 1) {
            s_focus = h;
            if (in.pressed[K_ENTER]) h = 2;   // Enter in a field connects
        }
        if (s_focus == 0) edit_field(g_set.server, sizeof(g_set.server), in);
        if (s_focus == 1) edit_field(g_set.name, sizeof(g_set.name), in);
        if (h == 2 && g_set.server[0]) { settings_save(); act = MA_CONNECT; }
        if (h == 3 || in.pressed[K_ESC]) { settings_save(); menu_show(s_onlineBack); }
        hud_center(top + 16, "HOST OR HOST:PORT (DEFAULT PORT 27600)");
        if (s_status[0]) hud_center(top + 18, s_status, true);
    } else if (s_scr == SCR_SETTINGS) {
        hud_center(top + 1, "SETTINGS", true);
        static const char *QN[4] = {"LOW (50%)", "MEDIUM (75%)", "HIGH (100%)", "ULTRA (150%)"};
        int n = 0;
        snprintf(it[n++].label, sizeof(it[0].label), "STYLE           %s", g_set.style ? "PSX (640X360)" : "BRYCE");
        snprintf(it[n++].label, sizeof(it[0].label), "FIELD OF VIEW   %3.0f", g_set.fov);
        snprintf(it[n++].label, sizeof(it[0].label), "SENSITIVITY     %.4f", g_set.sens);
        snprintf(it[n++].label, sizeof(it[0].label), "QUALITY         %s", QN[g_set.quality]);
        snprintf(it[n++].label, sizeof(it[0].label), "BOTS            %d", g_set.bots);
        snprintf(it[n++].label, sizeof(it[0].label), "BOT SKILL       %.1f", g_set.skill);
        snprintf(it[n++].label, sizeof(it[0].label), "RAIL TRAILS     %s", g_set.trails ? "ON" : "OFF");
        snprintf(it[n++].label, sizeof(it[0].label), "VOLUME          %d%%", (int)(g_set.volume * 100 + 0.5f));
        snprintf(it[n++].label, sizeof(it[0].label), "FULLSCREEN      %s", g_set.fullscreen ? "ON" : "OFF");
        snprintf(it[n++].label, sizeof(it[0].label), "SERVER          %s", g_set.server);
        snprintf(it[n++].label, sizeof(it[0].label), "BACK");
        for (int i = 0; i < n; i++) it[i].row = top + 3 + i * 2 - (i > 0 ? 0 : 0);
        bool left = false;
        int h = list(it, n, in, mcol, mrow, &left);
        int dir = 0;
        if (h >= 0 && h < n - 1) dir = left ? -1 : 1;
        if (h >= 0 && in.pressed[K_ENTER]) dir = 1;
        if (in.pressed[K_LEFT] || in.pressed[K_A]) { h = s_sel; dir = -1; }
        if (in.pressed[K_RIGHT] || in.pressed[K_D]) { h = s_sel; dir = 1; }
        if (in.wheel != 0 && h < 0 && s_sel < n - 1) { h = s_sel; dir = in.wheel > 0 ? 1 : -1; }
        if (h == 9 && (in.pressed[K_MOUSE1] || in.pressed[K_ENTER])) { menu_show(SCR_ONLINE); return act; }
        bool changed = dir != 0 && h >= 0 && h < n - 2;
        if (changed) {
            switch (h) {
            case 0: g_set.style ^= 1; break;
            case 1: g_set.fov = fminf(fmaxf(g_set.fov + 5 * dir, 60), 150); break;
            case 2: g_set.sens = fminf(fmaxf(g_set.sens + 0.0001f * dir, 0.0002f), 0.0050f); break;
            case 3: g_set.quality = (g_set.quality + dir + 4) % 4; break;
            case 4: g_set.bots = (g_set.bots + dir + 12) % 12; break;
            case 5: g_set.skill = fminf(fmaxf(g_set.skill + 0.1f * dir, 0.0f), 1.0f); break;
            case 6: g_set.trails = !g_set.trails; break;
            case 7: g_set.volume = fminf(fmaxf(g_set.volume + 0.1f * dir, 0.0f), 1.0f); break;
            case 8: g_set.fullscreen = !g_set.fullscreen; plat_toggle_fullscreen(); break;
            case 9: break;
            }
            settings_save();
        }
        if (h == n - 1 || in.pressed[K_ESC]) { settings_save(); menu_show(s_settingsBack); }
        snprintf(b, sizeof(b), "CLICK THE LEFT OR RIGHT HALF, OR USE LEFT/RIGHT, TO CHANGE A VALUE");
        hud_center(top + 3 + n * 2, b);
        hud_center(top + 4 + n * 2, "BOT SETTINGS APPLY TO THE NEXT LOCAL MATCH");
    }
    return act;
}
