// 2D overlays: built-in font, HUD, automap, menus, title / intermission screens.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct Player;

void hudInit();
uint8_t hudColor(int r, int g, int b);  // nearest palette entry (cached)

// Text in framebuffer pixels; scale = pixel size of one font dot.
void drawText(int x, int y, const std::string& s, uint8_t color, int scale, bool shadow = true);
int textWidth(const std::string& s, int scale);
void drawTextCentered(int y, const std::string& s, uint8_t color, int scale);

void drawHUD(const Player& p);
void drawAutomap(const Player& p, double viewx, double viewy, double angle, double scale);
void drawTitleScreen(int tics);

struct IntermissionInfo {
    std::string map, next;
    int kills, totalKills, items, totalItems, secrets, totalSecrets, tics;
};
void drawIntermission(const IntermissionInfo& info, int tics);
void drawVictory(int tics);

struct MenuItem {
    std::function<std::string()> label;
    std::function<void(int dir)> activate;  // dir: 0 = enter, -1/+1 = left/right
};
struct Menu {
    std::string title;
    std::vector<MenuItem> items;
    int selected = 0;
    std::string status;  // feedback line (e.g. "Slot is empty")
};
void drawMenu(const Menu& m);
void drawConsole(const std::vector<std::string>& lines, const std::string& input, int tics);
