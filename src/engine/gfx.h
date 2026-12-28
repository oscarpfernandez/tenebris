// Graphics resources loaded from the WAD: palettes, colormaps, wall textures,
// flats, patches and sprite frame tables, plus texture/flat animations.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Decoded picture (patch), stored column-major: pixel(x,y) = pixels[x*height+y].
struct Patch {
    int width = 0, height = 0, leftOffset = 0, topOffset = 0;
    std::vector<uint8_t> pixels, mask;  // mask: 1 = opaque
};

struct Texture {
    std::string name;
    int width = 0, height = 0;
    std::vector<uint8_t> pixels, mask;  // column-major
};

struct SpriteFrame {
    bool valid = false;
    bool rotate = false;
    int lump[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    bool flip[8] = {};
};

struct SpriteDef {
    std::string name;
    std::vector<SpriteFrame> frames;
};

class Graphics {
public:
    bool init(std::string& err);

    // Palettes / colormaps
    int numPalettes = 0;
    uint8_t palettes[14][768] = {};
    std::vector<uint8_t> colormaps;  // numColormaps * 256
    int numColormaps = 0;
    const uint8_t* colormap(int i) const {
        if (i < 0) i = 0;
        if (i >= numColormaps) i = numColormaps - 1;
        return &colormaps[(size_t)i * 256];
    }
    int nearestColor(int r, int g, int b) const;  // in palette 0
    // 50% translucency table, index (background << 8) | foreground (Boom TRANMAP layout)
    std::vector<uint8_t> tranmap;

    // Wall textures. Index 0 means "no texture".
    std::vector<Texture> textures;
    std::vector<int> texTranslation;
    int textureNum(const std::string& name) const;  // -1 if unknown, 0 for "-"
    const Texture& tex(int i) const { return textures[texTranslation[i]]; }
    int switchPartner(int tex) const;  // SWITCHES lump pairs, else SW1xxx <-> SW2xxx; -1 if none

    // Flats (64x64)
    std::vector<std::vector<uint8_t>> flats;
    std::vector<std::string> flatNames;
    std::vector<int> flatTranslation;
    int flatNum(const std::string& name) const;  // -1 if unknown
    const uint8_t* flat(int i) const { return flats[flatTranslation[i]].data(); }
    int skyFlat = -1;
    int skyTexture = 0;

    // Sprites
    std::vector<SpriteDef> sprites;
    int spriteNum(const std::string& name4) const;  // -1 if absent

    // Patches by lump number (decoded on demand and cached)
    const Patch* patch(int lump);
    const Patch* patchByName(const std::string& name);

    void updateAnimations(int leveltime);

private:
    struct Anim {
        bool isTexture;
        int basepic, numpics, speed;
    };
    std::vector<Anim> anims_;
    std::unordered_map<std::string, int> texIndex_, flatIndex_, spriteIndex_;
    std::unordered_map<int, std::unique_ptr<Patch>> patchCache_;
    std::unordered_map<int, int> switchPairs_;  // Boom SWITCHES lump
    void loadSwitches();
    void buildTranmap();
    // Per-file pixel remap for add-on WADs that carry their own source palette (SRCPAL lump).
    std::vector<std::vector<uint8_t>> fileRemap_;
    void remapForFile(int lump, uint8_t* pixels, size_t n) const;

    void loadPalette();
    void loadTextures();
    void loadFlats();
    void loadSprites();
    void loadAnimations();
};

extern Graphics g_gfx;

bool decodePatch(const uint8_t* data, size_t len, Patch& out);
