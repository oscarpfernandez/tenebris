#include "hud.h"

#include <cmath>
#include <cstring>
#include <map>

#include "actor.h"
#include "console.h"
#include "defs.h"
#include "game.h"
#include "gfx.h"
#include "player.h"
#include "render.h"

namespace {

// 5x7 bitmap font (original), '#' = set.
struct Glyph {
    char c;
    const char* rows[7];
};
const Glyph kGlyphs[] = {
    {'!', {"  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "     ", "  #  "}},
    {'"', {" # # ", " # # ", "     ", "     ", "     ", "     ", "     "}},
    {'%', {"##  #", "##  #", "   # ", "  #  ", " #   ", "#  ##", "#  ##"}},
    {'\'', {"  #  ", "  #  ", "     ", "     ", "     ", "     ", "     "}},
    {'(', {"   # ", "  #  ", " #   ", " #   ", " #   ", "  #  ", "   # "}},
    {')', {" #   ", "  #  ", "   # ", "   # ", "   # ", "  #  ", " #   "}},
    {'*', {"     ", "  #  ", "# # #", " ### ", "# # #", "  #  ", "     "}},
    {'+', {"     ", "  #  ", "  #  ", "#####", "  #  ", "  #  ", "     "}},
    {',', {"     ", "     ", "     ", "     ", "  ## ", "   # ", "  #  "}},
    {'-', {"     ", "     ", "     ", "#####", "     ", "     ", "     "}},
    {'.', {"     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "}},
    {'/', {"    #", "    #", "   # ", "  #  ", " #   ", "#    ", "#    "}},
    {'0', {" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "}},
    {'1', {"  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'2', {" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"}},
    {'3', {"#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "}},
    {'4', {"   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "}},
    {'5', {"#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "}},
    {'6', {"  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "}},
    {'7', {"#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "}},
    {'8', {" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "}},
    {'9', {" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "}},
    {':', {"     ", " ##  ", " ##  ", "     ", " ##  ", " ##  ", "     "}},
    {';', {"     ", " ##  ", " ##  ", "     ", " ##  ", "  #  ", " #   "}},
    {'<', {"   # ", "  #  ", " #   ", "#    ", " #   ", "  #  ", "   # "}},
    {'=', {"     ", "     ", "#####", "     ", "#####", "     ", "     "}},
    {'>', {" #   ", "  #  ", "   # ", "    #", "   # ", "  #  ", " #   "}},
    {'?', {" ### ", "#   #", "    #", "   # ", "  #  ", "     ", "  #  "}},
    {'A', {" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'B', {"#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "}},
    {'C', {" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "}},
    {'D', {"#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "}},
    {'E', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"}},
    {'F', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "}},
    {'G', {" ### ", "#   #", "#    ", "# ###", "#   #", "#   #", " ####"}},
    {'H', {"#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'I', {" ### ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'J', {"  ###", "   # ", "   # ", "   # ", "   # ", "#  # ", " ##  "}},
    {'K', {"#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"}},
    {'L', {"#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"}},
    {'M', {"#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"}},
    {'N', {"#   #", "#   #", "##  #", "# # #", "#  ##", "#   #", "#   #"}},
    {'O', {" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'P', {"#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "}},
    {'Q', {" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"}},
    {'R', {"#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"}},
    {'S', {" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "}},
    {'T', {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'U', {"#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'V', {"#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "}},
    {'W', {"#   #", "#   #", "#   #", "# # #", "# # #", "# # #", " # # "}},
    {'X', {"#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"}},
    {'Y', {"#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'Z', {"#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"}},
    {'[', {" ### ", " #   ", " #   ", " #   ", " #   ", " #   ", " ### "}},
    {']', {" ### ", "   # ", "   # ", "   # ", "   # ", "   # ", " ### "}},
    {'_', {"     ", "     ", "     ", "     ", "     ", "     ", "#####"}},
};

uint8_t s_font[128][7];
std::map<int, uint8_t> s_colors;

uint8_t C(int r, int g, int b) { return hudColor(r, g, b); }

void drawGlyph(int x, int y, char ch, uint8_t color, int scale) {
    unsigned c = (unsigned char)toupper((unsigned char)ch);
    if (c >= 128) return;
    Renderer& R = g_render;
    for (int row = 0; row < 7; ++row) {
        uint8_t bits = s_font[c][row];
        if (!bits) continue;
        for (int col = 0; col < 5; ++col)
            if (bits & (0x10 >> col)) R.fillRect(x + col * scale, y + row * scale, scale, scale, color);
    }
}

void drawLine(int x0, int y0, int x1, int y1, uint8_t color) {
    int W = g_render.width(), H = g_render.height();
    // Cohen-Sutherland style trivial rejection, then Bresenham with per-pixel clipping
    if ((x0 < 0 && x1 < 0) || (y0 < 0 && y1 < 0) || (x0 >= W && x1 >= W) || (y0 >= H && y1 >= H)) return;
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    uint8_t* px = g_render.pixels();
    for (int guard = 0; guard < 8192; ++guard) {
        if (x0 >= 0 && y0 >= 0 && x0 < W && y0 < H) px[(size_t)y0 * W + x0] = color;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void darkRect(int x, int y, int w, int h, int level) {
    int W = g_render.width(), H = g_render.height();
    const uint8_t* cm = g_gfx.colormap(level);
    uint8_t* px = g_render.pixels();
    for (int yy = std::max(0, y); yy < std::min(H, y + h); ++yy)
        for (int xx = std::max(0, x); xx < std::min(W, x + w); ++xx) px[(size_t)yy * W + xx] = cm[px[(size_t)yy * W + xx]];
}

int unit() { return std::max(1, g_render.height() / 200); }

}  // namespace

void hudInit() {
    memset(s_font, 0, sizeof(s_font));
    for (const Glyph& g : kGlyphs) {
        for (int r = 0; r < 7; ++r) {
            uint8_t bits = 0;
            for (int c = 0; c < 5; ++c)
                if (g.rows[r][c] == '#') bits |= 0x10 >> c;
            s_font[(unsigned char)g.c][r] = bits;
        }
    }
    s_colors.clear();
}

uint8_t hudColor(int r, int g, int b) {
    int key = (r << 16) | (g << 8) | b;
    auto it = s_colors.find(key);
    if (it != s_colors.end()) return it->second;
    uint8_t c = (uint8_t)g_gfx.nearestColor(r, g, b);
    s_colors[key] = c;
    return c;
}

int textWidth(const std::string& s, int scale) { return (int)s.size() * 6 * scale - (s.empty() ? 0 : scale); }

void drawText(int x, int y, const std::string& s, uint8_t color, int scale, bool shadow) {
    if (shadow) {
        uint8_t sh = C(0, 0, 0);
        for (size_t i = 0; i < s.size(); ++i) drawGlyph(x + (int)i * 6 * scale + scale, y + scale, s[i], sh, scale);
    }
    for (size_t i = 0; i < s.size(); ++i) drawGlyph(x + (int)i * 6 * scale, y, s[i], color, scale);
}

void drawTextCentered(int y, const std::string& s, uint8_t color, int scale) {
    drawText((g_render.width() - textWidth(s, scale)) / 2, y, s, color, scale);
}

void drawHUD(const Player& p) {
    int u = unit();
    int W = g_render.width(), H = g_render.height();
    int big = 2 * u, small = u;
    uint8_t label = C(170, 170, 160), white = C(235, 235, 225);
    int by = H - 22 * u;
    // left panel: health + armor
    darkRect(2 * u, by - 2 * u, 112 * u, 21 * u, 20);
    uint8_t hc = p.health > 50 ? C(120, 220, 120) : p.health > 25 ? C(240, 200, 60) : C(240, 60, 50);
    drawText(6 * u, by, "HEALTH", label, small);
    drawText(6 * u, by + 8 * u, std::to_string(p.health) + "%", hc, big);
    drawText(62 * u, by, "ARMOR", label, small);
    uint8_t ac = p.armortype == 2 ? C(110, 150, 255) : C(150, 200, 150);
    drawText(62 * u, by + 8 * u, std::to_string(p.armorpoints) + "%", p.armorpoints ? ac : label, big);
    // right panel: weapon + ammo
    const WeaponDef* w = (p.readyWeapon >= 0 && p.readyWeapon < (int)g_defs.weapons.size())
                             ? g_defs.weapons[p.readyWeapon].get() : nullptr;
    darkRect(W - 98 * u, by - 2 * u, 96 * u, 21 * u, 20);
    if (w) {
        std::string wn = w->name;
        for (auto& c : wn) c = (char)toupper((unsigned char)c);
        drawText(W - 6 * u - textWidth(wn, small), by, wn, label, small);
        std::string am = w->ammoType >= 0
                             ? std::to_string(p.ammo[w->ammoType]) + "/" + std::to_string(p.maxammo[w->ammoType])
                             : "--";
        drawText(W - 6 * u - textWidth(am, big), by + 8 * u, am, white, big);
    }
    // keys, above the right panel
    const int kc[3][3] = {{60, 110, 255}, {250, 220, 40}, {240, 50, 40}};
    for (int k = 0; k < NUMKEYS; ++k) {
        if (!p.keys[k]) continue;
        int kx = W - 14 * u - k * 12 * u;
        g_render.fillRect(kx, by - 12 * u, 9 * u, 6 * u, C(kc[k][0], kc[k][1], kc[k][2]));
        g_render.fillRect(kx + 1 * u, by - 11 * u, 2 * u, 4 * u, C(20, 20, 20));
    }
    // message
    if (!p.message.empty() && !console::isOpen()) drawText(4 * u, 4 * u, p.message, C(240, 230, 180), u);
    // crosshair
    uint8_t ch = C(200, 230, 200);
    int cx = W / 2, cy = H / 2;
    g_render.fillRect(cx - 3 * u, cy, 2 * u, std::max(1, u / 2 + 1), ch);
    g_render.fillRect(cx + u + u / 2, cy, 2 * u, std::max(1, u / 2 + 1), ch);
}

void drawAutomap(const Player& p, double vxp, double vyp, double angle, double scale) {
    int W = g_render.width(), H = g_render.height();
    g_render.fillRect(0, 0, W, H, C(8, 8, 12));
    auto tx = [&](double x) { return (int)std::lround(W / 2 + (x - vxp) * scale); };
    auto ty = [&](double y) { return (int)std::lround(H / 2 - (y - vyp) * scale); };
    uint8_t cWall = C(200, 60, 50), cFloor = C(160, 110, 60), cCeil = C(210, 200, 70), cSecret = C(200, 70, 200),
            cGray = C(70, 70, 70);
    for (const Line& l : g_level.lines) {
        if (!(l.flags & ML_MAPPED) || (l.flags & ML_DONTDRAW)) continue;
        uint8_t c;
        if (!l.back) c = cWall;
        else if (l.flags & ML_SECRET) c = cWall;
        else if (l.back->floorH != l.front->floorH) c = cFloor;
        else if (l.back->ceilH != l.front->ceilH) c = cCeil;
        else continue;
        if (l.special == 1 || l.special == 26 || l.special == 27 || l.special == 28) c = cCeil;
        (void)cSecret;
        (void)cGray;
        drawLine(tx(l.v1->x), ty(l.v1->y), tx(l.v2->x), ty(l.v2->y), c);
    }
    // player arrow
    const double pts[4][2] = {{16, 0}, {-12, 9}, {-6, 0}, {-12, -9}};
    double ca = std::cos(angle), sa = std::sin(angle);
    int px[4], py[4];
    for (int i = 0; i < 4; ++i) {
        double wx = vxp + (pts[i][0] * ca - pts[i][1] * sa) * 2.5;
        double wy = vyp + (pts[i][0] * sa + pts[i][1] * ca) * 2.5;
        px[i] = tx(wx);
        py[i] = ty(wy);
    }
    uint8_t cp = C(240, 240, 240);
    for (int i = 0; i < 4; ++i) drawLine(px[i], py[i], px[(i + 1) % 4], py[(i + 1) % 4], cp);
    int u = unit();
    drawText(4 * u, H - 34 * u, g_game.mapName, C(200, 200, 200), u);
    (void)p;
}

void drawTitleScreen(int tics) {
    int W = g_render.width(), H = g_render.height();
    const Patch* tp = g_gfx.patchByName("TITLEPIC");
    if (tp) {
        g_render.drawPatchVirtual(tp, 0, 0, nullptr, false);
    } else {
        g_render.fillRect(0, 0, W, H, C(10, 8, 12));
        drawTextCentered(H / 3, "TENEBRIS", C(200, 60, 40), 6 * unit());
    }
    int u = unit();
    if ((tics / 18) % 2 == 0) drawTextCentered(H - 46 * u, "PRESS ENTER", C(240, 220, 160), 2 * u);
    drawTextCentered(H - 28 * u, "ESC: MENU    TAB: CONSOLE", C(170, 170, 170), u);
}

void drawIntermission(const IntermissionInfo& in, int tics) {
    int W = g_render.width(), H = g_render.height();
    const Patch* tp = g_gfx.patchByName("INTERPIC");
    if (!tp) tp = g_gfx.patchByName("TITLEPIC");
    if (tp) g_render.drawPatchVirtual(tp, 0, 0, nullptr, false);
    else g_render.fillRect(0, 0, W, H, C(10, 10, 14));
    darkRect(0, 0, W, H, 20);
    int u = unit();
    uint8_t title = C(230, 90, 60), label = C(220, 220, 210), val = C(250, 220, 120);
    drawTextCentered(24 * u, in.map + " COMPLETE", title, 3 * u);
    auto pct = [](int a, int b) { return b ? a * 100 / b : 100; };
    int reveal = tics / 12;
    struct Row { std::string name, value; };
    char timebuf[32];
    int secs = in.tics / TICRATE;
    snprintf(timebuf, sizeof timebuf, "%d:%02d", secs / 60, secs % 60);
    Row rows[] = {{"KILLS", std::to_string(pct(in.kills, in.totalKills)) + "%"},
                  {"ITEMS", std::to_string(pct(in.items, in.totalItems)) + "%"},
                  {"SECRETS", std::to_string(pct(in.secrets, in.totalSecrets)) + "%"},
                  {"TIME", timebuf}};
    for (int i = 0; i < 4 && i <= reveal; ++i) {
        int y = (62 + i * 22) * u;
        drawText(W / 2 - 90 * u, y, rows[i].name, label, 2 * u);
        drawText(W / 2 + 90 * u - textWidth(rows[i].value, 2 * u), y, rows[i].value, val, 2 * u);
    }
    if (!in.next.empty() && reveal > 4) drawTextCentered(160 * u, "NEXT: " + in.next, label, u * 2);
    if ((tics / 18) % 2 == 0 && reveal > 4) drawTextCentered(182 * u, "PRESS ENTER", C(200, 200, 200), u);
}

void drawVictory(int tics) {
    int W = g_render.width(), H = g_render.height();
    const Patch* tp = g_gfx.patchByName("TITLEPIC");
    if (tp) g_render.drawPatchVirtual(tp, 0, 0, nullptr, false);
    else g_render.fillRect(0, 0, W, H, 0);
    darkRect(0, 0, W, H, 22);
    int u = unit();
    drawTextCentered(60 * u, "RELAY STATION SECURED", C(230, 90, 60), 3 * u);
    drawTextCentered(95 * u, "YOU HAVE COMPLETED THE DEMO", C(230, 230, 220), 2 * u);
    drawTextCentered(115 * u, "THANKS FOR PLAYING", C(230, 230, 220), 2 * u);
    if ((tics / 18) % 2 == 0) drawTextCentered(170 * u, "PRESS ENTER", C(200, 200, 200), u);
}

void drawMenu(const Menu& m) {
    int u = unit();
    int H = g_render.height();
    darkRect(0, 0, g_render.width(), H, 18);
    drawTextCentered(30 * u, m.title, C(230, 90, 60), 3 * u);
    for (size_t i = 0; i < m.items.size(); ++i) {
        std::string s = m.items[i].label();
        bool sel = (int)i == m.selected;
        if (sel) s = "> " + s + " <";
        int step = m.items.size() > 8 ? 13 : 16;
        drawTextCentered((64 + (int)i * step) * u, s, sel ? C(250, 220, 120) : C(200, 200, 190), 2 * u);
    }
    if (!m.status.empty()) drawTextCentered(H - 26 * u, m.status, C(240, 120, 90), u);
    drawTextCentered(H - 12 * u, "ARROWS: SELECT   ENTER: CHOOSE   ESC: BACK", C(140, 140, 140), u);
}

void drawConsole(const std::vector<std::string>& lines, const std::string& input, int tics) {
    int u = unit();
    int W = g_render.width();
    const int rows = 9;
    int lineH = 9 * u;
    int h = (rows + 1) * lineH + 6 * u;
    darkRect(0, 0, W, h, 26);
    g_render.fillRect(0, h, W, std::max(1, u / 2 + 1), C(200, 80, 50));
    int first = std::max(0, (int)lines.size() - rows);
    int y = 3 * u;
    for (int i = first; i < (int)lines.size(); ++i, y += lineH) {
        bool echo = lines[i].size() > 1 && lines[i][0] == '>';
        drawText(4 * u, y, lines[i], echo ? C(150, 150, 140) : C(230, 225, 200), u, false);
    }
    y = 3 * u + rows * lineH;
    std::string prompt = "> " + input + (((tics / 8) % 2) ? "_" : " ");
    drawText(4 * u, y, prompt, C(250, 220, 120), u, false);
}
