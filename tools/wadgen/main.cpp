// wadgen: builds the original demo WAD (tenebris.wad).
//
//   wadgen -o tenebris.wad -assets assets [-preview previewdir]
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "gen.h"

std::string g_previewDir;

static bool readText(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Builds tenebris-roster.wad: a PWAD that adds Tenebris's original actors (definitions,
// sprites, creature/weapon sounds) to other WADs, with its source palette in SRCPAL so
// the engine can remap the art to the host WAD's palette.
static int buildRoster(const std::string& out, const std::string& assets) {
    WadWriter roster;
    WadWriter pal;
    genPalette(pal);
    for (auto& e : pal.entries())
        if (e.name == "PLAYPAL")
            roster.add("SRCPAL", std::vector<uint8_t>(e.data.begin(), e.data.begin() + 768));
    for (const char* f : {"thingdef.txt", "roster.txt"}) {
        std::string text;
        if (!readText(assets + "/" + f, text)) {
            fprintf(stderr, "wadgen: missing %s/%s\n", assets.c_str(), f);
            return 1;
        }
        roster.add("THINGDEF", text);
    }
    // Map-mechanics sounds stay with the host WAD.
    static const char* keep[] = {"DSDOROPN", "DSDORCLS", "DSBDOPN", "DSBDCLS", "DSPSTART", "DSPSTOP", "DSSTNMOV",
                                 "DSSWTCHN", "DSSWTCHX", "DSITEMUP", "DSWPNUP", "DSGETPOW", "DSNOWAY", "DSOOF",
                                 "DSPLPAIN", "DSPLDETH", "DSTELEPT", "DSSLOP", "DSSECRET"};
    WadWriter snd;
    genSounds(snd);
    for (auto& e : snd.entries()) {
        bool mech = false;
        for (const char* k : keep) mech |= e.name == k;
        if (!mech) roster.add(e.name, e.data);
    }
    WadWriter spr;
    genSprites(spr);
    for (auto& e : spr.entries()) roster.add(e.name, e.data);
    if (!roster.write(out, false)) {
        fprintf(stderr, "wadgen: cannot write %s\n", out.c_str());
        return 1;
    }
    printf("wadgen: wrote %s (%zu lumps)\n", out.c_str(), roster.count());
    return 0;
}

int main(int argc, char** argv) {
    std::string out = "tenebris.wad";
    std::string assets = "assets";
    std::string rosterOut;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-roster") && i + 1 < argc) rosterOut = argv[++i];
        else if (!strcmp(argv[i], "-assets") && i + 1 < argc) assets = argv[++i];
        else if (!strcmp(argv[i], "-preview") && i + 1 < argc) g_previewDir = argv[++i];
        else {
            fprintf(stderr, "usage: wadgen [-o out.wad] [-assets dir] [-preview dir] | -roster out.wad [-assets dir]\n");
            return 1;
        }
    }

    if (!rosterOut.empty()) return buildRoster(rosterOut, assets);

    WadWriter w;
    genPalette(w);

    const char* textLumps[][2] = {{"THINGDEF", "thingdef.txt"}, {"ANIMDEFS", "animdefs.txt"}};
    for (auto& t : textLumps) {
        std::string text;
        if (!readText(assets + "/" + t[1], text)) {
            fprintf(stderr, "wadgen: missing %s/%s\n", assets.c_str(), t[1]);
            return 1;
        }
        w.add(t[0], text);
    }

    genMaps(w);
    genSounds(w);
    genMusic(w);
    genGraphics(w);
    genSprites(w);

    if (!w.write(out, true)) {
        fprintf(stderr, "wadgen: cannot write %s\n", out.c_str());
        return 1;
    }
    printf("wadgen: wrote %s (%zu lumps)\n", out.c_str(), w.count());
    return 0;
}
