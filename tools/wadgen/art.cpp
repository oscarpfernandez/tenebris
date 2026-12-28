#include "art.h"

#include <algorithm>
#include <cstring>

#include "../../src/common/png.h"
#include "gen.h"

namespace art {

// ============================================================================
// Palette
// ============================================================================
namespace {

struct Key {
    float pos;
    float r, g, b;
};

// Each ramp: key colours along shade 0 (bright) .. 15 (dark).
const std::vector<std::vector<Key>> kRamps = {
    /* GRAY   */ {{0, 255, 255, 255}, {15, 0, 0, 0}},
    /* BROWN  */ {{0, 236, 204, 158}, {6, 142, 98, 58}, {15, 22, 14, 8}},
    /* RED    */ {{0, 255, 158, 136}, {5, 206, 34, 22}, {15, 36, 2, 2}},
    /* ORANGE */ {{0, 255, 218, 152}, {5, 236, 132, 32}, {15, 46, 18, 2}},
    /* YELLOW */ {{0, 255, 255, 206}, {5, 236, 206, 56}, {15, 50, 38, 2}},
    /* GREEN  */ {{0, 204, 255, 176}, {6, 62, 190, 44}, {15, 2, 28, 2}},
    /* OLIVE  */ {{0, 216, 216, 164}, {6, 116, 122, 62}, {15, 18, 20, 8}},
    /* TEAL   */ {{0, 204, 255, 250}, {6, 32, 176, 176}, {15, 2, 24, 28}},
    /* BLUE   */ {{0, 196, 214, 255}, {6, 54, 92, 232}, {15, 2, 6, 40}},
    /* PURPLE */ {{0, 246, 194, 255}, {6, 152, 62, 192}, {15, 22, 2, 34}},
    /* MAGENTA*/ {{0, 255, 214, 246}, {5, 242, 58, 178}, {10, 128, 12, 98}, {15, 26, 2, 22}},
    /* STEEL  */ {{0, 226, 236, 246}, {7, 106, 122, 142}, {15, 12, 16, 22}},
    /* RUST   */ {{0, 246, 182, 132}, {6, 162, 82, 40}, {15, 28, 10, 4}},
    /* BONE   */ {{0, 255, 248, 226}, {6, 196, 176, 136}, {15, 34, 28, 18}},
    /* HOT    */ {{0, 255, 255, 240}, {3, 255, 236, 112}, {7, 255, 142, 22}, {11, 190, 42, 2}, {15, 52, 6, 2}},
    /* NIGHT  */ {{0, 172, 162, 222}, {7, 62, 52, 112}, {15, 6, 4, 16}},
};

RGB evalRamp(int ramp, float s) {
    const auto& k = kRamps[ramp];
    if (s <= k.front().pos) return RGB(k.front().r, k.front().g, k.front().b);
    for (size_t i = 1; i < k.size(); ++i) {
        if (s <= k[i].pos) {
            float t = (s - k[i - 1].pos) / (k[i].pos - k[i - 1].pos);
            RGB a(k[i - 1].r, k[i - 1].g, k[i - 1].b), b(k[i].r, k[i].g, k[i].b);
            return mix(a, b, t);
        }
    }
    return RGB(k.back().r, k.back().g, k.back().b);
}

uint8_t g_pal[768];
bool g_palReady = false;
std::vector<int16_t> g_cache;  // 6 bits per channel

void buildPalette() {
    for (int r = 0; r < 16; ++r)
        for (int s = 0; s < 16; ++s) {
            RGB c = evalRamp(r, (float)s);
            int i = r * 16 + s;
            g_pal[i * 3 + 0] = (uint8_t)clampf(std::round(c.r), 0, 255);
            g_pal[i * 3 + 1] = (uint8_t)clampf(std::round(c.g), 0, 255);
            g_pal[i * 3 + 2] = (uint8_t)clampf(std::round(c.b), 0, 255);
        }
    g_palReady = true;
    g_cache.assign(64 * 64 * 64, -1);
}

}  // namespace

const uint8_t* palette() {
    if (!g_palReady) buildPalette();
    return g_pal;
}

RGB palColor(int i) {
    const uint8_t* p = palette();
    return RGB(p[i * 3], p[i * 3 + 1], p[i * 3 + 2]);
}

RGB rampColor(int ramp, float shade) { return evalRamp(ramp, clampf(shade, 0, 15)); }

int nearestExact(RGB c) {
    const uint8_t* p = palette();
    int best = 0;
    float bd = 1e30f;
    for (int i = 0; i < 256; ++i) {
        float rm = (c.r + p[i * 3]) * 0.5f;
        float dr = c.r - p[i * 3], dg = c.g - p[i * 3 + 1], db = c.b - p[i * 3 + 2];
        // "redmean" weighted distance
        float d = (2 + rm / 256) * dr * dr + 4 * dg * dg + (2 + (255 - rm) / 256) * db * db;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

int nearest(RGB c) {
    palette();
    int r = (int)clampf(c.r, 0, 255) >> 2, g = (int)clampf(c.g, 0, 255) >> 2, b = (int)clampf(c.b, 0, 255) >> 2;
    int key = (r << 12) | (g << 6) | b;
    int16_t& e = g_cache[key];
    if (e < 0) e = (int16_t)nearestExact(RGB(r * 4 + 2.f, g * 4 + 2.f, b * 4 + 2.f));
    return e;
}

// ============================================================================
// Images
// ============================================================================
void Image::blit(const Image& src, int dx, int dy) {
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            int v = src.get(x, y);
            if (v >= 0) set(dx + x, dy + y, v);
        }
}

bool Image::bounds(int& x0, int& y0, int& x1, int& y1) const {
    x0 = w; y0 = h; x1 = -1; y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (px[(size_t)y * w + x] >= 0) {
                x0 = std::min(x0, x); x1 = std::max(x1, x);
                y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
    return x1 >= 0;
}

Image Image::crop(int x0, int y0, int x1, int y1) const {
    Image out(x1 - x0 + 1, y1 - y0 + 1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) out.set(x - x0, y - y0, get(x, y));
    return out;
}

Image ImageRGB::quantize(float dither) const {
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    Image out(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            size_t i = (size_t)y * w + x;
            if (!alpha[i]) continue;
            RGB c = px[i];
            if (dither > 0) {
                float d = ((bayer[y & 3][x & 3] + 0.5f) / 16.f - 0.5f) * dither;
                c = c + RGB(d, d, d);
            }
            out.px[i] = (int16_t)nearest(c);
        }
    return out;
}

// ============================================================================
// Noise
// ============================================================================
uint32_t hash3(int x, int y, int z) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return h;
}

float hashf(int x, int y, int seed) { return (hash3(x, y, seed) & 0xFFFFFF) / 16777216.f; }

static inline int wrapi(int v, int p) { return p > 0 ? ((v % p) + p) % p : v; }

float vnoise(float x, float y, int px, int py, int seed) {
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int x0 = wrapi(ix, px), x1 = wrapi(ix + 1, px), y0 = wrapi(iy, py), y1 = wrapi(iy + 1, py);
    float a = hashf(x0, y0, seed), b = hashf(x1, y0, seed), c = hashf(x0, y1, seed), d = hashf(x1, y1, seed);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

float fbm(float px, float py, int w, int h, int cx, int cy, int oct, int seed, float gain) {
    float sum = 0, amp = 1, norm = 0;
    for (int o = 0; o < oct; ++o) {
        int ncx = cx << o, ncy = cy << o;
        sum += amp * vnoise(px * ncx / w, py * ncy / h, ncx, ncy, seed + o * 131);
        norm += amp;
        amp *= gain;
    }
    return sum / norm;
}

// ============================================================================
// Lump encoding
// ============================================================================
std::vector<uint8_t> encodePatch(const Image& img, int leftOffset, int topOffset) {
    ByteWriter w;
    w.s16(img.w);
    w.s16(img.h);
    w.s16(leftOffset);
    w.s16(topOffset);
    size_t colTable = w.size();
    for (int x = 0; x < img.w; ++x) w.s32(0);
    for (int x = 0; x < img.w; ++x) {
        uint32_t ofs = (uint32_t)w.size();
        for (int i = 0; i < 4; ++i) w.d[colTable + x * 4 + i] = (uint8_t)(ofs >> (8 * i));
        int y = 0;
        while (y < img.h) {
            if (img.get(x, y) < 0) { ++y; continue; }
            int start = y;
            while (y < img.h && img.get(x, y) >= 0 && y - start < 128) ++y;
            w.u8(start);
            w.u8(y - start);
            w.u8(0);
            for (int k = start; k < y; ++k) w.u8(img.get(x, k));
            w.u8(0);
        }
        w.u8(0xFF);
    }
    return w.d;
}

std::vector<uint8_t> encodeFlat(const Image& img) {
    std::vector<uint8_t> d(4096, 0);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int v = img.get(x, y);
            d[y * 64 + x] = (uint8_t)(v < 0 ? 0 : v);
        }
    return d;
}

// ============================================================================
// Font
// ============================================================================
namespace {
struct Glyph {
    char c;
    const char* rows[7];
};
const Glyph kFont[] = {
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
    {'-', {"     ", "     ", "     ", "#####", "     ", "     ", "     "}},
    {'.', {"     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "}},
    {',', {"     ", "     ", "     ", "     ", " ##  ", "  #  ", " #   "}},
    {'!', {"  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "     ", "  #  "}},
    {'?', {" ### ", "#   #", "    #", "   # ", "  #  ", "     ", "  #  "}},
    {':', {"     ", " ##  ", " ##  ", "     ", " ##  ", " ##  ", "     "}},
    {'/', {"    #", "    #", "   # ", "  #  ", " #   ", "#    ", "#    "}},
    {'%', {"##  #", "##  #", "   # ", "  #  ", " #   ", "#  ##", "#  ##"}},
    {'\'', {"  #  ", "  #  ", " #   ", "     ", "     ", "     ", "     "}},
    {'_', {"     ", "     ", "     ", "     ", "     ", "     ", "#####"}},
};
}  // namespace

const char* const* glyph(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (const auto& g : kFont)
        if (g.c == c) return g.rows;
    return nullptr;
}

int textWidth(const std::string& s, int scale) { return s.empty() ? 0 : ((int)s.size() * 6 - 1) * scale; }

void drawText(Image& img, int x, int y, const std::string& s, int colour, int scale) {
    for (size_t i = 0; i < s.size(); ++i) {
        const char* const* g = glyph(s[i]);
        if (g)
            for (int r = 0; r < 7; ++r)
                for (int c = 0; c < 5; ++c)
                    if (g[r][c] == '#')
                        for (int sy = 0; sy < scale; ++sy)
                            for (int sx = 0; sx < scale; ++sx)
                                img.set(x + (int)i * 6 * scale + c * scale + sx, y + r * scale + sy, colour);
    }
}

// ============================================================================
// Previews
// ============================================================================
bool previewEnabled() { return !g_previewDir.empty(); }

static void writeImagePNG(const std::string& name, const Image& img, int scale) {
    const uint8_t* pal = palette();
    int W = img.w * scale, H = img.h * scale;
    std::vector<uint8_t> rgb((size_t)W * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            int v = img.get(x / scale, y / scale);
            uint8_t* o = &rgb[((size_t)y * W + x) * 3];
            if (v < 0) {
                uint8_t c = (((x / 4) + (y / 4)) & 1) ? 40 : 56;
                o[0] = c; o[1] = c; o[2] = (uint8_t)(c + 8);
            } else {
                o[0] = pal[v * 3]; o[1] = pal[v * 3 + 1]; o[2] = pal[v * 3 + 2];
            }
        }
    writePNG(g_previewDir + "/" + name + ".png", W, H, rgb.data());
}

void savePreview(const std::string& name, const Image& img, int scale) {
    if (!previewEnabled()) return;
    writeImagePNG(name, img, scale);
}

void saveSheet(const std::string& name, const std::vector<Image>& imgs, const std::vector<std::string>& labels,
               int cols, int scale) {
    if (!previewEnabled() || imgs.empty()) return;
    int cw = 0, ch = 0;
    for (auto& im : imgs) { cw = std::max(cw, im.w); ch = std::max(ch, im.h); }
    for (auto& l : labels) cw = std::max(cw, textWidth(l));
    cw += 4;
    ch += 12;
    int rows = ((int)imgs.size() + cols - 1) / cols;
    Image sheet(cols * cw, rows * ch, rampIndex(NIGHT, 14));
    for (size_t i = 0; i < imgs.size(); ++i) {
        int cx = (int)(i % cols) * cw, cy = (int)(i / cols) * ch;
        // transparent backdrop region
        for (int y = 0; y < imgs[i].h; ++y)
            for (int x = 0; x < imgs[i].w; ++x) sheet.set(cx + 2 + x, cy + 2 + y, -1);
        sheet.blit(imgs[i], cx + 2, cy + 2);
        if (i < labels.size()) drawText(sheet, cx + 2, cy + ch - 9, labels[i], rampIndex(YELLOW, 2));
    }
    writeImagePNG(name, sheet, scale);
}

}  // namespace art
