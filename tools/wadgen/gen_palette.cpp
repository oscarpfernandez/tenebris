// PLAYPAL (14 palettes) and COLORMAP (34 light maps) for the demo WAD.
#include <cmath>

#include "art.h"
#include "gen.h"

using namespace art;

void genPalette(WadWriter& w) {
    const uint8_t* base = palette();

    // PLAYPAL: 0 normal, 1-8 red (damage), 9-12 yellow (pickup), 13 green (radiation)
    ByteWriter pp;
    for (int p = 0; p < 14; ++p) {
        float tr = 0, tg = 0, tb = 0, f = 0;
        if (p >= 1 && p <= 8) { tr = 255; tg = 0; tb = 0; f = p / 9.f; }
        else if (p >= 9 && p <= 12) { tr = 215; tg = 186; tb = 69; f = (p - 8) * 0.125f; }
        else if (p == 13) { tr = 0; tg = 255; tb = 0; f = 0.125f; }
        for (int i = 0; i < 256; ++i) {
            float r = base[i * 3], g = base[i * 3 + 1], b = base[i * 3 + 2];
            pp.u8((int)std::lround(r + (tr - r) * f));
            pp.u8((int)std::lround(g + (tg - g) * f));
            pp.u8((int)std::lround(b + (tb - b) * f));
        }
    }
    w.add("PLAYPAL", pp.d);

    // COLORMAP: 0..31 fade to black, 32 inverted grey (invulnerability), 33 black.
    std::vector<uint8_t> cm(34 * 256);
    for (int l = 0; l < 32; ++l) {
        float f = (32 - l) / 32.f;
        for (int i = 0; i < 256; ++i) {
            RGB c = palColor(i) * f;
            cm[l * 256 + i] = (uint8_t)nearestExact(c);
        }
    }
    for (int i = 0; i < 256; ++i) {
        RGB c = palColor(i);
        float lum = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
        float v = 255 - lum;
        cm[32 * 256 + i] = (uint8_t)rampIndex(GRAY, (int)std::lround((255 - v) / 17.f));
        cm[33 * 256 + i] = (uint8_t)rampIndex(GRAY, 15);
    }
    w.add("COLORMAP", cm);

    if (previewEnabled()) {
        Image sw(16 * 8, 16 * 8);
        for (int i = 0; i < 256; ++i)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) sw.set((i % 16) * 8 + x, (i / 16) * 8 + y, i);
        savePreview("palette", sw, 3);
        Image cmi(256, 34 * 2);
        for (int l = 0; l < 34; ++l)
            for (int i = 0; i < 256; ++i) {
                cmi.set(i, l * 2, cm[l * 256 + i]);
                cmi.set(i, l * 2 + 1, cm[l * 256 + i]);
            }
        savePreview("colormap", cmi, 3);
    }
}
