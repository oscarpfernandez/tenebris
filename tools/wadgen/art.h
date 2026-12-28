// Shared helpers for procedural art: palette, 8-bit images, noise,
// picture (patch) encoding and PNG previews.
#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace art {

// ---- colour -----------------------------------------------------------------
struct RGB {
    float r = 0, g = 0, b = 0;
    RGB() {}
    RGB(float r_, float g_, float b_) : r(r_), g(g_), b(b_) {}
};
inline RGB operator+(RGB a, RGB b) { return RGB(a.r + b.r, a.g + b.g, a.b + b.b); }
inline RGB operator-(RGB a, RGB b) { return RGB(a.r - b.r, a.g - b.g, a.b - b.b); }
inline RGB operator*(RGB a, float s) { return RGB(a.r * s, a.g * s, a.b * s); }
inline RGB operator*(RGB a, RGB b) { return RGB(a.r * b.r, a.g * b.g, a.b * b.b); }
inline RGB mix(RGB a, RGB b, float t) { return a + (b - a) * t; }

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float smooth(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// The palette is 16 ramps x 16 shades: index = ramp*16 + shade, shade 0 brightest.
enum Ramp {
    GRAY, BROWN, RED, ORANGE, YELLOW, GREEN, OLIVE, TEAL,
    BLUE, PURPLE, MAGENTA, STEEL, RUST, BONE, HOT, NIGHT
};

const uint8_t* palette();                 // 768 bytes
RGB palColor(int index);                  // 0..255 floats
inline int rampIndex(int ramp, int shade) {
    if (shade < 0) shade = 0;
    if (shade > 15) shade = 15;
    return ramp * 16 + shade;
}
RGB rampColor(int ramp, float shade);     // continuous along a ramp (shade 0..15)
int nearest(RGB c);                       // nearest palette index (cached)
int nearestExact(RGB c);

// ---- images -------------------------------------------------------------------
// 8-bit indexed image; -1 = transparent.
struct Image {
    int w = 0, h = 0;
    std::vector<int16_t> px;
    Image() {}
    Image(int w_, int h_, int fill = -1) : w(w_), h(h_), px((size_t)w_ * h_, (int16_t)fill) {}
    int get(int x, int y) const { return (x < 0 || y < 0 || x >= w || y >= h) ? -1 : px[(size_t)y * w + x]; }
    void set(int x, int y, int v) {
        if (x >= 0 && y >= 0 && x < w && y < h) px[(size_t)y * w + x] = (int16_t)v;
    }
    // Copy `src` onto this image at (dx,dy), skipping transparent pixels.
    void blit(const Image& src, int dx, int dy);
    // Bounding box of opaque pixels; returns false if empty.
    bool bounds(int& x0, int& y0, int& x1, int& y1) const;
    Image crop(int x0, int y0, int x1, int y1) const;  // inclusive
};

// RGB image for texture synthesis; quantised to the palette at the end.
struct ImageRGB {
    int w = 0, h = 0;
    std::vector<RGB> px;
    std::vector<uint8_t> alpha;  // 1 = opaque
    ImageRGB() {}
    ImageRGB(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_), alpha((size_t)w_ * h_, 1) {}
    RGB& at(int x, int y) { return px[(size_t)y * w + x]; }
    const RGB& at(int x, int y) const { return px[(size_t)y * w + x]; }
    // wraps coordinates (for seamless textures)
    RGB& wrap(int x, int y) { return at(((x % w) + w) % w, ((y % h) + h) % h); }
    // Ordered dithering amplitude in 0..255 units (0 = none).
    Image quantize(float dither = 0) const;
};

// ---- noise (all tileable with the given integer periods) -------------------------
uint32_t hash3(int x, int y, int z);
float hashf(int x, int y, int seed);  // [0,1)
// Value noise on a lattice; x,y in lattice units; wraps at periodX/periodY.
float vnoise(float x, float y, int periodX, int periodY, int seed);
// Fractal noise over an image of size w,h with `cells` lattice cells at the
// lowest octave. Result roughly in [0,1].
float fbm(float px, float py, int w, int h, int cellsX, int cellsY, int octaves, int seed,
          float gain = 0.5f);

// ---- lumps ------------------------------------------------------------------------
std::vector<uint8_t> encodePatch(const Image& img, int leftOffset, int topOffset);
std::vector<uint8_t> encodeFlat(const Image& img);  // 64x64 raw

// ---- text (5x7 bitmap font, A-Z 0-9 and a little punctuation) --------------------
const char* const* glyph(char c);  // 7 strings of 5 chars, or nullptr
void drawText(Image& img, int x, int y, const std::string& s, int colour, int scale = 1);
int textWidth(const std::string& s, int scale = 1);

// ---- previews -----------------------------------------------------------------------
bool previewEnabled();
void savePreview(const std::string& name, const Image& img, int scale = 1);
// Grid of images with labels; transparent shown as a dark checkerboard.
void saveSheet(const std::string& name, const std::vector<Image>& imgs,
               const std::vector<std::string>& labels, int cols, int scale = 1);

}  // namespace art
