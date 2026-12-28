#include "gfx.h"

#include <cctype>
#include <cstring>
#include <sstream>

#include "defs.h"

Graphics g_gfx;

bool decodePatch(const uint8_t* d, size_t len, Patch& p) {
    if (len < 8) return false;
    int w = rd16(d), h = rd16(d + 2);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || 8 + 4 * (size_t)w > len) return false;
    p.width = w;
    p.height = h;
    p.leftOffset = rd16(d + 4);
    p.topOffset = rd16(d + 6);
    p.pixels.assign((size_t)w * h, 0);
    p.mask.assign((size_t)w * h, 0);
    for (int x = 0; x < w; ++x) {
        size_t ofs = (uint32_t)rd32(d + 8 + 4 * x);
        int top = -1;
        int guard = 0;
        while (ofs < len && d[ofs] != 0xFF && guard++ < 512) {
            int delta = d[ofs];
            if (ofs + 1 >= len) break;
            int n = d[ofs + 1];
            // "tall patch" convention: a delta <= previous top is relative
            top = (delta <= top) ? top + delta : delta;
            if (ofs + 3 + n > len) break;
            for (int i = 0; i < n; ++i) {
                int y = top + i;
                if (y >= 0 && y < h) {
                    p.pixels[(size_t)x * h + y] = d[ofs + 3 + i];
                    p.mask[(size_t)x * h + y] = 1;
                }
            }
            ofs += n + 4;
        }
    }
    return true;
}

bool Graphics::init(std::string& err) {
    loadPalette();
    if (numPalettes == 0) {
        err = "no PLAYPAL lump found";
        return false;
    }
    loadTextures();
    loadFlats();
    loadSprites();
    loadAnimations();
    loadSwitches();
    buildTranmap();
    skyFlat = flatNum("F_SKY1");
    logMsg("graphics: %d textures, %d flats, %d sprites, %d colormaps\n", (int)textures.size() - 1,
           (int)flats.size(), (int)sprites.size(), numColormaps);
    return true;
}

void Graphics::remapForFile(int lump, uint8_t* pixels, size_t n) const {
    int f = g_wad.info(lump).file;
    if (f < 0 || f >= (int)fileRemap_.size() || fileRemap_[f].empty()) return;
    const uint8_t* m = fileRemap_[f].data();
    for (size_t i = 0; i < n; ++i) pixels[i] = m[pixels[i]];
}

void Graphics::loadPalette() {
    int l = g_wad.find("PLAYPAL");
    if (l < 0 || g_wad.size(l) < 768) return;
    numPalettes = (int)std::min<size_t>(14, g_wad.size(l) / 768);
    memcpy(palettes, g_wad.data(l), (size_t)numPalettes * 768);
    for (int i = numPalettes; i < 14; ++i) memcpy(palettes[i], palettes[0], 768);

    // Add-ons drawn in a different palette: map their pixels to the active palette.
    fileRemap_.assign(g_wad.fileCount(), {});
    for (int l = 0; l < g_wad.count(); ++l) {
        if (g_wad.name(l) != "SRCPAL" || g_wad.size(l) < 768) continue;
        int f = g_wad.info(l).file;
        if (!memcmp(g_wad.data(l), palettes[0], 768)) continue;
        const uint8_t* sp = g_wad.data(l);
        std::vector<uint8_t> m(256);
        for (int i = 0; i < 256; ++i) m[i] = (uint8_t)nearestColor(sp[i * 3], sp[i * 3 + 1], sp[i * 3 + 2]);
        fileRemap_[f] = m;
        logMsg("graphics: remapping %s to the active palette\n", g_wad.filePath(f).c_str());
    }

    int c = g_wad.find("COLORMAP");
    if (c >= 0 && g_wad.size(c) >= 256 * 32) {
        numColormaps = (int)std::min<size_t>(34, g_wad.size(c) / 256);
        colormaps.assign(g_wad.data(c), g_wad.data(c) + (size_t)numColormaps * 256);
    } else {
        // Synthesize light fades from the palette.
        numColormaps = 34;
        colormaps.resize(34 * 256);
        for (int m = 0; m < 34; ++m) {
            for (int i = 0; i < 256; ++i) {
                int r = palettes[0][i * 3], g = palettes[0][i * 3 + 1], b = palettes[0][i * 3 + 2];
                int out;
                if (m < 32) {
                    double f = (32 - m) / 32.0;
                    out = nearestColor((int)(r * f), (int)(g * f), (int)(b * f));
                } else if (m == 32) {
                    int gray = 255 - (r * 30 + g * 59 + b * 11) / 100;
                    out = nearestColor(gray, gray, gray);
                } else {
                    out = nearestColor(0, 0, 0);
                }
                colormaps[(size_t)m * 256 + i] = (uint8_t)out;
            }
        }
    }
}

int Graphics::nearestColor(int r, int g, int b) const {
    int best = 0, bestd = 1 << 30;
    for (int i = 0; i < 256; ++i) {
        int dr = palettes[0][i * 3] - r, dg = palettes[0][i * 3 + 1] - g, db = palettes[0][i * 3 + 2] - b;
        int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bestd) {
            bestd = d;
            best = i;
        }
    }
    return best;
}

const Patch* Graphics::patch(int lump) {
    if (lump < 0) return nullptr;
    auto it = patchCache_.find(lump);
    if (it != patchCache_.end()) return it->second.get();
    auto p = std::make_unique<Patch>();
    if (!decodePatch(g_wad.data(lump), g_wad.size(lump), *p)) {
        patchCache_[lump] = nullptr;
        return nullptr;
    }
    remapForFile(lump, p->pixels.data(), p->pixels.size());
    Patch* r = p.get();
    patchCache_[lump] = std::move(p);
    return r;
}

const Patch* Graphics::patchByName(const std::string& name) { return patch(g_wad.find(name)); }

void Graphics::loadTextures() {
    textures.clear();
    textures.push_back(Texture{"-", 1, 1, {0}, {0}});
    std::vector<int> pnames;
    int pn = g_wad.find("PNAMES");
    if (pn >= 0 && g_wad.size(pn) >= 4) {
        const uint8_t* d = g_wad.data(pn);
        int n = rd32(d);
        for (int i = 0; i < n && 4 + (size_t)(i + 1) * 8 <= g_wad.size(pn); ++i) {
            pnames.push_back(g_wad.find(readName8(d + 4 + i * 8)));
        }
    }
    for (const char* tl : {"TEXTURE1", "TEXTURE2"}) {
        int l = g_wad.find(tl);
        if (l < 0 || g_wad.size(l) < 4) continue;
        const uint8_t* d = g_wad.data(l);
        size_t len = g_wad.size(l);
        int n = rd32(d);
        for (int i = 0; i < n && 4 + (size_t)(i + 1) * 4 <= len; ++i) {
            size_t ofs = (uint32_t)rd32(d + 4 + i * 4);
            if (ofs + 22 > len) continue;
            const uint8_t* t = d + ofs;
            Texture tex;
            tex.name = readName8(t);
            tex.width = rd16(t + 12);
            tex.height = rd16(t + 14);
            int pc = rd16(t + 20);
            if (tex.width <= 0 || tex.height <= 0) continue;
            tex.pixels.assign((size_t)tex.width * tex.height, 0);
            tex.mask.assign((size_t)tex.width * tex.height, 0);
            for (int k = 0; k < pc && ofs + 22 + (size_t)(k + 1) * 10 <= len; ++k) {
                const uint8_t* mp = t + 22 + k * 10;
                int ox = rd16(mp), oy = rd16(mp + 2), pi = rd16(mp + 4);
                if (pi < 0 || pi >= (int)pnames.size()) continue;
                const Patch* p = patch(pnames[pi]);
                if (!p) continue;
                for (int x = 0; x < p->width; ++x) {
                    int tx = ox + x;
                    if (tx < 0 || tx >= tex.width) continue;
                    for (int y = 0; y < p->height; ++y) {
                        int ty = oy + y;
                        if (ty < 0 || ty >= tex.height) continue;
                        if (!p->mask[(size_t)x * p->height + y]) continue;
                        tex.pixels[(size_t)tx * tex.height + ty] = p->pixels[(size_t)x * p->height + y];
                        tex.mask[(size_t)tx * tex.height + ty] = 1;
                    }
                }
            }
            auto it = texIndex_.find(tex.name);
            if (it != texIndex_.end()) {
                textures[it->second] = std::move(tex);
            } else {
                texIndex_[tex.name] = (int)textures.size();
                textures.push_back(std::move(tex));
            }
        }
    }
    texTranslation.resize(textures.size());
    for (size_t i = 0; i < textures.size(); ++i) texTranslation[i] = (int)i;
}

int Graphics::textureNum(const std::string& name) const {
    if (name.empty() || name[0] == '-') return 0;
    auto it = texIndex_.find(toLumpName(name));
    return it == texIndex_.end() ? -1 : it->second;
}

void Graphics::buildTranmap() {
    int l = g_wad.find("TRANMAP");
    if (l >= 0 && g_wad.size(l) >= 65536) {
        tranmap.assign(g_wad.data(l), g_wad.data(l) + 65536);
        return;
    }
    tranmap.resize(65536);
    for (int bg = 0; bg < 256; ++bg) {
        const uint8_t* b = &palettes[0][bg * 3];
        for (int fg = bg; fg < 256; ++fg) {
            const uint8_t* f = &palettes[0][fg * 3];
            uint8_t c = (uint8_t)nearestColor((b[0] + f[0]) / 2, (b[1] + f[1]) / 2, (b[2] + f[2]) / 2);
            tranmap[(bg << 8) | fg] = c;
            tranmap[(fg << 8) | bg] = c;
        }
    }
}

// Boom SWITCHES lump: records of name1[9], name2[9], int16 episode; episode 0 ends the list.
void Graphics::loadSwitches() {
    switchPairs_.clear();
    int l = g_wad.find("SWITCHES");
    if (l < 0) return;
    const uint8_t* d = g_wad.data(l);
    size_t n = g_wad.size(l);
    for (size_t o = 0; o + 20 <= n; o += 20) {
        if (rd16(d + o + 18) == 0) break;
        std::string a((const char*)d + o, strnlen((const char*)d + o, 9));
        std::string b((const char*)d + o + 9, strnlen((const char*)d + o + 9, 9));
        int ta = textureNum(a), tb = textureNum(b);
        if (ta > 0 && tb > 0) {
            switchPairs_[ta] = tb;
            switchPairs_[tb] = ta;
        }
    }
}

int Graphics::switchPartner(int t) const {
    if (t <= 0 || t >= (int)textures.size()) return -1;
    auto it = switchPairs_.find(t);
    if (it != switchPairs_.end()) return it->second;
    const std::string& n = textures[t].name;
    if (n.size() < 4 || n[0] != 'S' || n[1] != 'W' || (n[2] != '1' && n[2] != '2')) return -1;
    std::string other = n;
    other[2] = n[2] == '1' ? '2' : '1';
    int o = textureNum(other);
    return o > 0 ? o : -1;
}

void Graphics::loadFlats() {
    flats.clear();
    flatNames.clear();
    for (int l : g_wad.namespaceLumps({"F_START", "FF_START"}, {"F_END", "FF_END"})) {
        if (g_wad.size(l) < 4096) continue;
        const std::string& n = g_wad.name(l);
        std::vector<uint8_t> data(g_wad.data(l), g_wad.data(l) + 4096);
        remapForFile(l, data.data(), data.size());
        auto it = flatIndex_.find(n);
        if (it != flatIndex_.end()) {
            flats[it->second] = std::move(data);
        } else {
            flatIndex_[n] = (int)flats.size();
            flats.push_back(std::move(data));
            flatNames.push_back(n);
        }
    }
    if (flats.empty()) {
        flats.push_back(std::vector<uint8_t>(4096, 0));
        flatNames.push_back("-");
    }
    flatTranslation.resize(flats.size());
    for (size_t i = 0; i < flats.size(); ++i) flatTranslation[i] = (int)i;
}

int Graphics::flatNum(const std::string& name) const {
    auto it = flatIndex_.find(toLumpName(name));
    return it == flatIndex_.end() ? -1 : it->second;
}

void Graphics::loadSprites() {
    sprites.clear();
    auto install = [&](const std::string& base, int frame, int rot, int lump, bool flip) {
        if (frame < 0 || frame >= 29 || rot < 0 || rot > 8) return;
        int si;
        auto it = spriteIndex_.find(base);
        if (it == spriteIndex_.end()) {
            si = (int)sprites.size();
            spriteIndex_[base] = si;
            sprites.push_back(SpriteDef{base, {}});
        } else {
            si = it->second;
        }
        SpriteDef& sd = sprites[si];
        if ((int)sd.frames.size() <= frame) sd.frames.resize(frame + 1);
        SpriteFrame& f = sd.frames[frame];
        f.valid = true;
        if (rot == 0) {
            f.rotate = false;
            for (int r = 0; r < 8; ++r) {
                f.lump[r] = lump;
                f.flip[r] = flip;
            }
        } else {
            if (!f.rotate) {
                for (int r = 0; r < 8; ++r) f.lump[r] = -1;
            }
            f.rotate = true;
            f.lump[rot - 1] = lump;
            f.flip[rot - 1] = flip;
        }
    };
    for (int l : g_wad.namespaceLumps({"S_START", "SS_START"}, {"S_END", "SS_END"})) {
        const std::string& n = g_wad.name(l);
        if (n.size() < 6) continue;
        std::string base = n.substr(0, 4);
        install(base, n[4] - 'A', n[5] - '0', l, false);
        if (n.size() >= 8) install(base, n[6] - 'A', n[7] - '0', l, true);
    }
    // Fill missing rotations so rendering never sees an empty slot.
    for (auto& sd : sprites) {
        for (auto& f : sd.frames) {
            if (!f.valid || !f.rotate) continue;
            for (int r = 0; r < 8; ++r) {
                if (f.lump[r] >= 0) continue;
                for (int k = 1; k < 8; ++k) {
                    int a = (r + k) & 7, b = (r - k + 8) & 7;
                    if (f.lump[a] >= 0) { f.lump[r] = f.lump[a]; f.flip[r] = f.flip[a]; break; }
                    if (f.lump[b] >= 0) { f.lump[r] = f.lump[b]; f.flip[r] = f.flip[b]; break; }
                }
            }
        }
    }
}

int Graphics::spriteNum(const std::string& name4) const {
    auto it = spriteIndex_.find(toLumpName(name4));
    return it == spriteIndex_.end() ? -1 : it->second;
}

void Graphics::loadAnimations() {
    anims_.clear();
    auto addAnim = [&](bool isTex, const std::string& first, const std::string& last, int speed) {
        int a = isTex ? textureNum(first) : flatNum(first);
        int b = isTex ? textureNum(last) : flatNum(last);
        if (a <= 0 && isTex) return;
        if (a < 0 || b < 0 || b <= a) return;
        anims_.push_back({isTex, a, b - a + 1, speed < 1 ? 1 : speed});
    };
    // Text ANIMDEFS: "flat FIRST LAST TICS" / "texture FIRST LAST TICS"
    for (int l = 0; l < g_wad.count(); ++l) {
        if (g_wad.name(l) != "ANIMDEFS") continue;
        std::istringstream in(g_wad.readText(l));
        std::string line;
        while (std::getline(in, line)) {
            auto c = line.find_first_of("#/");
            if (c != std::string::npos) line = line.substr(0, c);
            std::istringstream ls(line);
            std::string kind, first, last;
            int tics = 8;
            if (!(ls >> kind >> first >> last)) continue;
            ls >> tics;
            for (auto& ch : kind) ch = (char)tolower(ch);
            addAnim(kind == "texture", first, last, tics);
        }
    }
    // Binary ANIMATED lump (Boom format): type, last[9], first[9], speed(int32)
    int al = g_wad.find("ANIMATED");
    if (al >= 0) {
        const uint8_t* d = g_wad.data(al);
        size_t len = g_wad.size(al);
        for (size_t o = 0; o + 23 <= len && d[o] != 0xFF; o += 23) {
            std::string last((const char*)d + o + 1, strnlen((const char*)d + o + 1, 8));
            std::string first((const char*)d + o + 10, strnlen((const char*)d + o + 10, 8));
            addAnim((d[o] & 1) != 0, first, last, rd32(d + o + 19));
        }
    }
}

void Graphics::updateAnimations(int leveltime) {
    for (const Anim& a : anims_) {
        for (int i = 0; i < a.numpics; ++i) {
            int pic = a.basepic + (leveltime / a.speed + i) % a.numpics;
            if (a.isTexture) texTranslation[a.basepic + i] = pic;
            else flatTranslation[a.basepic + i] = pic;
        }
    }
}
