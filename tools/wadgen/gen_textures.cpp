// Wall textures, flats, sky and title picture for the demo WAD.
// Everything is procedurally generated (original art).
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

#include "art.h"
#include "gen.h"

using namespace art;

namespace {

struct Named {
    std::string name;
    Image img;
};
std::vector<Named> g_walls, g_flats;

const float PI = 3.14159265f;

RGB C(int ramp, float shade) { return rampColor(ramp, shade); }

void addWall(const std::string& name, const ImageRGB& im, float dither = 6) {
    g_walls.push_back({name, im.quantize(dither)});
}
void addFlat(const std::string& name, const ImageRGB& im, float dither = 6) {
    g_flats.push_back({name, im.quantize(dither)});
}

// fbm shortcut over an image
float N(const ImageRGB& im, float x, float y, int cx, int cy, int oct, int seed, float gain = 0.5f) {
    return fbm(x, y, im.w, im.h, cx, cy, oct, seed, gain);
}

// Bevel factor for a pixel at (lx,ly) inside a rw x rh rectangle.
float bevel(int lx, int ly, int rw, int rh, int b, float hi = 1.22f, float lo = 0.68f) {
    int dt = ly, dl = lx, db = rh - 1 - ly, dr = rw - 1 - lx;
    bool nearTL = dt < b || dl < b;
    bool nearBR = db < b || dr < b;
    if (nearTL && nearBR) return (std::min(dt, dl) <= std::min(db, dr)) ? hi : lo;
    if (nearTL) return hi;
    if (nearBR) return lo;
    return 1.f;
}

void rivet(ImageRGB& im, float cx, float cy, float r, RGB base) {
    for (int y = (int)(cy - r - 2); y <= (int)(cy + r + 2); ++y)
        for (int x = (int)(cx - r - 2); x <= (int)(cx + r + 2); ++x) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = std::sqrt(dx * dx + dy * dy);
            if (d <= r) {
                float nx = dx / r, ny = dy / r;
                float l = 0.95f - 0.55f * (nx * 0.6f + ny * 0.8f);
                im.wrap(x, y) = base * clampf(l, 0.4f, 1.5f);
            } else if (d <= r + 1.0f && dx + dy > -0.5f) {
                im.wrap(x, y) = im.wrap(x, y) * 0.55f;
            }
        }
}

void fillRect(ImageRGB& im, int x0, int y0, int x1, int y1, RGB c) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) im.wrap(x, y) = c;
}

// Multiply a rectangle by a bevel so it looks raised (or sunken with hi<1).
void bevelRect(ImageRGB& im, int x0, int y0, int x1, int y1, int b, float hi, float lo) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            im.wrap(x, y) = im.wrap(x, y) * bevel(x - x0, y - y0, x1 - x0 + 1, y1 - y0 + 1, b, hi, lo);
}

// Brushed metal base
void brushed(ImageRGB& im, RGB base, int seed, float amount = 0.25f) {
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            float streak = N(im, (float)x, (float)y, 2, im.h / 2, 3, seed);
            float blot = N(im, (float)x, (float)y, im.w / 16, im.h / 16, 4, seed + 5);
            float grain = hashf(x, y, seed + 9) * 0.08f;
            im.at(x, y) = base * (1 - amount * 0.5f + amount * streak * 0.6f + amount * (blot - 0.5f) * 0.8f - grain);
        }
}

// ---------------------------------------------------------------------------
// Bricks / blocks
// ---------------------------------------------------------------------------
ImageRGB bricks(int w, int h, int bw, int bh, int mortar, RGB c0, RGB c1, RGB mortarC, int seed, float rough) {
    ImageRGB im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int row = y / bh;
            int off = (row & 1) ? bw / 2 : 0;
            int xx = (x + off) % w;
            int col = xx / bw, lx = xx % bw, ly = y % bh;
            float n = N(im, (float)x, (float)y, w / 8, h / 8, 4, seed);
            if (lx < mortar || ly < mortar) {
                im.at(x, y) = mortarC * (0.7f + 0.6f * n);
                continue;
            }
            float bv = hashf(col, row, seed + 3);
            RGB c = mix(c0, c1, bv);
            float r2 = N(im, (float)x, (float)y, w / 4, h / 4, 3, seed + 11);
            float f = 0.78f + 0.42f * n + rough * (r2 - 0.5f) - hashf(x, y, seed + 7) * 0.1f;
            int bx = lx - mortar, by = ly - mortar, bw2 = bw - mortar, bh2 = bh - mortar;
            f *= bevel(bx, by, bw2, bh2, 1, 1.2f, 0.7f);
            // occasional chipped corner
            if ((bx + by < 2 || (bw2 - 1 - bx) + (bh2 - 1 - by) < 2) && hashf(col, row, seed + 21) < 0.4f) f *= 0.6f;
            im.at(x, y) = c * f;
        }
    return im;
}

// ---------------------------------------------------------------------------
// Individual wall textures
// ---------------------------------------------------------------------------
ImageRGB texMetal1() {
    ImageRGB im(64, 128);
    brushed(im, C(STEEL, 6.5f), 100);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            int lx = x % 32, ly = y % 64;
            im.at(x, y) = im.at(x, y) * bevel(lx, ly, 32, 64, 2, 1.2f, 0.62f);
            if (lx == 0 || ly == 0) im.at(x, y) = C(STEEL, 13);
            // rust streak under rivets
            float streak = N(im, (float)x, (float)y, 16, 4, 3, 130);
            if (ly > 6 && ly < 40 && (lx == 5 || lx == 26) && streak > 0.55f)
                im.at(x, y) = mix(im.at(x, y), C(RUST, 8), 0.5f);
        }
    for (int py = 0; py < 2; ++py)
        for (int px = 0; px < 2; ++px)
            for (int cy : {5, 58})
                for (int cx : {5, 26}) rivet(im, px * 32 + cx + 0.5f, py * 64 + cy + 0.5f, 1.6f, C(STEEL, 4));
    return im;
}

ImageRGB texMetal2() {
    ImageRGB im(64, 128);
    brushed(im, C(STEEL, 9.5f), 200, 0.3f);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            int ly = y % 32;
            im.at(x, y) = im.at(x, y) * bevel(x, ly, 64, 32, 1, 1.25f, 0.6f);
            if (ly == 0) im.at(x, y) = C(STEEL, 14);
            // scratches
            float s = hashf(x / 3, y, 210);
            if (s > 0.985f) im.at(x, y) = C(STEEL, 6);
        }
    for (int row = 0; row < 4; ++row)
        for (int i = 0; i < 4; ++i) rivet(im, i * 16 + 8.5f, row * 32 + 4.5f, 1.5f, C(STEEL, 6));
    return im;
}

void screenContent(ImageRGB& im, int x0, int y0, int x1, int y1, int seed, int frame) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            RGB c = C(TEAL, 14);
            if ((y & 1) == 0) c = c * 0.8f;
            im.wrap(x, y) = c;
        }
    int rows = (y1 - y0 - 2) / 4;
    for (int r = 0; r < rows; ++r) {
        int x = x0 + 2;
        int k = 0;
        while (x < x1 - 2) {
            int len = 2 + (int)(hashf(r + frame * 7, k, seed) * 6);
            bool on = hashf(r, k + frame * 13, seed + 1) < 0.75f;
            if (on)
                for (int i = 0; i < len && x + i < x1 - 1; ++i) {
                    im.wrap(x + i, y0 + 2 + r * 4) = C(GREEN, 2.5f);
                    im.wrap(x + i, y0 + 3 + r * 4) = C(GREEN, 6);
                }
            x += len + 2;
            ++k;
        }
    }
}

void lightGrid(ImageRGB& im, int x0, int y0, int cols, int rows, int seed) {
    const int ramps[3] = {RED, GREEN, YELLOW};
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            int lx = x0 + c * 7, ly = y0 + r * 7;
            fillRect(im, lx - 1, ly - 1, lx + 4, ly + 3, C(GRAY, 14));
            int ramp = ramps[(int)(hashf(c, r, seed) * 3)];
            bool on = hashf(c, r, seed + 1) < 0.6f;
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 4; ++x)
                    im.wrap(lx + x, ly + y) = on ? C(ramp, (x == 0 || y == 0) ? 0.5f : 2.5f) : C(ramp, 12);
        }
}

void vent(ImageRGB& im, int x0, int y0, int x1, int y1, bool vertical) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            int k = vertical ? (x - x0) % 5 : (y - y0) % 5;
            RGB c = k == 0 ? C(STEEL, 4) : (k == 1 ? C(STEEL, 7) : (k == 4 ? C(GRAY, 15) : C(GRAY, 13)));
            im.wrap(x, y) = c;
        }
    bevelRect(im, x0 - 1, y0 - 1, x1 + 1, y1 + 1, 1, 0.6f, 1.3f);
}

void dial(ImageRGB& im, float cx, float cy, float r, float angle) {
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); ++y)
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); ++x) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = std::sqrt(dx * dx + dy * dy);
            if (d > r + 0.5f) continue;
            if (d > r - 1.5f) im.wrap(x, y) = C(STEEL, dx + dy < 0 ? 3 : 10);
            else im.wrap(x, y) = C(BONE, 3 + d / r * 3);
        }
    for (int i = 0; i < 12; ++i) {  // tick marks
        float a = PI * 0.75f + i * (PI * 1.5f / 11);
        im.wrap((int)(cx + std::cos(a) * (r - 2.5f)), (int)(cy + std::sin(a) * (r - 2.5f))) = C(GRAY, 12);
    }
    for (float t = 0; t < r - 2; t += 0.5f)
        im.wrap((int)(cx + std::cos(angle) * t), (int)(cy + std::sin(angle) * t)) = C(RED, 5);
}

ImageRGB texTech1() {
    ImageRGB im(128, 128);
    brushed(im, C(STEEL, 9), 300, 0.2f);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            int lx = x % 64;
            im.at(x, y) = im.at(x, y) * bevel(lx, y, 64, 128, 2, 1.2f, 0.65f);
            if (lx == 0) im.at(x, y) = C(GRAY, 15);
        }
    // screen panel
    fillRect(im, 4, 6, 59, 45, C(STEEL, 6));
    bevelRect(im, 4, 6, 59, 45, 2, 1.25f, 0.6f);
    screenContent(im, 7, 9, 56, 42, 310, 0);
    // light grid
    fillRect(im, 68, 6, 123, 45, C(STEEL, 11));
    bevelRect(im, 68, 6, 123, 45, 1, 0.6f, 1.3f);
    lightGrid(im, 72, 10, 7, 5, 320);
    // vent
    vent(im, 6, 54, 57, 114, false);
    // dials + buttons
    fillRect(im, 68, 52, 123, 117, C(STEEL, 8));
    bevelRect(im, 68, 52, 123, 117, 2, 1.2f, 0.6f);
    dial(im, 82, 70, 9, 0.6f);
    dial(im, 108, 70, 9, 2.4f);
    const int br[4] = {RED, YELLOW, GREEN, BLUE};
    for (int i = 0; i < 4; ++i) {
        fillRect(im, 74 + i * 12, 92, 81 + i * 12, 99, C(br[i], 5));
        bevelRect(im, 74 + i * 12, 92, 81 + i * 12, 99, 1, 1.4f, 0.5f);
    }
    fillRect(im, 74, 105, 117, 111, C(BONE, 9));
    for (int x = 77; x < 114; x += 3) im.wrap(x, 108) = C(GRAY, 14);
    // kick plate
    for (int y = 120; y < 128; ++y)
        for (int x = 0; x < 128; ++x) im.at(x, y) = C(STEEL, 12) * (y == 120 ? 1.4f : (0.9f + 0.2f * hashf(x, y, 9)));
    for (int i = 0; i < 8; ++i) rivet(im, i * 16 + 8.5f, 124.5f, 1.3f, C(STEEL, 7));
    for (int cx : {4, 59, 68, 123})
        for (int cy : {50, 117}) rivet(im, cx + 0.5f, cy + 0.5f, 1.2f, C(STEEL, 5));
    return im;
}

ImageRGB texTech2() {
    ImageRGB im(64, 128);
    brushed(im, C(STEEL, 8.5f), 400, 0.22f);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            im.at(x, y) = im.at(x, y) * bevel(x, y, 64, 128, 2, 1.2f, 0.62f);
            if (x == 0) im.at(x, y) = C(GRAY, 15);
        }
    for (int i = 0; i < 4; ++i) {
        int ramp = i == 2 ? RED : GREEN;
        fillRect(im, 14 + i * 10, 7, 18 + i * 10, 10, C(ramp, i == 1 ? 11 : 2));
        bevelRect(im, 13 + i * 10, 6, 19 + i * 10, 11, 1, 0.6f, 1.3f);
    }
    fillRect(im, 9, 16, 54, 42, C(STEEL, 5));
    bevelRect(im, 9, 16, 54, 42, 2, 1.25f, 0.6f);
    screenContent(im, 12, 19, 51, 39, 410, 0);
    vent(im, 12, 50, 51, 88, true);
    // conduit
    for (int y = 94; y < 124; ++y)
        for (int x = 26; x < 38; ++x) {
            float d = (x + 0.5f - 32) / 6.f;
            float l = std::sqrt(std::max(0.f, 1 - d * d));
            im.at(x, y) = C(RUST, 9 - l * 4 + (d < -0.3f ? -1.5f : 0));
            if (y % 10 == 0) im.at(x, y) = C(STEEL, 4);
        }
    rivet(im, 10.5f, 120.5f, 1.4f, C(STEEL, 5));
    rivet(im, 53.5f, 120.5f, 1.4f, C(STEEL, 5));
    return im;
}

ImageRGB texScreen(int frame) {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 7), 500, 0.2f);
    bevelRect(im, 0, 0, 63, 63, 2, 1.2f, 0.6f);
    int x0 = 6, y0 = 6, x1 = 57, y1 = 46;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            RGB c = C(GREEN, 14.5f);
            if ((x - x0) % 8 == 0 || (y - y0) % 8 == 0) c = C(GREEN, 12.5f);
            if (y & 1) c = c * 0.85f;
            im.at(x, y) = c;
        }
    bevelRect(im, x0 - 2, y0 - 2, x1 + 2, y1 + 2, 2, 0.55f, 1.3f);
    float phase = frame * 2 * PI / 3;
    for (int x = x0; x <= x1 - 12; ++x) {
        float t = (float)(x - x0);
        float v = std::sin(t * 0.32f + phase) * 9 * (0.6f + 0.4f * std::sin(t * 0.07f + phase * 0.5f));
        int yc = (int)std::lround(26 + v);
        im.at(x, yc) = C(GREEN, 0.5f);
        im.at(x, yc + 1) = C(GREEN, 4);
        im.at(x, yc - 1) = C(GREEN, 7);
    }
    for (int b = 0; b < 3; ++b) {
        int hgt = 4 + (int)(hashf(b, frame, 520) * 30);
        for (int y = y1 - hgt; y < y1; ++y)
            for (int x = x1 - 10 + b * 4; x < x1 - 8 + b * 4; ++x) im.at(x, y) = C(y < y1 - hgt + 2 ? YELLOW : GREEN, 3);
    }
    for (int i = 0; i < 3; ++i) {
        fillRect(im, 10 + i * 9, 52, 15 + i * 9, 57, C(STEEL, 10));
        bevelRect(im, 10 + i * 9, 52, 15 + i * 9, 57, 1, 1.4f, 0.5f);
    }
    fillRect(im, 48, 53, 52, 56, C(RED, frame == 1 ? 1.5f : 11));
    return im;
}

ImageRGB texStone1(int w, int h, int seed) {
    ImageRGB im(w, h);
    std::vector<float> hf((size_t)w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float n = fbm((float)x, (float)y, w, h, w / 16, h / 16, 6, seed, 0.55f);
            float r = fbm((float)x, (float)y, w, h, w / 32, h / 32, 4, seed + 50);
            float ridge = 1 - std::fabs(r * 2 - 1);
            hf[(size_t)y * w + x] = n - std::pow(ridge, 8.f) * 0.35f;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float c = hf[(size_t)y * w + x];
            float gx = hf[(size_t)y * w + (x + 1) % w] - hf[(size_t)y * w + (x + w - 1) % w];
            float gy = hf[(size_t)((y + 1) % h) * w + x] - hf[(size_t)((y + h - 1) % h) * w + x];
            float light = 1.0f - (gx * 0.7f + gy * 1.0f) * 6.f;
            float tint = fbm((float)x, (float)y, w, h, 2, 2, 3, seed + 90);
            RGB base = mix(C(BROWN, 8.5f), C(GRAY, 9), tint);
            float f = clampf((0.55f + c * 0.7f) * light, 0.25f, 1.6f);
            im.at(x, y) = base * f;
        }
    return im;
}

ImageRGB texStone2() {
    ImageRGB im = bricks(64, 128, 32, 32, 2, C(BONE, 7), C(BONE, 9.5f), C(BROWN, 13), 600, 0.35f);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            float stain = fbm((float)x, (float)y, 64, 128, 2, 8, 3, 610);
            if (stain > 0.62f) im.at(x, y) = im.at(x, y) * 0.8f;
        }
    return im;
}

ImageRGB texWood1() {
    ImageRGB im(64, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            int plank = x / 16, lx = x % 16;
            float tint = hashf(plank, 0, 700);
            float warp = fbm((float)x, (float)y, 64, 128, 4, 4, 3, 701 + plank);
            float grain = std::sin((lx + warp * 9.f) * 1.4f) * 0.5f + 0.5f;
            float fine = hashf(x, y / 3, 702) * 0.1f;
            RGB base = mix(C(BROWN, 5.5f), C(BROWN, 8.5f), tint * 0.7f + grain * 0.3f);
            float f = 0.85f + 0.2f * grain - fine;
            if (lx == 0) f = 0.35f;
            else if (lx == 1) f *= 1.15f;
            else if (lx == 15) f *= 0.7f;
            im.at(x, y) = base * f;
        }
    for (int p = 0; p < 4; ++p)
        for (int ny : {10, 118}) rivet(im, p * 16 + 8.5f, ny + 0.5f, 1.2f, C(STEEL, 6));
    return im;
}

ImageRGB texPipe1() {
    ImageRGB im(64, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) im.at(x, y) = C(GRAY, 13.5f) * (0.8f + 0.3f * fbm((float)x, (float)y, 64, 128, 8, 16, 3, 800));
    struct P { float cx, r; int ramp; float shade; };
    const P pipes[] = {{9, 7, RUST, 6}, {25, 5, STEEL, 6}, {42, 9, STEEL, 7.5f}, {58, 4, YELLOW, 8}};
    for (const P& p : pipes)
        for (int y = 0; y < 128; ++y)
            for (int x = (int)(p.cx - p.r - 1); x <= (int)(p.cx + p.r + 1); ++x) {
                float d = (x + 0.5f - p.cx) / p.r;
                if (std::fabs(d) > 1) {
                    if (std::fabs(d) < 1.25f) im.wrap(x, y) = im.wrap(x, y) * 0.5f;  // shadow
                    continue;
                }
                float l = std::sqrt(1 - d * d);
                float spec = std::pow(std::max(0.f, 1 - std::fabs(d + 0.35f) * 3), 3.f);
                bool flange = (y % 64) >= 28 && (y % 64) < 34;
                float sh = p.shade + (1 - l) * 6 - spec * 4 - (flange ? 2.5f : 0);
                RGB c = C(p.ramp, sh);
                if (flange && (y % 64 == 28 || y % 64 == 33)) c = c * 0.6f;
                c = c * (0.9f + 0.15f * fbm((float)x, (float)y, 64, 128, 16, 32, 2, 810));
                im.wrap(x, y) = c;
            }
    return im;
}

ImageRGB texSupport1() {
    ImageRGB im(32, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 32; ++x) {
            float n = fbm((float)x, (float)y, 32, 128, 4, 16, 3, 900);
            RGB c;
            if (x < 7 || x > 24) {
                int lx = x < 7 ? x : x - 25;
                c = C(STEEL, 6.5f) * (0.85f + 0.3f * n) * bevel(lx, 0, 7, 1, 1, 1.25f, 0.6f);
            } else {
                float d = (x + 0.5f - 16) / 9.f;
                c = C(STEEL, 10 + std::fabs(d) * 2) * (0.85f + 0.3f * n);
                if (x == 7) c = c * 0.5f;
            }
            if (n > 0.72f) c = mix(c, C(RUST, 8), 0.3f);
            im.at(x, y) = c;
        }
    for (int i = 0; i < 8; ++i) {
        rivet(im, 3.5f, i * 16 + 8.5f, 1.3f, C(STEEL, 4));
        rivet(im, 28.5f, i * 16 + 8.5f, 1.3f, C(STEEL, 4));
    }
    return im;
}

ImageRGB texDoor1(int keyRamp) {
    ImageRGB im(64, 128);
    brushed(im, C(STEEL, 7.5f), 1000, 0.25f);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            float f = bevel(x, y, 64, 128, 3, 1.25f, 0.55f);
            if (x == 31) f *= 0.35f;
            if (x == 32) f *= 1.2f;
            im.at(x, y) = im.at(x, y) * f;
        }
    for (int by : {14, 58, 102}) {
        for (int y = by; y < by + 10; ++y)
            for (int x = 3; x < 61; ++x) im.at(x, y) = C(STEEL, 10) * (0.9f + 0.2f * hashf(x, y, 1010));
        bevelRect(im, 3, by, 60, by + 9, 1, 1.3f, 0.55f);
        for (int i = 0; i < 6; ++i) rivet(im, 7.5f + i * 10, by + 4.5f, 1.3f, C(STEEL, 4));
    }
    // hazard stripe at the bottom edge
    for (int y = 118; y < 125; ++y)
        for (int x = 3; x < 61; ++x) im.at(x, y) = (((x + y) / 4) & 1) ? C(YELLOW, 4) : C(GRAY, 14);
    if (keyRamp >= 0) {
        for (int y = 34; y < 54; ++y)
            for (int x = 6; x < 58; ++x) {
                float glow = 1 - std::fabs(y - 43.5f) / 10.f;
                im.at(x, y) = C(keyRamp, 9 - glow * 7);
            }
        bevelRect(im, 6, 34, 57, 53, 1, 0.6f, 1.3f);
        for (int y = 72; y < 94; ++y)
            for (int x = 6; x < 58; ++x) {
                float glow = 1 - std::fabs(y - 82.5f) / 11.f;
                if (x > 20 && x < 44) im.at(x, y) = C(keyRamp, 10 - glow * 6);
            }
    }
    return im;
}

ImageRGB texDoor2() {
    ImageRGB im(128, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            float n = fbm((float)x, (float)y, 128, 128, 16, 8, 3, 1100);
            RGB c;
            if (x < 6 || x > 121) {
                int lx = x < 6 ? x : x - 122;
                c = C(STEEL, 9) * bevel(lx, 0, 6, 1, 1, 1.3f, 0.55f);
            } else {
                int ly = y % 8;
                float f = ly == 0 ? 1.35f : (ly == 7 ? 0.5f : (ly == 6 ? 0.75f : 1.0f));
                c = C(STEEL, 7.5f) * f * (0.85f + 0.3f * n);
                if (n > 0.72f) c = mix(c, C(RUST, 8), 0.25f);
            }
            if (y >= 114 && x >= 6 && x <= 121) c = (((x + y) / 6) & 1) ? C(YELLOW, 4.5f) : C(GRAY, 14);
            if (y == 113 && x >= 6 && x <= 121) c = C(GRAY, 15);
            im.at(x, y) = c;
        }
    for (int i = 0; i < 8; ++i) {
        rivet(im, 3.0f, i * 16 + 8.f, 1.2f, C(STEEL, 5));
        rivet(im, 125.0f, i * 16 + 8.f, 1.2f, C(STEEL, 5));
    }
    return im;
}

ImageRGB texDoorTrak() {
    ImageRGB im(8, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 8; ++x) {
            float n = hashf(x, y, 1200) * 0.15f;
            RGB c = C(GRAY, 11) * (0.9f + n);
            if (x == 3 || x == 4) c = C(GRAY, 14.5f);
            if (x == 0) c = c * 1.3f;
            if (x == 7) c = c * 0.6f;
            im.at(x, y) = c;
        }
    for (int i = 0; i < 8; ++i) {
        im.at(1, i * 16 + 8) = C(GRAY, 6);
        im.at(6, i * 16 + 8) = C(GRAY, 6);
    }
    return im;
}

ImageRGB texSwitch(bool metal, bool on) {
    ImageRGB im = metal ? texMetal1() : texTech2();
    if (metal) {
        fillRect(im, 18, 46, 45, 90, C(STEEL, 11));
        bevelRect(im, 18, 46, 45, 90, 2, 1.3f, 0.5f);
        fillRect(im, 28, 52, 35, 80, C(GRAY, 15));
        bevelRect(im, 28, 52, 35, 80, 1, 0.5f, 1.4f);
        int hy = on ? 70 : 54;
        fillRect(im, 25, hy, 38, hy + 7, C(on ? GREEN : RED, 6));
        bevelRect(im, 25, hy, 38, hy + 7, 1, 1.5f, 0.55f);
        fillRect(im, 29, 84, 34, 87, on ? C(GREEN, 1.5f) : C(RED, 11));
        rivet(im, 21.5f, 49.5f, 1.2f, C(STEEL, 5));
        rivet(im, 42.5f, 49.5f, 1.2f, C(STEEL, 5));
        rivet(im, 21.5f, 87.5f, 1.2f, C(STEEL, 5));
        rivet(im, 42.5f, 87.5f, 1.2f, C(STEEL, 5));
    } else {
        fillRect(im, 14, 48, 49, 90, C(STEEL, 10));
        bevelRect(im, 14, 48, 49, 90, 2, 1.3f, 0.5f);
        float cx = 32, cy = 64, r = 8;
        for (int y = 54; y < 76; ++y)
            for (int x = 22; x < 43; ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = std::sqrt(dx * dx + dy * dy);
                if (d < r - 1.5f) {
                    float l = 1 - (dx + dy) / (r * 2.5f);
                    im.at(x, y) = on ? C(GREEN, 4 - l * 2.5f) : C(RED, 11 - l * 2);
                } else if (d < r + 0.5f) im.at(x, y) = C(STEEL, dx + dy < 0 ? 4 : 12);
            }
        for (int x = 19; x < 45; x += 4) fillRect(im, x, 80, x + 2, 81, C(BONE, 8));
        fillRect(im, 19, 84, 44, 85, on ? C(GREEN, 3) : C(GRAY, 13));
    }
    return im;
}

ImageRGB texStep1() {
    ImageRGB im(64, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 64; ++x) {
            float n = hashf(x, y, 1300) * 0.12f;
            RGB c;
            if (y < 3) c = C(STEEL, y == 0 ? 3 : 5) * (1 - n);
            else if (y == 3) c = C(GRAY, 15);
            else {
                c = C(STEEL, 10) * (0.9f + n);
                if (x % 8 == 0) c = c * 0.6f;
                if (x % 8 == 1) c = c * 1.2f;
            }
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB texLite1() {
    ImageRGB im(32, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 32; ++x) {
            RGB c;
            if (x < 5 || x > 26) {
                int lx = x < 5 ? x : x - 27;
                c = C(STEEL, 8) * bevel(lx, 0, 5, 1, 1, 1.3f, 0.55f);
            } else {
                float d = std::fabs(x + 0.5f - 16) / 11.f;
                c = mix(C(GRAY, 0), C(TEAL, 3), d * d);
                if (x == 5 || x == 26) c = C(TEAL, 6);
                if (y % 32 == 0) c = C(STEEL, 9);
            }
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB texGrate1() {
    ImageRGB im(64, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            int lx = x % 16, ly = y % 16;
            bool vbar = lx < 3, hbar = ly < 3;
            if (!vbar && !hbar) {
                im.alpha[(size_t)y * 64 + x] = 0;
                continue;
            }
            float n = fbm((float)x, (float)y, 64, 128, 8, 16, 3, 1400);
            float sh;
            if (vbar && hbar) sh = 5;
            else if (vbar) sh = lx == 0 ? 4.5f : (lx == 1 ? 6.5f : 9.5f);
            else sh = ly == 0 ? 4.5f : (ly == 1 ? 6.5f : 9.5f);
            RGB c = C(STEEL, sh) * (0.85f + 0.3f * n);
            if (n > 0.65f) c = mix(c, C(RUST, 7), 0.5f);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB hazard(int w, int h, int period, int seed) {
    ImageRGB im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            bool yel = (((x + y) / period) & 1) == 0;
            float wear = fbm((float)x, (float)y, w, h, 8, 8, 4, seed);
            RGB c = yel ? C(YELLOW, 4.5f) : C(GRAY, 14);
            if (wear > 0.62f) c = mix(c, C(STEEL, 9), 0.6f);
            c = c * (0.85f + 0.25f * hashf(x, y, seed + 1));
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB texPlat1() {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 8), 1500);
    ImageRGB hz = hazard(64, 64, 8, 1501);
    for (int y = 10; y < 38; ++y)
        for (int x = 0; x < 64; ++x) im.at(x, y) = hz.at(x, y);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            if (y < 8) im.at(x, y) = im.at(x, y) * (y == 0 ? 1.4f : (y == 7 ? 0.5f : 1.0f));
            if (y == 9 || y == 38) im.at(x, y) = C(GRAY, 15);
        }
    for (int i = 0; i < 4; ++i) rivet(im, i * 16 + 8.5f, 50.5f, 1.5f, C(STEEL, 5));
    return im;
}

ImageRGB texCrate1() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int ly = (y - 6) % 13;
            float grain = std::sin((y + fbm((float)x, (float)y, 64, 64, 4, 4, 3, 1600) * 8) * 1.3f) * 0.5f + 0.5f;
            RGB c = mix(C(BROWN, 6), C(BROWN, 8), grain) * (0.9f + 0.15f * hashf(x, y, 1601));
            if (ly == 0) c = c * 0.45f;
            im.at(x, y) = c;
        }
    // diagonal brace
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float d = std::fabs((float)x - (float)y) / std::sqrt(2.f);
            if (d < 4) im.at(x, y) = C(BROWN, 5 + (d > 3 ? 4 : 0)) * (0.9f + 0.2f * hashf(x, y, 1602));
        }
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            bool frame = x < 6 || x > 57 || y < 6 || y > 57;
            if (frame) {
                im.at(x, y) = C(STEEL, 8) * bevel(std::min(x, 63 - x) < 6 ? x : 0, std::min(y, 63 - y) < 6 ? y : 0, 64, 64, 2, 1.25f, 0.6f);
                im.at(x, y) = im.at(x, y) * (0.9f + 0.15f * hashf(x, y, 1603));
            }
        }
    bevelRect(im, 6, 6, 57, 57, 1, 0.55f, 1.2f);
    for (int cx : {3, 60})
        for (int cy : {3, 60}) rivet(im, cx + 0.5f, cy + 0.5f, 1.4f, C(STEEL, 4));
    return im;
}

Image texExitSign() {
    ImageRGB bg(64, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 64; ++x) bg.at(x, y) = C(GRAY, 14) * bevel(x, y, 64, 16, 1, 2.0f, 0.6f);
    Image im = bg.quantize(0);
    // glow halo then letters
    Image mask(64, 16);
    drawText(mask, 9, 1, "EXIT", 1, 2);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 64; ++x) {
            bool near = false;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) near |= mask.get(x + dx, y + dy) == 1;
            if (mask.get(x, y) == 1) im.set(x, y, rampIndex(RED, ((x + y) & 1) ? 1 : 2));
            else if (near) im.set(x, y, rampIndex(RED, 9));
        }
    return im;
}

// Sky / title background shared painter. horizon = row of the far horizon glow.
ImageRGB skyPaint(int w, int h, int horizon, int seed, bool tileX) {
    ImageRGB im(w, h);
    int periodX = tileX ? w : w * 4;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float t = (float)y / horizon;
            RGB top(14, 10, 36), mid(70, 34, 92), low(204, 98, 58);
            RGB c = t < 0.6f ? mix(top, mid, t / 0.6f) : mix(mid, low, clampf((t - 0.6f) / 0.4f, 0, 1));
            float cl = fbm((float)x, (float)y, periodX, h, tileX ? 8 : 32, 8, 5, seed, 0.55f);
            float band = smooth(0.05f, 0.35f, t) * (1 - smooth(0.85f, 1.0f, t));
            float dens = smooth(0.48f, 0.78f, cl) * band;
            RGB cloud = mix(RGB(40, 26, 64), RGB(236, 130, 96), clampf(t * 1.1f - 0.15f, 0, 1));
            c = mix(c, cloud, dens * 0.9f);
            if (t < 0.5f && dens < 0.05f && hashf(x, y, seed + 3) > 0.993f) c = RGB(230, 230, 255) * (0.6f + 0.4f * hashf(x, y, seed + 4));
            im.at(x, y) = c;
        }
    // mountains
    for (int x = 0; x < w; ++x) {
        float far = horizon - 22 + 16 * fbm((float)x, 0, periodX, 1, tileX ? 6 : 24, 1, 5, seed + 20);
        float nearH = horizon - 6 + 12 * fbm((float)x, 0, periodX, 1, tileX ? 10 : 40, 1, 5, seed + 30);
        for (int y = 0; y < h; ++y) {
            if (y >= nearH) {
                float g = clampf((y - nearH) / 30.f, 0, 1);
                im.at(x, y) = mix(RGB(26, 18, 36), RGB(8, 6, 12), g);
            } else if (y >= far) {
                float g = clampf((y - far) / 25.f, 0, 1);
                im.at(x, y) = mix(RGB(70, 44, 88), RGB(40, 26, 58), g);
            }
        }
    }
    return im;
}

Image titlePic() {
    ImageRGB bg = skyPaint(320, 200, 150, 1700, false);
    // relay tower on the right
    auto line = [&](float x0, float y0, float x1, float y1, RGB c) {
        int n = (int)(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2) + 1;
        for (int i = 0; i <= n; ++i) {
            float t = (float)i / n;
            int x = (int)(x0 + (x1 - x0) * t), y = (int)(y0 + (y1 - y0) * t);
            if (x >= 0 && x < 320 && y >= 0 && y < 200) bg.at(x, y) = c;
        }
    };
    RGB dark(6, 4, 10);
    float baseY = 158, topY = 96, cx = 266;
    line(cx - 12, baseY, cx - 2, topY, dark);
    line(cx + 12, baseY, cx + 2, topY, dark);
    for (int i = 0; i < 9; ++i) {
        float y0 = baseY - i * (baseY - topY) / 9.f, y1 = baseY - (i + 1) * (baseY - topY) / 9.f;
        float w0 = 12 - 10 * (baseY - y0) / (baseY - topY), w1 = 12 - 10 * (baseY - y1) / (baseY - topY);
        line(cx - w0, y0, cx + w1, y1, dark);
        line(cx + w0, y0, cx - w1, y1, dark);
        line(cx - w1, y1, cx + w1, y1, dark);
    }
    line(cx, topY, cx, topY - 14, dark);
    for (int a = -8; a <= 8; ++a) line(cx + 4, topY + 18, cx + 14 + a * 0.3f, topY + 10 + a, dark);  // dish
    // cliff under the tower
    for (int x = 200; x < 320; ++x) {
        float top = 150 + 8 * fbm((float)x, 0, 1280, 1, 64, 1, 4, 1710) - (x - 200) * 0.05f;
        for (int y = (int)top; y < 200; ++y) bg.at(x, y) = RGB(5, 3, 8);
    }
    Image im = bg.quantize(10);
    // red beacon
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= 1) im.set((int)cx + dx, (int)topY - 15 + dy, rampIndex(RED, 1));
            else if (d2 <= 5) im.set((int)cx + dx, (int)topY - 15 + dy, rampIndex(RED, 7));
        }

    // Title text
    const std::string title = "TENEBRIS";
    const int sc = 6;
    int tw = textWidth(title, sc), tx = (320 - tw) / 2, ty = 26;
    Image mask(320, 200);
    drawText(mask, tx, ty, title, 1, sc);
    auto isT = [&](int x, int y) { return mask.get(x, y) == 1; };
    // shadow + outline
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 320; ++x) {
            if (isT(x, y)) continue;
            bool outline = false;
            for (int dy = -2; dy <= 2 && !outline; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    if (isT(x + dx, y + dy)) { outline = true; break; }
            bool shadow = isT(x - 4, y - 4);
            if (outline || shadow) im.set(x, y, rampIndex(GRAY, 15));
        }
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 320; ++x) {
            if (!isT(x, y)) continue;
            float t = (float)(y - ty) / (7 * sc);
            float sh = 1.5f + t * 9.5f;
            if (!isT(x - 1, y) || !isT(x, y - 1)) sh -= 1.5f;   // top-left bevel
            if (!isT(x + 1, y) || !isT(x, y + 1)) sh += 2.5f;   // bottom-right bevel
            sh += (hashf(x, y, 1720) - 0.5f) * 1.2f;
            im.set(x, y, rampIndex(HOT, (int)std::lround(clampf(sh, 0, 14))));
        }
    // subtitle
    const std::string sub = "RELAY STATION";
    int sw = textWidth(sub, 2), sx = (320 - sw) / 2, sy = 78;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) drawText(im, sx + dx, sy + dy, sub, rampIndex(GRAY, 15), 2);
    drawText(im, sx, sy, sub, rampIndex(STEEL, 3), 2);
    const std::string demo = "A TENEBRIS ENGINE DEMO";
    int dw = textWidth(demo, 1);
    drawText(im, (320 - dw) / 2 + 1, 189, demo, rampIndex(GRAY, 15), 1);
    drawText(im, (320 - dw) / 2, 188, demo, rampIndex(STEEL, 7), 1);
    return im;
}

// ---------------------------------------------------------------------------
// Flats
// ---------------------------------------------------------------------------
ImageRGB flatFloor1() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int lx = x % 32, ly = y % 32;
            float n = fbm((float)x, (float)y, 64, 64, 8, 8, 3, 2000);
            RGB c = C(STEEL, 8) * (0.85f + 0.3f * n);
            int cx = x % 8, cy = y % 8;
            bool alt = ((x / 8) + (y / 8)) & 1;
            int d = alt ? std::abs(cx - cy) : std::abs(cx + cy - 7);
            if (d == 0) c = C(STEEL, 4.5f);
            else if (d == 1 && ((alt && cx > cy) || (!alt && cx + cy > 7))) c = C(STEEL, 11);
            c = c * bevel(lx, ly, 32, 32, 1, 1.25f, 0.55f);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatFloor2() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int tx = x / 16, ty = y / 16, lx = x % 16, ly = y % 16;
            bool dark = (tx + ty) & 1;
            float n = fbm((float)x, (float)y, 64, 64, 8, 8, 4, 2100);
            RGB c = dark ? C(RUST, 8.5f) : C(BONE, 5);
            c = c * (0.85f + 0.25f * n);
            if (n > 0.68f) c = c * 0.8f;
            c = c * bevel(lx, ly, 16, 16, 1, 1.12f, 0.8f);
            if (lx == 0 || ly == 0) c = C(GRAY, 12);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatFloor3() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float deep = fbm((float)x, (float)y, 64, 64, 4, 4, 3, 2200);
            RGB c = C(GRAY, 14.5f) * (0.6f + deep);
            int lx = x % 8, ly = y % 8;
            if (lx < 2) c = C(STEEL, lx == 0 ? 6 : 9);
            else if (ly < 2) c = C(STEEL, ly == 0 ? 7 : 10);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatCeil1() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int lx = x % 32, ly = y % 32;
            float n = fbm((float)x, (float)y, 64, 64, 8, 8, 3, 2300);
            RGB c = C(GRAY, 6.5f) * (0.92f + 0.12f * n);
            if (hashf(x, y, 2301) > 0.9f) c = c * 0.82f;
            c = c * bevel(lx, ly, 32, 32, 1, 1.1f, 0.75f);
            if (lx == 0 || ly == 0) c = C(STEEL, 11);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatCeil2() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float n = fbm((float)x, (float)y, 64, 64, 8, 8, 5, 2400);
            RGB c = C(GRAY, 11.5f) * (0.75f + 0.5f * n);
            if (y % 32 < 6) c = C(STEEL, 12) * bevel(0, y % 32, 1, 6, 1, 1.4f, 0.5f);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatLight1() {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 9), 2500);
    for (int y = 10; y < 54; ++y)
        for (int x = 10; x < 54; ++x) {
            float dx = std::fabs(x + 0.5f - 32) / 22, dy = std::fabs(y + 0.5f - 32) / 22;
            float d = std::max(dx, dy);
            RGB c = mix(C(GRAY, 0), C(TEAL, 3.5f), d * d);
            if ((x - 10) % 11 == 0 || (y - 10) % 11 == 0) c = c * 0.85f;
            im.at(x, y) = c;
        }
    bevelRect(im, 8, 8, 55, 55, 2, 0.6f, 1.3f);
    return im;
}

ImageRGB flatLight2() {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 10), 2600);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float d = std::hypot(x + 0.5f - 32, y + 0.5f - 32);
            if (d < 19) im.at(x, y) = mix(C(GRAY, 0), C(YELLOW, 3), smooth(4, 19, d));
            else if (d < 23) im.at(x, y) = C(STEEL, 5 + (d - 19) * 1.5f) * (((x + y) < 64) ? 1.2f : 0.7f);
        }
    for (int i = 0; i < 4; ++i) {
        float a = i * PI / 2 + PI / 4;
        rivet(im, 32 + std::cos(a) * 27, 32 + std::sin(a) * 27, 1.5f, C(STEEL, 5));
    }
    return im;
}

ImageRGB flatStep() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float n = hashf(x, y, 2700) * 0.12f;
            RGB c = C(STEEL, 7) * (0.95f + n);
            int ly = y % 4;
            if (ly == 0) c = c * 1.3f;
            if (ly == 3) c = c * 0.6f;
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatGround(int seed, RGB a, RGB b, float pebbles) {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float n = fbm((float)x, (float)y, 64, 64, 4, 4, 5, seed, 0.6f);
            float m = fbm((float)x, (float)y, 64, 64, 8, 8, 3, seed + 1);
            RGB c = mix(a, b, smooth(0.35f, 0.65f, m)) * (0.7f + 0.6f * n);
            float p = hashf(x / 2, y / 2, seed + 2);
            if (p > 1 - pebbles) c = c * 1.35f;
            else if (p < pebbles * 0.5f) c = c * 0.65f;
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatCrateTop() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float grain = std::sin((x + fbm((float)x, (float)y, 64, 64, 4, 4, 3, 2800) * 8) * 1.3f) * 0.5f + 0.5f;
            RGB c = mix(C(BROWN, 6), C(BROWN, 8), grain);
            if ((x - 6) % 13 == 0) c = c * 0.45f;
            if (x < 6 || x > 57 || y < 6 || y > 57) c = C(STEEL, 8) * (0.9f + 0.15f * hashf(x, y, 2801));
            im.at(x, y) = c;
        }
    bevelRect(im, 0, 0, 63, 63, 2, 1.3f, 0.6f);
    bevelRect(im, 6, 6, 57, 57, 1, 0.55f, 1.2f);
    for (int cx : {3, 60})
        for (int cy : {3, 60}) rivet(im, cx + 0.5f, cy + 0.5f, 1.4f, C(STEEL, 4));
    return im;
}

ImageRGB flatPlat() {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 7.5f), 2900);
    ImageRGB hz = hazard(64, 64, 6, 2901);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int e = std::min(std::min(x, 63 - x), std::min(y, 63 - y));
            if (e < 7) im.at(x, y) = hz.at(x, y);
            if (e == 7) im.at(x, y) = C(GRAY, 15);
        }
    for (int cx : {20, 44})
        for (int cy : {20, 44}) rivet(im, cx + 0.5f, cy + 0.5f, 1.8f, C(STEEL, 4));
    return im;
}

ImageRGB flatTelepad() {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 11), 3000);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float d = std::hypot(x + 0.5f - 32, y + 0.5f - 32);
            float a = std::atan2(y + 0.5f - 32, x + 0.5f - 32);
            if (d < 29) {
                float ring = std::fabs(std::fmod(d, 7.f) - 3.5f);
                RGB c = C(NIGHT, 12);
                if (ring < 1.2f) c = mix(C(TEAL, 2), C(PURPLE, 4), d / 29);
                else if (ring < 2.0f) c = C(TEAL, 8);
                if (d > 26) c = C(STEEL, 6) * ((std::fmod(a + PI, PI / 4) < 0.25f) ? 0.5f : 1.1f);
                im.at(x, y) = c;
            }
        }
    return im;
}

ImageRGB flatExit() {
    ImageRGB im(64, 64);
    brushed(im, C(STEEL, 9), 3100);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int e = std::min(std::min(x, 63 - x), std::min(y, 63 - y));
            if (e < 4) im.at(x, y) = C(GREEN, e == 1 || e == 2 ? 2 : 6);
            // chevrons pointing toward -y
            for (int k = 0; k < 3; ++k) {
                int local = y - (12 + k * 14);
                float dx = std::fabs(x + 0.5f - 32);
                if (local >= 0 && local < 12 && dx < 16 && std::fabs(local - dx * 0.6f) < 1.5f) im.at(x, y) = C(GREEN, 3);
            }
        }
    return im;
}

ImageRGB flatLiquid(int kind, int frame) {
    ImageRGB im(64, 64);
    float t = (float)frame;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float n1 = fbm(x + 16 * t, (float)y, 64, 64, 4, 4, 4, 3200 + kind * 10);
            float n2 = fbm((float)x, y + 16 * t, 64, 64, 4, 4, 4, 3201 + kind * 10);
            float n3 = fbm(x - 16 * t, y - 16 * t, 64, 64, 8, 8, 2, 3202 + kind * 10);
            RGB c;
            if (kind == 0) {  // slime
                float v = n1 * 0.5f + n2 * 0.5f;
                c = C(GREEN, 12 - v * 7);
                float bub = std::fabs(n1 - n2);
                if (bub < 0.03f) c = C(GREEN, 4);
                if (n3 > 0.72f) c = mix(c, C(OLIVE, 8), 0.5f);
            } else if (kind == 1) {  // lava
                float v = n1 * 0.6f + n2 * 0.4f;
                if (v > 0.6f) c = mix(C(BROWN, 11), C(GRAY, 13), n3) * (1.0f - (v - 0.56f));
                else c = C(HOT, 2 + (0.56f - v) * 0 + (1 - n3) * 7 + (v) * 4);
                if (std::fabs(v - 0.56f) < 0.02f) c = C(HOT, 4);
            } else {  // water
                float v = n1 * 0.5f + n2 * 0.5f;
                c = mix(C(BLUE, 9), C(TEAL, 9), smooth(0.3f, 0.7f, v));
                float caustic = smooth(0.92f, 1.0f, 1 - std::fabs(n1 - n2) * 3);
                c = mix(c, C(TEAL, 2.5f), caustic * 0.8f);
            }
            im.at(x, y) = c;
        }
    return im;
}

// ---------------------------------------------------------------------------
// MAP03 "The Hollow Wards": living flesh, rotting lab tiles, crypts, blood sky
// ---------------------------------------------------------------------------

// Tileable cellular (Worley) noise with one jittered feature point per cell.
// f1/f2 are distances (in cell units) to the nearest / second-nearest point.
void cellular(float x, float y, int w, int h, int cx, int cy, int seed, float& f1, float& f2, uint32_t& id,
              float sx = 1, float sy = 1) {
    float fx = x * cx / w, fy = y * cy / h;
    int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    f1 = f2 = 1e9f;
    id = 0;
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            int gx = ix + dx, gy = iy + dy;
            int wx = ((gx % cx) + cx) % cx, wy = ((gy % cy) + cy) % cy;
            float px = gx + 0.15f + 0.7f * hashf(wx, wy, seed), py = gy + 0.15f + 0.7f * hashf(wx, wy, seed + 1);
            float ddx = (px - fx) * sx, ddy = (py - fy) * sy;
            float d = std::sqrt(ddx * ddx + ddy * ddy);
            if (d < f1) {
                f2 = f1;
                f1 = d;
                id = hash3(wx, wy, seed);
            } else if (d < f2) {
                f2 = d;
            }
        }
}

// Thin ridged lines (veins, cracks): 1 on the line, 0 away from it.
float ridgeLines(float x, float y, int w, int h, int cx, int cy, int seed, float width) {
    float n = fbm(x, y, w, h, cx, cy, 4, seed, 0.5f);
    float r = 1 - std::fabs(n * 2 - 1);
    return smooth(1 - width, 1.0f, r);
}

// Per-pixel light factor from a wrapped height field (light from the upper left).
std::vector<float> heightLight(const std::vector<float>& hf, int w, int h, float k) {
    std::vector<float> out((size_t)w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float gx = hf[(size_t)y * w + (x + 1) % w] - hf[(size_t)y * w + (x + w - 1) % w];
            float gy = hf[(size_t)((y + 1) % h) * w + x] - hf[(size_t)((y + h - 1) % h) * w + x];
            out[(size_t)y * w + x] = 1.0f - (gx * 0.8f + gy * 1.0f) * k;
        }
    return out;
}

// Living flesh: lumpy cells with creases, wet highlights, magenta pustules and
// bioluminescent cyan veins whose glow travels upward across `nframes` frames.
ImageRGB texFlesh(int w, int h, int seed, int frame, int nframes, float darkness = 0) {
    float ph = nframes > 0 ? (float)frame / nframes : 0.f;
    float swell = 1 + 0.08f * std::sin(2 * PI * ph);
    int cells = std::max(3, w / 20), cellsY = std::max(3, h / 20);
    size_t n = (size_t)w * h;
    std::vector<float> hf(n), crease(n), vein(n), pust(n);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            // domain warp so the lumps become irregular, organic shapes
            float wx = x + (fbm((float)x, (float)y, w, h, std::max(2, w / 32), std::max(2, h / 32), 3, seed + 50) - 0.5f) * 22;
            float wy = y + (fbm((float)x, (float)y, w, h, std::max(2, w / 32), std::max(2, h / 32), 3, seed + 51) - 0.5f) * 22;
            float f1, f2;
            uint32_t id;
            cellular(wx, wy, w, h, cells, cellsY, seed, f1, f2, id);
            float bulge = 1 - clampf(f1 * 0.9f, 0, 1);
            float edge = smooth(0.0f, 0.38f, f2 - f1);
            float detail = fbm((float)x, (float)y, w, h, std::max(2, w / 8), std::max(2, h / 8), 4, seed + 7);
            float wrinkle = ridgeLines(wx, wy, w, h, std::max(2, w / 16), std::max(2, h / 16), seed + 60, 0.22f);
            size_t k = (size_t)y * w + x;
            float v1 = ridgeLines(wx, wy, w, h, 3, std::max(3, 3 * h / w), seed + 20, 0.075f);
            float v2 = ridgeLines((float)x, (float)y, w, h, std::max(2, w / 16), std::max(2, h / 16), seed + 30, 0.05f) * 0.55f;
            vein[k] = std::max(v1, v2);
            hf[k] = (bulge * 0.45f + edge * 0.3f) * swell + detail * 0.35f - wrinkle * 0.12f + vein[k] * 0.12f;
            crease[k] = edge;
            pust[k] = ((id & 255) < 26) ? smooth(0.22f, 0.05f, f1) : 0.f;
        }
    std::vector<float> light = heightLight(hf, w, h, 4.5f);
    ImageRGB im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            size_t k = (size_t)y * w + x;
            float hv = clampf(hf[k], 0, 1.2f);
            RGB c = mix(C(RED, 13 + darkness), C(RED, 7 + darkness), clampf(hv, 0, 1));
            c = mix(c, C(MAGENTA, 6.5f + darkness), smooth(0.82f, 1.1f, hv) * 0.45f);
            float l = clampf(light[k], 0.4f, 1.6f);
            c = c * l * (0.62f + 0.38f * crease[k]);
            float spec = clampf(l - 1.22f, 0, 1);
            c = mix(c, C(MAGENTA, 3), spec * 0.55f);
            float glow = 0.5f + 0.5f * std::sin(2 * PI * (ph + (float)y / h + (float)x / w));
            RGB vc = mix(C(TEAL, 7.5f), C(TEAL, 1.0f), glow);
            c = mix(c, vc, vein[k] * (0.6f + 0.4f * glow));
            c = mix(c, C(MAGENTA, 1.5f), pust[k]);
            im.at(x, y) = c;
        }
    return im;
}

// Pale grimy hospital tiles (grout lines every `tile` px), cracks and grime.
ImageRGB wardTiles(int w, int h, int tile, int seed, bool checker) {
    ImageRGB im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int tx = x / tile, ty = y / tile, lx = x % tile, ly = y % tile;
            float grime = fbm((float)x, (float)y, w, h, std::max(1, w / 16), std::max(1, h / 16), 4, seed);
            RGB c;
            if (lx == 0 || ly == 0) {
                c = C(OLIVE, 11) * (0.7f + 0.4f * grime);
            } else {
                float t = hashf(tx, ty, seed + 3);
                c = mix(C(OLIVE, 4.5f), C(GRAY, 5.5f), t);
                if (checker && ((tx + ty) & 1)) c = mix(C(OLIVE, 7), C(GRAY, 8), t);
                c = c * bevel(lx - 1, ly - 1, tile - 1, tile - 1, 1, 1.12f, 0.82f);
                c = c * (0.72f + 0.38f * grime - hashf(x, y, seed + 9) * 0.06f);
                if (hashf(tx, ty, seed + 5) < 0.12f) c = c * 0.78f;  // a stained tile
            }
            float crack = ridgeLines((float)x, (float)y, w, h, std::max(1, w / 32), std::max(1, h / 32), seed + 40, 0.035f);
            if (fbm((float)x, (float)y, w, h, 2, 2, 2, seed + 41) > 0.5f) c = c * (1 - 0.55f * crack);
            im.at(x, y) = c;
        }
    return im;
}

// Vertical blood drips (wrapping vertically so the texture still tiles).
void bloodDrips(ImageRGB& im, int count, int seed) {
    for (int i = 0; i < count; ++i) {
        int x0 = (int)(hashf(i, 0, seed) * im.w);
        int y0 = (int)(hashf(i, 1, seed) * im.h);
        int len = 20 + (int)(hashf(i, 2, seed) * im.h * 0.6f);
        float wdt = 1.2f + hashf(i, 3, seed) * 1.6f;
        for (int t = 0; t < len; ++t) {
            float wob = std::sin((t + i * 7) * 0.21f) * 0.8f;
            float taper = t < len - 6 ? 1.f : (len - t) / 6.f;
            float ww = wdt * (0.6f + 0.4f * taper);
            for (int dx = -2; dx <= 2; ++dx) {
                float d = std::fabs(dx - wob);
                if (d > ww) continue;
                RGB c = d < ww * 0.4f ? C(RED, 6.5f) : C(RED, 9.5f);
                im.wrap(x0 + dx, y0 + t) = mix(im.wrap(x0 + dx, y0 + t), c, 0.85f);
            }
        }
        // the blob that started it
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -3; dx <= 3; ++dx)
                if (dx * dx + dy * dy * 2 <= 7) im.wrap(x0 + dx, y0 + dy) = C(RED, 8 + hashf(dx, dy, seed + i) * 2);
    }
}

ImageRGB texVeins1() {
    ImageRGB tiles = wardTiles(64, 128, 16, 7100, false);
    ImageRGB flesh = texFlesh(64, 128, 7110, 0, 0, 0.5f);
    ImageRGB im(64, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            float g = fbm((float)x, (float)y, 64, 128, 2, 4, 4, 7120, 0.55f);
            float m = smooth(0.47f, 0.58f, g);
            float rot = smooth(0.38f, 0.47f, g) * (1 - m);
            RGB c = tiles.at(x, y) * (1 - 0.45f * rot);
            c = mix(c, C(BROWN, 12), rot * 0.35f);
            c = mix(c, flesh.at(x, y), m);
            im.at(x, y) = c;
        }
    // bright cyan vein runners crawling across the tiles
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            float v = ridgeLines((float)x, (float)y, 64, 128, 2, 4, 7130, 0.05f);
            float near = smooth(0.3f, 0.5f, fbm((float)x, (float)y, 64, 128, 2, 4, 4, 7120, 0.55f));
            im.at(x, y) = mix(im.at(x, y), C(TEAL, 2.5f), v * near * 0.9f);
        }
    return im;
}

ImageRGB texWardTile() {
    ImageRGB im = wardTiles(64, 128, 16, 7200, false);
    bloodDrips(im, 5, 7210);
    return im;
}

ImageRGB texCrypt1() {
    const int W = 128, H = 128;
    ImageRGB im(W, H);
    // block layout: 4 rows of 32, each row split into blocks of 32/48/64 summing to 128
    int splits[4][4];
    for (int r = 0; r < 4; ++r) {
        int x = (int)(hashf(r, 0, 7300) * 32);
        for (int k = 0; k < 4; ++k) {
            splits[r][k] = x % W;
            x += 32 + (int)(hashf(r, k + 1, 7300) * 2) * 16;
        }
    }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            int r = y / 32, ly = y % 32;
            int col = 0, start = splits[r][0];
            for (int k = 0; k < 4; ++k) {
                int s0 = splits[r][k];
                if (((x - s0 + W) % W) < ((splits[r][(k + 1) % 4] - s0 + W) % W ? (splits[r][(k + 1) % 4] - s0 + W) % W : W)) {
                    col = k;
                    start = s0;
                    break;
                }
            }
            int lx = (x - start + W) % W;
            int bw = (splits[r][(col + 1) % 4] - start + W) % W;
            if (bw == 0) bw = W;
            float n = fbm((float)x, (float)y, W, H, 16, 16, 5, 7310, 0.55f);
            float grain = ridgeLines((float)x, (float)y, W, H, 8, 8, 7320, 0.08f);
            RGB c;
            if (lx < 2 || ly < 2) {
                c = C(NIGHT, 14.5f) * (0.8f + 0.4f * n);
            } else {
                float t = hashf(col, r, 7330);
                c = mix(C(GRAY, 10.5f), C(NIGHT, 10), 0.35f + 0.4f * t);
                c = c * (0.7f + 0.55f * n) * (1 - 0.3f * grain);
                c = c * bevel(lx - 2, ly - 2, bw - 2, 30, 2, 1.25f, 0.6f);
            }
            im.at(x, y) = c;
        }
    // two arched niches with a guttering candle in each
    for (int nI = 0; nI < 2; ++nI) {
        float cx = 32 + nI * 64, top = 46, bottom = 100, hw = 12;
        for (int y = 30; y < 106; ++y)
            for (int x = (int)(cx - hw - 3); x <= (int)(cx + hw + 3); ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f;
                float inside = 0;
                // arch: semicircle above `top`, straight sides below
                float d;
                if (dy < top) d = std::sqrt(dx * dx + (dy - top) * (dy - top)) - hw;
                else d = std::fabs(dx) - hw;
                if (dy > bottom) d = std::max(d, dy - bottom);
                if (d < 0) inside = 1;
                if (inside > 0) {
                    float depth = clampf(-d / 6.f, 0, 1);
                    RGB c = mix(C(NIGHT, 12), C(NIGHT, 15), depth);
                    if (dx < -hw + 3 && dy > top) c = c * 1.3f;  // lit inner side
                    im.at(x, y) = c;
                } else if (d < 2.5f) {
                    // rim: light on the upper left, shadow on the lower right
                    float rim = (dx + (dy - top)) < 0 ? 1.35f : 0.6f;
                    im.at(x, y) = im.at(x, y) * rim;
                }
            }
        // candle stub + flame
        fillRect(im, (int)cx - 2, (int)bottom - 12, (int)cx + 1, (int)bottom - 1, C(BONE, 4));
        for (int y = (int)bottom - 20; y < (int)bottom - 12; ++y)
            for (int x = (int)cx - 3; x <= (int)cx + 2; ++x) {
                float fx = (x + 0.5f - cx) / 2.2f, fy = (y + 0.5f - (bottom - 15)) / 4.f;
                float f = fx * fx + fy * fy;
                if (f < 1) im.at(x, y) = C(HOT, f < 0.35f ? 1 : 4);
            }
        // warm glow on the niche back
        for (int y = (int)bottom - 34; y < (int)bottom; ++y)
            for (int x = (int)(cx - hw); x <= (int)(cx + hw); ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - (bottom - 16);
                float g = clampf(1 - std::sqrt(dx * dx + dy * dy) / 14.f, 0, 1);
                if (im.at(x, y).r < 120) im.at(x, y) = mix(im.at(x, y), C(ORANGE, 9), g * 0.5f);
            }
    }
    return im;
}

ImageRGB texBoneWall() {
    const int W = 64, H = 128;
    size_t n = (size_t)W * H;
    std::vector<float> hf(n), gap(n), hole(n), crack(n);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float wx = x + (fbm((float)x, (float)y, W, H, 2, 4, 3, 7430) - 0.5f) * 10;
            float wy = y + (fbm((float)x, (float)y, W, H, 2, 4, 3, 7431) - 0.5f) * 10;
            float f1, f2, g1, g2;
            uint32_t id, id2;
            cellular(wx, wy, W, H, 3, 10, 7400, f1, f2, id, 0.45f, 1.0f);  // long horizontal bones
            cellular(wx, wy, W, H, 6, 12, 7410, g1, g2, id2, 1.0f, 0.8f);  // knuckle-like nubs
            float e1 = smooth(0.0f, 0.3f, f2 - f1), e2 = smooth(0.0f, 0.25f, g2 - g1);
            size_t k = (size_t)y * W + x;
            bool small = (id2 & 255) < 60;
            float e = small ? std::min(e1, e2) : e1;
            float core = small ? g1 : f1;
            hf[k] = e * (1.05f - 0.6f * core);
            gap[k] = e;
            hole[k] = ((id & 255) < 50 && f1 < 0.11f) ? smooth(0.11f, 0.06f, f1) : 0.f;
            crack[k] = ridgeLines((float)x, (float)y, W, H, 4, 8, 7440, 0.03f);
        }
    std::vector<float> light = heightLight(hf, W, H, 7.f);
    ImageRGB im(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            size_t k = (size_t)y * W + x;
            float stain = fbm((float)x, (float)y, W, H, 4, 8, 4, 7420);
            RGB c = mix(C(BONE, 4.5f), C(BONE, 11), clampf(1 - hf[k], 0, 1));
            c = mix(c, C(BROWN, 8), smooth(0.5f, 0.78f, stain) * 0.55f);
            c = c * clampf(light[k], 0.45f, 1.45f);
            c = c * (1 - 0.45f * crack[k] * smooth(0.3f, 0.6f, gap[k]));
            if (gap[k] < 0.35f) c = mix(mix(C(BROWN, 14.5f), C(RED, 13.5f), 0.55f), c, smooth(0.08f, 0.35f, gap[k]));
            c = mix(c, mix(C(RED, 12), C(BROWN, 14), 0.4f), hole[k]);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB texGlass1() {
    const int W = 64, H = 128;
    ImageRGB im(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            bool frame = x < 5 || x > 58 || y < 5 || y > 122 || (y >= 62 && y <= 65);
            if (frame) {
                int lx = x < 5 ? x : (x > 58 ? x - 59 : 2), ly = y < 5 ? y : (y > 122 ? y - 123 : (y >= 62 ? y - 62 : 2));
                float f = 1.0f;
                if (x < 5 || x > 58) f = bevel(lx, 0, 5, 1, 1, 1.3f, 0.55f);
                else f = bevel(0, ly, 1, (y >= 62 && y <= 65) ? 4 : 5, 1, 1.3f, 0.55f);
                im.at(x, y) = C(STEEL, 9) * f * (0.85f + 0.3f * hashf(x, y, 7500));
                continue;
            }
            int py0 = y < 62 ? 5 : 66, py1 = y < 62 ? 61 : 122;
            float t = (float)(y - py0) / (py1 - py0);
            float cloud = fbm((float)x, (float)y, W, H, 4, 8, 4, 7510);
            RGB c = mix(C(TEAL, 7.5f), C(BLUE, 9.5f), t * 0.7f + cloud * 0.3f);
            float s = std::fmod((x + y * 0.55f) / 38.f + 10.f, 1.f);
            if (s > 0.08f && s < 0.16f) c = mix(c, C(TEAL, 3), 0.6f);
            if (s > 0.2f && s < 0.23f) c = mix(c, C(TEAL, 4), 0.4f);
            float edge = std::min({x - 5.f, 58.f - x, (float)(y - py0), (float)(py1 - y)});
            if (edge < 3) c = c * (0.75f + 0.08f * edge);  // grime in the corners of the pane
            im.at(x, y) = c;
        }
    // spider-web crack in the lower pane
    float cx = 41, cy = 93;
    for (int i = 0; i < 9; ++i) {
        float a = i * 2 * PI / 9 + hashf(i, 0, 7520) * 0.5f;
        float len = 14 + hashf(i, 1, 7520) * 22;
        for (float r = 0; r < len; r += 0.35f) {
            float jit = (hashf(i, (int)r, 7521) - 0.5f) * 0.9f;
            int x = (int)(cx + std::cos(a) * r + jit), y = (int)(cy + std::sin(a) * r + jit);
            if (x > 5 && x < 58 && y > 66 && y < 122) im.at(x, y) = C(TEAL, 1);
        }
    }
    for (float rr : {5.f, 11.f}) {
        for (float a = 0; a < 2 * PI; a += 0.02f) {
            float w = rr * (0.85f + 0.3f * std::sin(a * 9 + rr));
            int x = (int)(cx + std::cos(a) * w), y = (int)(cy + std::sin(a) * w);
            if (x > 5 && x < 58 && y > 66 && y < 122) im.at(x, y) = C(TEAL, 2);
        }
    }
    return im;
}

ImageRGB texCage1() {
    const int W = 64, H = 128;
    ImageRGB im(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            int lx = x % 16;
            float off = lx - 7.5f;
            bool bar = std::fabs(off) <= 2.5f;
            bool band = y < 6 || y > 121 || (y >= 60 && y <= 65);
            if (!bar && !band) {
                im.alpha[(size_t)y * W + x] = 0;
                continue;
            }
            float n = fbm((float)x, (float)y, W, H, 8, 16, 4, 7600);
            float sh;
            if (band) {
                int by = y < 6 ? y : (y > 121 ? y - 122 : y - 60);
                sh = by == 0 ? 5 : (by >= 4 ? 11.5f : 8);
            } else {
                sh = 8 - std::cos(off / 2.5f * PI * 0.5f) * 3.5f + (off > 0 ? off * 0.8f : 0);
            }
            RGB c = C(STEEL, sh) * (0.85f + 0.3f * n);
            float rust = smooth(0.45f, 0.7f, n);
            c = mix(c, C(RUST, sh - 1), rust * 0.8f);
            if (hashf(x, y, 7610) > 0.96f) c = C(RUST, 11);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB texFleshSwitch(bool on) {
    ImageRGB im = texFlesh(64, 128, 7700, 0, 0, 0.6f);
    float cx = 32, cy = 62, rx = 16, ry = 10.5f;
    for (int y = 44; y < 82; ++y)
        for (int x = 8; x < 56; ++x) {
            float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d > 1.35f) continue;
            if (d > 1.0f) {  // swollen rim around the socket
                float t = (d - 1.0f) / 0.35f;
                im.at(x, y) = mix(C(MAGENTA, 6.5f), im.at(x, y), t) * (dy < 0 ? 1.15f : 0.8f);
                continue;
            }
            if (!on) {
                // closed: puffy lids meeting along a curved seam
                float seam = (y + 0.5f) - (cy + 2.0f - 2.5f * dx * dx);
                float dome = std::sqrt(clampf(1 - d * d, 0, 1));
                RGB c = mix(C(RED, 10), C(MAGENTA, 7), dome * 0.5f) * (0.75f + 0.45f * dome);
                if (seam < 0) c = c * (1.0f + 0.25f * dy * -1);  // upper lid catches the light
                if (std::fabs(seam) < 1.0f) c = C(RED, 14.5f);
                else if (std::fabs(seam) < 2.0f) c = c * 0.7f;
                // lashes hanging below the seam
                if (seam >= 1.0f && seam < 4.0f && std::fabs(dx) < 0.85f && ((x * 3) % 4) == 0) c = C(RED, 15);
                im.at(x, y) = c;
            } else {
                // open: veined sclera, glowing magenta iris, slit pupil
                float ix = x + 0.5f - cx, iy = y + 0.5f - cy;
                float ir = std::sqrt(ix * ix + iy * iy);
                RGB c = C(BONE, 3 + d * 4);
                float v = ridgeLines((float)x, (float)y, 64, 128, 8, 16, 7710, 0.05f);
                c = mix(c, C(RED, 6), v * smooth(0.4f, 0.95f, d));
                if (ir < 9) c = mix(c, C(MAGENTA, 5), clampf((9 - ir) / 2.5f, 0, 1) * 0.6f);  // halo
                if (ir < 6.5f) c = C(MAGENTA, 0.5f + ir * 0.6f);
                if (std::fabs(ix) < 1.1f && std::fabs(iy) < 5.5f) c = C(GRAY, 15);
                if ((ix + 2.5f) * (ix + 2.5f) + (iy + 2.5f) * (iy + 2.5f) < 1.6f) c = C(GRAY, 0);
                // upper lid shadow
                if (iy < 0 && d > 0.75f) c = c * 0.8f;
                im.at(x, y) = c;
            }
        }
    return im;
}

ImageRGB texDoorFlesh() {
    ImageRGB im = texDoor1(-1);
    ImageRGB flesh = texFlesh(64, 128, 7800, 0, 0, 0.3f);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 64; ++x) {
            float g = fbm((float)x, (float)y, 64, 128, 2, 4, 4, 7810, 0.55f);
            float bias = clampf(1 - y / 46.f, 0, 1) * 0.35f + ((x < 9 || x > 54) ? 0.18f : 0.f);
            float tendril = ridgeLines((float)x, (float)y * 0.5f, 64, 64, 4, 2, 7820, 0.18f) * clampf(1 - y / 100.f, 0, 1);
            float m = smooth(0.52f, 0.6f, g + bias + tendril * 0.25f);
            float rim = smooth(0.46f, 0.52f, g + bias) * (1 - m);
            RGB c = im.at(x, y) * (1 - 0.5f * rim);
            im.at(x, y) = mix(c, flesh.at(x, y), m);
        }
    return im;
}

ImageRGB texConvWall() {
    ImageRGB im(64, 32);
    brushed(im, C(STEEL, 10), 7900, 0.3f);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            if (y < 3 || y > 28) {
                im.at(x, y) = (((x + y) / 3) & 1) ? C(YELLOW, 4.5f) : C(GRAY, 14);
                continue;
            }
            // chevrons ">" pointing toward +x, one every 16 px
            int lx = x % 16;
            float dy = std::fabs(y - 15.5f);
            float d = (12 - lx) - dy * 0.55f;
            if (d >= 0 && d < 4 && dy < 9) im.at(x, y) = C(YELLOW, d < 1 ? 2.5f : 4.5f);
            else if (d >= 4 && d < 5 && dy < 9) im.at(x, y) = C(GRAY, 14);
        }
    for (int i = 0; i < 4; ++i) {
        rivet(im, 8.f + i * 16, 5.5f, 1.0f, C(STEEL, 5));
        rivet(im, 8.f + i * 16, 26.5f, 1.0f, C(STEEL, 5));
    }
    return im;
}

// Blood-red sky: black zenith, crimson horizon glow, a huge pale moon, black clouds
// rim-lit by the moon, and a skyline of dead spires. Tiles horizontally.
ImageRGB skyBlood(int seed, bool moon, float mx, float my, float mr) {
    const int W = 256, H = 128, horizon = 100;
    ImageRGB im(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float t = (float)y / horizon;
            RGB top(8, 0, 3), mid(96, 6, 12), low(240, 72, 24);
            RGB c = t < 0.62f ? mix(top, mid, t / 0.62f) : mix(mid, low, clampf((t - 0.62f) / 0.38f, 0, 1));
            float dmx = std::fabs(x + 0.5f - mx);
            dmx = std::min(dmx, W - dmx);
            float dm = std::sqrt(dmx * dmx + (y + 0.5f - my) * (y + 0.5f - my));
            if (moon) {
                float halo = clampf(1 - (dm - mr) / (mr * 1.6f), 0, 1);
                c = c + RGB(255, 110, 90) * (halo * halo * 0.55f);
                if (dm < mr) {
                    float crater = fbm((float)x, (float)y, W, H, 32, 16, 4, seed + 7);
                    float limb = std::sqrt(clampf(1 - (dm / mr) * (dm / mr), 0, 1));
                    RGB mc = mix(RGB(250, 226, 210), RGB(196, 132, 120), smooth(0.45f, 0.75f, crater));
                    c = mc * (0.55f + 0.45f * limb);
                }
            }
            float cl = fbm((float)x, (float)y * 1.6f, W, H, 8, 6, 5, seed, 0.55f);
            float band = smooth(0.04f, 0.3f, t) * (1 - smooth(0.88f, 1.0f, t));
            float dens = smooth(0.5f, 0.72f, cl) * band;
            RGB cloud = mix(RGB(6, 0, 2), RGB(46, 4, 8), clampf(t, 0, 1));
            if (moon) {
                float rim = clampf(1 - (dm - mr * 0.6f) / (mr * 1.4f), 0, 1) * smooth(0.5f, 0.58f, cl) * (1 - smooth(0.6f, 0.72f, cl));
                cloud = cloud + RGB(230, 70, 60) * rim;
            }
            c = mix(c, cloud, dens * 0.95f);
            if (t < 0.45f && dens < 0.05f && (!moon || dm > mr * 2.2f) && hashf(x, y, seed + 3) > 0.995f)
                c = RGB(255, 200, 200) * (0.5f + 0.4f * hashf(x, y, seed + 4));
            im.at(x, y) = c;
        }
    // skyline of dead spires and leaning towers
    for (int x = 0; x < W; ++x) {
        float base = horizon - 4 + 6 * fbm((float)x, 0, W, 1, 16, 1, 4, seed + 20);
        float spire = 0;
        int sx = x / 8;
        float hs = hashf(sx % 32, 0, seed + 21);
        if (hs > 0.72f) {
            float cxs = sx * 8 + 4, wd = 1.5f + hs * 2.5f;
            float d = std::fabs(x + 0.5f - cxs);
            if (d < wd) spire = (14 + hs * 26) * (1 - d / (wd * 1.6f));
        }
        float top = base - spire;
        for (int y = 0; y < H; ++y)
            if (y >= top) im.at(x, y) = mix(RGB(14, 2, 4), RGB(4, 0, 1), clampf((y - top) / 24.f, 0, 1));
    }
    return im;
}

// ---- MAP03 flats ----
ImageRGB flatBlood(int frame) {
    ImageRGB im(64, 64);
    float t = (float)frame;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float n1 = fbm(x + 16 * t, (float)y, 64, 64, 4, 4, 4, 8000);
            float n2 = fbm((float)x, y - 16 * t, 64, 64, 4, 4, 4, 8001);
            float n3 = fbm(x - 16 * t, y + 16 * t, 64, 64, 8, 8, 2, 8002);
            float v = n1 * 0.5f + n2 * 0.5f;
            RGB c = C(RED, 13.5f - v * 4.5f);
            float glint = std::fabs(n1 - n2);
            if (glint < 0.01f && n3 > 0.45f) c = mix(c, C(RED, 5), 0.6f);
            c = mix(c, C(RED, 7.5f), smooth(0.66f, 0.8f, v) * 0.5f);   // glossy swells
            c = mix(c, C(MAGENTA, 8), smooth(0.74f, 0.86f, n3) * 0.4f);
            if (n3 < 0.25f) c = c * 0.75f;  // clots
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatCrypt() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float f1, f2;
            uint32_t id;
            cellular((float)x, (float)y, 64, 64, 3, 3, 8100, f1, f2, id);
            float e = f2 - f1;
            float n = fbm((float)x, (float)y, 64, 64, 8, 8, 4, 8110);
            RGB c = mix(C(GRAY, 10), C(NIGHT, 9.5f), 0.3f + 0.4f * ((id & 255) / 255.f));
            c = c * (0.72f + 0.5f * n);
            if (e < 0.05f) c = C(NIGHT, 14.5f);
            else if (e < 0.1f) c = c * 0.75f;
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatIce() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float depth = fbm((float)x, (float)y, 64, 64, 4, 4, 4, 8200);
            float streak = fbm((float)((x + y) % 64), (float)y * 0.25f, 64, 16, 8, 1, 3, 8210);
            RGB c = mix(C(BLUE, 5.5f), C(TEAL, 2.5f), smooth(0.25f, 0.7f, depth));
            c = mix(c, C(GRAY, 0.5f), smooth(0.68f, 0.8f, streak) * 0.7f);
            float crack = ridgeLines((float)x, (float)y, 64, 64, 2, 2, 8220, 0.04f);
            c = mix(c, C(GRAY, 0), crack * 0.8f);
            if (hashf(x, y, 8230) > 0.985f) c = C(GRAY, 0);
            im.at(x, y) = c;
        }
    return im;
}

// Conveyor belt: chevrons point toward image row 0 (= world +y / north in this
// engine's flat mapping, where flat rows increase toward -y).
ImageRGB flatConveyor() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            RGB c;
            if (x < 4 || x > 59) {
                int lx = x < 4 ? x : x - 60;
                c = C(STEEL, 8) * bevel(lx, 0, 4, 1, 1, 1.3f, 0.6f);
            } else {
                int ly = y % 8;
                c = C(GRAY, 12.5f) * (0.9f + 0.15f * hashf(x, y, 8300));
                if (ly == 0) c = C(GRAY, 15);
                if (ly == 1) c = C(GRAY, 10.5f);
                float yl = (float)(y % 32);
                float dx = std::fabs(x + 0.5f - 32);
                float d = yl - (6 + dx * 0.6f);
                if (dx < 20 && d >= 0 && d < 5) c = C(YELLOW, d < 1.2f ? 2.5f : 4.5f);
                else if (dx < 20 && d >= 5 && d < 6) c = C(GRAY, 15);
            }
            im.at(x, y) = c;
        }
    for (int i = 0; i < 4; ++i) {
        rivet(im, 2.f, i * 16 + 8.f, 0.9f, C(STEEL, 5));
        rivet(im, 62.f, i * 16 + 8.f, 0.9f, C(STEEL, 5));
    }
    return im;
}

ImageRGB flatGlowFungus() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float n = fbm((float)x, (float)y, 64, 64, 8, 8, 4, 8400);
            RGB c = mix(C(NIGHT, 14), C(GRAY, 13), n) * (0.85f + 0.25f * n);
            float f1, f2;
            uint32_t id;
            cellular((float)x, (float)y, 64, 64, 6, 6, 8410, f1, f2, id);
            float size = 0.16f + ((id >> 8) & 255) / 255.f * 0.2f;
            int ramp = (id & 1) ? TEAL : MAGENTA;
            if ((id & 255) < 190) {
                if (f1 < size) c = C(ramp, 0.5f + f1 / size * 5);
                else if (f1 < size * 2.4f) c = mix(c, C(ramp, 9), (1 - (f1 - size) / (size * 1.4f)) * 0.55f);
            }
            if (hashf(x, y, 8420) > 0.992f) c = C(TEAL, 2);
            im.at(x, y) = c;
        }
    return im;
}

float segDist(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float t = clampf((wx * vx + wy * vy) / (vx * vx + vy * vy), 0, 1);
    float dx = wx - vx * t, dy = wy - vy * t;
    return std::sqrt(dx * dx + dy * dy);
}

// Glowing magenta sigil (rings, three interlocked triangles, ticks) on dark stone.
ImageRGB flatRune() {
    ImageRGB im = flatCrypt();
    const float cx = 32, cy = 32;
    std::vector<std::array<float, 4>> segs;
    for (int k = 0; k < 3; ++k) {
        float rot = k * 2 * PI / 9 - PI / 2;
        for (int v = 0; v < 3; ++v) {
            float a0 = rot + v * 2 * PI / 3, a1 = rot + (v + 1) * 2 * PI / 3;
            segs.push_back({cx + std::cos(a0) * 20.5f, cy + std::sin(a0) * 20.5f, cx + std::cos(a1) * 20.5f,
                            cy + std::sin(a1) * 20.5f});
        }
    }
    for (int i = 0; i < 18; ++i) {
        float a = i * 2 * PI / 18;
        float r0 = (i & 1) ? 23.f : 22.f;
        segs.push_back({cx + std::cos(a) * r0, cy + std::sin(a) * r0, cx + std::cos(a) * 25.5f, cy + std::sin(a) * 25.5f});
    }
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float px = x + 0.5f, py = y + 0.5f;
            float r = std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
            float d = std::min({std::fabs(r - 27), std::fabs(r - 21.5f), std::fabs(r - 4.0f)});
            for (auto& s : segs) d = std::min(d, segDist(px, py, s[0], s[1], s[2], s[3]));
            if (r < 2.5f) d = 0;
            RGB c = im.at(x, y);
            if (d < 0.75f) c = C(MAGENTA, 0.5f);
            else if (d < 1.6f) c = C(MAGENTA, 3.5f);
            else if (d < 5.0f) c = mix(c, C(MAGENTA, 8), (1 - (d - 1.6f) / 3.4f) * 0.55f);
            im.at(x, y) = c;
        }
    return im;
}

ImageRGB flatWardCeil() {
    ImageRGB im(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int lx = x % 32, ly = y % 32;
            float n = fbm((float)x, (float)y, 64, 64, 4, 4, 4, 8500);
            RGB c = C(GRAY, 6.5f) * bevel(lx, ly, 32, 32, 1, 1.15f, 0.7f) * (0.88f + 0.2f * n);
            float stain = fbm((float)x, (float)y, 64, 64, 2, 2, 4, 8510, 0.6f);
            if (stain > 0.6f) c = mix(c, C(BROWN, 7), 0.45f);
            if (std::fabs(stain - 0.6f) < 0.012f) c = C(BROWN, 9);  // tide ring
            im.at(x, y) = c;
        }
    // dead light fixture in the middle
    fillRect(im, 20, 25, 43, 38, C(STEEL, 9));
    bevelRect(im, 20, 25, 43, 38, 1, 1.3f, 0.55f);
    fillRect(im, 22, 27, 41, 36, C(GRAY, 13.5f));
    for (int i = 0; i < 7; ++i) {  // broken glass shards
        int sx = 22 + (int)(hashf(i, 0, 8520) * 18), sy = 27 + (int)(hashf(i, 1, 8520) * 8);
        im.at(sx, sy) = C(TEAL, 6);
        if (sx + 1 <= 41) im.at(sx + 1, sy) = C(GRAY, 9);
    }
    return im;
}

ImageRGB flatWardFloor() {
    ImageRGB im = wardTiles(64, 64, 16, 8600, true);
    // a dragged blood smear
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float cyv = 30 + (fbm((float)x, 0, 64, 1, 3, 1, 3, 8605) - 0.5f) * 26;
            float d = std::fabs(y + 0.5f - cyv);
            float streak = fbm((float)x, (float)y, 64, 64, 16, 2, 3, 8610);
            float wdt = 2.5f + 3.5f * fbm((float)x, 0, 64, 1, 4, 1, 3, 8615);
            float gaps = smooth(0.32f, 0.45f, fbm((float)x, 0, 64, 1, 4, 1, 2, 8620));
            if (d < wdt + 2) im.at(x, y) = mix(im.at(x, y), C(RED, 9 + streak * 3), 0.8f * gaps * smooth(wdt + 2, wdt - 1, d));
        }
    return im;
}

Image tileImg(const Image& src, int nx, int ny) {
    Image out(src.w * nx, src.h * ny);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) out.blit(src, i * src.w, j * src.h);
    return out;
}

}  // namespace

void genGraphics(WadWriter& w) {
    g_walls.clear();
    g_flats.clear();

    // ---- walls (TEXTURE1 order matters for ANIMDEFS ranges) ----
    addWall("BRICK1", bricks(64, 128, 32, 16, 2, C(RUST, 6.5f), C(RUST, 8.5f), C(BROWN, 11), 10, 0.3f));
    addWall("BRICK2", bricks(64, 128, 32, 32, 2, C(GRAY, 7.5f), C(STEEL, 8.5f), C(GRAY, 13), 20, 0.5f));
    addWall("METAL1", texMetal1());
    addWall("METAL2", texMetal2());
    addWall("TECH1", texTech1());
    addWall("TECH2", texTech2());
    addWall("STONE1", texStone1(128, 128, 30));
    addWall("STONE2", texStone2());
    addWall("WOOD1", texWood1());
    addWall("PIPE1", texPipe1());
    addWall("SUPPORT1", texSupport1());
    addWall("DOOR1", texDoor1(-1));
    addWall("DOOR2", texDoor2());
    addWall("DOORTRAK", texDoorTrak());
    addWall("DOORBLU", texDoor1(BLUE));
    addWall("DOORYEL", texDoor1(YELLOW));
    addWall("DOORRED", texDoor1(RED));
    addWall("SW1METAL", texSwitch(true, false));
    addWall("SW2METAL", texSwitch(true, true));
    addWall("SW1TECH", texSwitch(false, false));
    addWall("SW2TECH", texSwitch(false, true));
    addWall("STEP1", texStep1());
    addWall("LITE1", texLite1());
    addWall("GRATE1", texGrate1());
    addWall("SCREEN1", texScreen(0));
    addWall("SCREEN2", texScreen(1));
    addWall("SCREEN3", texScreen(2));
    addWall("PLAT1", texPlat1());
    addWall("HAZARD1", hazard(64, 64, 8, 40));
    addWall("CRATE1", texCrate1());
    g_walls.push_back({"EXITSIGN", texExitSign()});
    // MAP03 "The Hollow Wards"
    for (int f = 0; f < 3; ++f) addWall("FLESH" + std::to_string(f + 1), texFlesh(128, 128, 7000, f, 3));
    addWall("VEINS1", texVeins1());
    addWall("WARDTILE", texWardTile());
    addWall("CRYPT1", texCrypt1());
    addWall("BONEWALL", texBoneWall());
    addWall("GLASS1", texGlass1());
    addWall("CAGE1", texCage1());
    addWall("SW1FLESH", texFleshSwitch(false));
    addWall("SW2FLESH", texFleshSwitch(true));
    addWall("DOORFLSH", texDoorFlesh());
    addWall("DOORMAG", texDoor1(MAGENTA));
    addWall("CONVWALL", texConvWall());
    addWall("SKY1", skyPaint(256, 128, 100, 50, true), 10);
    addWall("SKYRED", skyBlood(8700, true, 176, 42, 30), 10);
    addWall("SKY3", skyBlood(8710, true, 60, 30, 16), 10);

    // ---- flats ----
    addFlat("FLOOR1", flatFloor1());
    addFlat("FLOOR2", flatFloor2());
    addFlat("FLOOR3", flatFloor3());
    addFlat("CEIL1", flatCeil1());
    addFlat("CEIL2", flatCeil2());
    addFlat("LIGHT1", flatLight1());
    addFlat("LIGHT2", flatLight2());
    addFlat("STEPF1", flatStep());
    addFlat("DIRT1", flatGround(3300, C(BROWN, 8), C(BROWN, 10), 0.04f));
    addFlat("GRASS1", flatGround(3400, C(OLIVE, 8), C(GREEN, 10), 0.02f));
    addFlat("ROCK1", texStone1(64, 64, 3500));
    addFlat("CRATETOP", flatCrateTop());
    addFlat("PLATF1", flatPlat());
    addFlat("TELEPAD", flatTelepad());
    addFlat("EXITF", flatExit());
    for (int f = 0; f < 4; ++f) addFlat("SLIME" + std::to_string(f + 1), flatLiquid(0, f));
    for (int f = 0; f < 4; ++f) addFlat("LAVA" + std::to_string(f + 1), flatLiquid(1, f));
    for (int f = 0; f < 4; ++f) addFlat("WATER" + std::to_string(f + 1), flatLiquid(2, f));
    // MAP03
    for (int f = 0; f < 4; ++f) addFlat("BLOOD" + std::to_string(f + 1), flatBlood(f));
    addFlat("FLESHF1", texFlesh(64, 64, 8800, 0, 0, 0.2f));
    addFlat("FLESHF2", texFlesh(64, 64, 8810, 0, 0, 1.2f));
    addFlat("WARDF1", flatWardFloor());
    addFlat("WARDC1", flatWardCeil());
    addFlat("CRYPTF1", flatCrypt());
    addFlat("ICE1", flatIce());
    addFlat("CONVEY1", flatConveyor());
    addFlat("GLOWF1", flatGlowFungus());
    addFlat("RUNEF1", flatRune());
    {
        ImageRGB sky(64, 64);
        for (auto& p : sky.px) p = RGB(30, 20, 60);
        addFlat("F_SKY1", sky, 0);
    }

    // ---- emit lumps ----
    Image title = titlePic();
    w.add("TITLEPIC", encodePatch(title, 0, 0));

    w.marker("P_START");
    for (auto& t : g_walls) w.add(t.name, encodePatch(t.img, 0, 0));
    w.marker("P_END");

    ByteWriter pn;
    pn.s32((int32_t)g_walls.size());
    for (auto& t : g_walls) pn.name8(t.name);
    w.add("PNAMES", pn.d);

    // TEXTURE1: a dummy first entry (index 0 is "no texture" in classic engines)
    struct TexDef { std::string name; int w, h, patch; };
    std::vector<TexDef> defs;
    defs.push_back({"TNBDUMMY", g_walls[0].img.w, g_walls[0].img.h, 0});
    for (size_t i = 0; i < g_walls.size(); ++i) defs.push_back({g_walls[i].name, g_walls[i].img.w, g_walls[i].img.h, (int)i});
    ByteWriter tx;
    tx.s32((int32_t)defs.size());
    size_t ofsTable = tx.size();
    for (size_t i = 0; i < defs.size(); ++i) tx.s32(0);
    for (size_t i = 0; i < defs.size(); ++i) {
        uint32_t ofs = (uint32_t)tx.size();
        for (int k = 0; k < 4; ++k) tx.d[ofsTable + i * 4 + k] = (uint8_t)(ofs >> (8 * k));
        tx.name8(defs[i].name);
        tx.s32(0);  // masked (unused)
        tx.s16(defs[i].w);
        tx.s16(defs[i].h);
        tx.s32(0);  // column directory (unused)
        tx.s16(1);  // patch count
        tx.s16(0);  // origin x
        tx.s16(0);  // origin y
        tx.s16(defs[i].patch);
        tx.s16(1);  // stepdir
        tx.s16(0);  // colormap
    }
    w.add("TEXTURE1", tx.d);

    w.marker("F_START");
    for (auto& f : g_flats) w.add(f.name, encodeFlat(f.img));
    w.marker("F_END");

    if (previewEnabled()) {
        savePreview("titlepic", title, 3);
        std::vector<Image> imgs;
        std::vector<std::string> labels;
        for (auto& t : g_walls) {
            imgs.push_back(t.img);
            labels.push_back(t.name);
        }
        saveSheet("walls", imgs, labels, 8, 2);
        imgs.clear();
        labels.clear();
        for (auto& t : g_walls)
            if (t.img.w <= 128 && t.name != "SKY1") {
                imgs.push_back(tileImg(t.img, 2, 2));
                labels.push_back(t.name);
            }
        saveSheet("walls_tiled", imgs, labels, 8, 1);
        imgs.clear();
        labels.clear();
        for (auto& f : g_flats) {
            imgs.push_back(tileImg(f.img, 2, 2));
            labels.push_back(f.name);
        }
        saveSheet("flats", imgs, labels, 8, 2);
        for (auto& t : g_walls) {
            if (t.name == "SKY1") savePreview("sky", tileImg(t.img, 2, 1), 2);
            if (t.name == "SKYRED") savePreview("sky_red", tileImg(t.img, 2, 1), 2);
            if (t.name == "SKY3") savePreview("sky3", tileImg(t.img, 2, 1), 2);
        }
        // MAP03 sheets (tiled 2x2 so seams are visible)
        const char* m3w[] = {"FLESH1", "FLESH2", "FLESH3", "VEINS1", "WARDTILE", "CRYPT1", "BONEWALL", "GLASS1",
                             "CAGE1", "SW1FLESH", "SW2FLESH", "DOORFLSH", "DOORMAG", "CONVWALL"};
        imgs.clear();
        labels.clear();
        for (const char* nm : m3w)
            for (auto& t : g_walls)
                if (t.name == nm) {
                    imgs.push_back(tileImg(t.img, 2, 2));
                    labels.push_back(t.name);
                }
        saveSheet("map03_walls", imgs, labels, 7, 1);
        const char* m3f[] = {"BLOOD1", "BLOOD2", "BLOOD3", "BLOOD4", "FLESHF1", "FLESHF2", "WARDF1", "WARDC1",
                             "CRYPTF1", "ICE1", "CONVEY1", "GLOWF1", "RUNEF1"};
        imgs.clear();
        labels.clear();
        for (const char* nm : m3f)
            for (auto& t : g_flats)
                if (t.name == nm) {
                    imgs.push_back(tileImg(t.img, 2, 2));
                    labels.push_back(t.name);
                }
        saveSheet("map03_flats", imgs, labels, 7, 2);
    }
}
