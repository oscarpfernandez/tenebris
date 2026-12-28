#include "savegame.h"

#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>

#include "actor.h"
#include "defs.h"
#include "game.h"
#include "gfx.h"
#include "level.h"
#include "player.h"
#include "sound.h"
#include "specials.h"

namespace savegame {
namespace {

const char kMagic[8] = {'T', 'N', 'B', 'S', 'A', 'V', 'E', '1'};
constexpr int kVersion = 2;
constexpr int32_t kEndMark = 0x21444E45;  // "END!"
std::string s_dir = "saves";

// Identifies the exact set of loaded WAD files (lump names and sizes, actor definitions):
// a save is only valid with the same data, since it stores state and texture indices.
int64_t wadSignature() {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    for (int l = 0; l < g_wad.count(); ++l) {
        const std::string& n = g_wad.name(l);
        uint32_t sz = (uint32_t)g_wad.size(l);
        mix(n.data(), n.size());
        mix(&sz, 4);
        if (n == "THINGDEF") mix(g_wad.data(l), g_wad.size(l));
    }
    return (int64_t)h;
}

std::string path(const std::string& slot) { return s_dir + "/" + slot + ".tsg"; }

bool readFile(const std::string& p, std::vector<uint8_t>& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    bool ok = out.empty() || fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

struct Header {
    int version = 0;
    int64_t signature = 0, time = 0;
    std::string description, map;
};

bool readHeader(SaveReader& r, Header& h) {
    char magic[8];
    r.raw(magic, 8);
    if (!r.ok() || memcmp(magic, kMagic, 8) != 0) return false;
    h.version = r.i32();
    h.signature = r.i64();
    h.time = r.i64();
    h.description = r.str();
    h.map = r.str();
    return r.ok();
}

void writeActor(SaveWriter& w, const Actor* a) {
    w.str(a->def->name);
    w.f64(a->x); w.f64(a->y); w.f64(a->z);
    w.f64(a->momx); w.f64(a->momy); w.f64(a->momz);
    w.f64(a->angle); w.f64(a->radius); w.f64(a->height);
    w.f64(a->floorz); w.f64(a->ceilingz); w.f64(a->dropoffz);
    w.i32(a->state); w.i32(a->tics); w.i32((int32_t)a->flags); w.i32(a->health);
    w.i32(a->movedir); w.i32(a->movecount); w.i32(a->reactiontime); w.i32(a->threshold); w.i32(a->chargeTics);
    w.u8(a->player != nullptr);
    const MapThing& m = a->spawnpoint;
    w.i32(m.x); w.i32(m.y); w.i32(m.angle); w.i32(m.type); w.i32(m.flags);
}

}  // namespace

void setDirectory(const std::string& dir) { s_dir = dir.empty() ? "saves" : dir; }
const std::string& directory() { return s_dir; }

Info info(const std::string& slot) {
    Info in;
    std::vector<uint8_t> d;
    if (!readFile(path(slot), d)) return in;
    SaveReader r(d.data(), d.size());
    Header h;
    if (!readHeader(r, h)) return in;
    in.exists = true;
    in.compatible = h.version == kVersion && h.signature == wadSignature();
    in.description = h.description;
    in.map = h.map;
    in.time = h.time;
    return in;
}

std::string newestSlot(const std::vector<std::string>& slots) {
    std::string best;
    int64_t bt = -1;
    for (auto& s : slots) {
        Info i = info(s);
        if (i.exists && i.compatible && i.time > bt) {
            bt = i.time;
            best = s;
        }
    }
    return best;
}

std::string label(const std::string& slot) {
    std::string name = slot == "auto" ? "CHECKPOINT" : slot == "quick" ? "QUICKSAVE" : "SLOT " + slot;
    Info i = info(slot);
    if (!i.exists) return name + "  -  EMPTY";
    if (!i.compatible) return name + "  -  OTHER WADS";
    std::string desc = i.description;
    if (desc.size() > 18) desc = desc.substr(0, 18);
    return name + "  " + desc;
}

std::string autoDescription() {
    char tbuf[32];
    time_t now = time(nullptr);
    strftime(tbuf, sizeof tbuf, "%b%d %H:%M", localtime(&now));
    return g_game.mapName + " " + tbuf;
}

bool save(const std::string& slot, const std::string& description, std::string& err) {
    if (g_game.state != GS_LEVEL || !g_player.mo) {
        err = "You can only save while playing a level";
        return false;
    }
    if (g_player.state != PST_LIVE) {
        err = "You can't save while dead";
        return false;
    }
    SaveWriter w;
    w.raw(kMagic, 8);
    w.i32(kVersion);
    w.i64(wadSignature());
    w.i64((int64_t)time(nullptr));
    w.str(description.empty() ? autoDescription() : description);
    w.str(g_game.mapName);

    // game
    w.i32(g_game.skill); w.i32(g_game.leveltime);
    w.i32(g_game.totalkills); w.i32(g_game.totalitems); w.i32(g_game.totalsecrets);
    w.str(g_game.secretReturn);

    // level geometry state
    w.i32((int32_t)g_level.sectors.size());
    for (const Sector& s : g_level.sectors) {
        w.f64(s.floorH); w.f64(s.ceilH); w.i32(s.floorPic); w.i32(s.ceilPic);
        w.i32(s.light); w.i32(s.special); w.i32(s.soundTraversed);
        w.f64(s.floorXOff); w.f64(s.floorYOff); w.f64(s.ceilXOff); w.f64(s.ceilYOff);
    }
    w.i32((int32_t)g_level.sides.size());
    for (const Side& s : g_level.sides) {
        w.f64(s.xoff); w.f64(s.yoff); w.i32(s.topTex); w.i32(s.bottomTex); w.i32(s.midTex);
    }
    w.i32((int32_t)g_level.lines.size());
    for (const Line& l : g_level.lines) {
        w.i32(l.flags); w.i32(l.special);
    }

    // actors (+ references by index)
    std::vector<const Actor*> list;
    std::map<const Actor*, int> index;
    for (const Actor* a : g_actors) {
        if (a->removed) continue;
        index[a] = (int)list.size();
        list.push_back(a);
    }
    auto ref = [&](const Actor* a) -> int32_t {
        auto it = index.find(a);
        return it == index.end() ? -1 : it->second;
    };
    w.i32((int32_t)list.size());
    for (const Actor* a : list) writeActor(w, a);
    for (const Actor* a : list) { w.i32(ref(a->target)); w.i32(ref(a->tracer)); }
    for (const Sector& s : g_level.sectors) w.i32(ref(s.soundTarget));

    // player
    const Player& p = g_player;
    w.i32(p.health); w.i32(p.armorpoints); w.i32(p.armortype);
    w.i32((int32_t)p.ammo.size());
    for (size_t i = 0; i < p.ammo.size(); ++i) { w.i32(p.ammo[i]); w.i32(p.maxammo[i]); }
    w.i32((int32_t)p.weaponOwned.size());
    for (bool o : p.weaponOwned) w.u8(o);
    w.u8(p.backpack); w.i32(p.readyWeapon); w.i32(p.pendingWeapon);
    for (int k = 0; k < NUMKEYS; ++k) w.u8(p.keys[k]);
    w.f64(p.viewz); w.f64(p.viewheight); w.f64(p.deltaviewheight); w.f64(p.bob);
    w.i32(p.refire); w.i32(p.damagecount); w.i32(p.bonuscount); w.i32(ref(p.attacker));
    w.i32(p.killcount); w.i32(p.itemcount); w.i32(p.secretcount);
    for (int i = 0; i < NUMPSPRITES; ++i) {
        w.i32(p.psp[i].state); w.i32(p.psp[i].tics); w.f64(p.psp[i].sx); w.f64(p.psp[i].sy);
    }
    w.i32(p.extralight); w.i32(p.fixedcolormap); w.u8(p.god); w.u8(p.attackDown); w.u8(p.useDown);

    // moving sectors, lights, switches, scrollers
    saveThinkers(w);
    w.i32((int32_t)P_GetRandomState());
    w.i32(kEndMark);

    mkdir(s_dir.c_str(), 0755);
    std::string tmp = path(slot) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) {
        err = "Cannot write to " + s_dir;
        return false;
    }
    bool ok = fwrite(w.d.data(), 1, w.d.size(), f) == w.d.size();
    ok = (fclose(f) == 0) && ok;
    if (!ok || rename(tmp.c_str(), path(slot).c_str()) != 0) {
        remove(tmp.c_str());
        err = "Failed to write " + path(slot);
        return false;
    }
    return true;
}

bool load(const std::string& slot, std::string& err) {
    std::vector<uint8_t> d;
    if (!readFile(path(slot), d)) {
        err = "No save in " + (slot == "auto" ? std::string("the checkpoint") : "slot " + slot);
        return false;
    }
    SaveReader r(d.data(), d.size());
    Header h;
    if (!readHeader(r, h)) {
        err = "Not a Tenebris save file";
        return false;
    }
    if (h.version != kVersion) {
        err = "Save file version mismatch";
        return false;
    }
    if (h.signature != wadSignature()) {
        err = "This save was made with different WAD files";
        return false;
    }
    if (!g_game.hasMap(h.map)) {
        err = "Map " + h.map + " is not loaded";
        return false;
    }
    // From here on the current game is replaced; on corruption fall back to a fresh map start.
    auto fail = [&](const char* what) {
        err = std::string("Corrupt save (") + what + ")";
        g_game.loadLevel(h.map, true);
        return false;
    };
    if (!g_game.restoreLevel(h.map)) {
        err = "Could not load map " + h.map;
        return false;
    }
    g_game.skill = r.i32();
    g_game.leveltime = r.i32();
    g_game.totalkills = r.i32();
    g_game.totalitems = r.i32();
    g_game.totalsecrets = r.i32();
    g_game.secretReturn = r.str();

    if (r.i32() != (int32_t)g_level.sectors.size()) return fail("sectors");
    for (Sector& s : g_level.sectors) {
        s.floorH = r.f64(); s.ceilH = r.f64(); s.floorPic = r.i32(); s.ceilPic = r.i32();
        s.light = r.i32(); s.special = r.i32(); s.soundTraversed = r.i32();
        s.floorXOff = r.f64(); s.floorYOff = r.f64(); s.ceilXOff = r.f64(); s.ceilYOff = r.f64();
        if (s.floorPic < 0 || s.floorPic >= (int)g_gfx.flats.size()) s.floorPic = 0;
        if (s.ceilPic < 0 || s.ceilPic >= (int)g_gfx.flats.size()) s.ceilPic = 0;
    }
    if (r.i32() != (int32_t)g_level.sides.size()) return fail("sides");
    int ntex = (int)g_gfx.textures.size();
    for (Side& s : g_level.sides) {
        s.xoff = r.f64(); s.yoff = r.f64(); s.topTex = r.i32(); s.bottomTex = r.i32(); s.midTex = r.i32();
        for (int* t : {&s.topTex, &s.bottomTex, &s.midTex})
            if (*t < 0 || *t >= ntex) *t = 0;
    }
    if (r.i32() != (int32_t)g_level.lines.size()) return fail("lines");
    for (Line& l : g_level.lines) {
        l.flags = r.i32();
        l.special = r.i32();
    }

    int32_t na = r.i32();
    if (!r.ok() || na < 0 || na > 1000000) return fail("actors");
    std::vector<Actor*> actors;
    actors.reserve((size_t)na);
    for (int32_t i = 0; i < na; ++i) {
        std::string name = r.str();
        const ActorDef* def = g_defs.find(name);
        if (!def || !r.ok()) return fail("unknown actor");
        Actor* a = new Actor;
        a->def = def;
        a->x = r.f64(); a->y = r.f64(); a->z = r.f64();
        a->momx = r.f64(); a->momy = r.f64(); a->momz = r.f64();
        a->angle = r.f64(); a->radius = r.f64(); a->height = r.f64();
        a->floorz = r.f64(); a->ceilingz = r.f64(); a->dropoffz = r.f64();
        a->state = r.i32(); a->tics = r.i32(); a->flags = (uint32_t)r.i32(); a->health = r.i32();
        a->movedir = r.i32(); a->movecount = r.i32(); a->reactiontime = r.i32(); a->threshold = r.i32();
        a->chargeTics = r.i32();
        bool isPlayer = r.u8() != 0;
        a->spawnpoint.x = r.i32(); a->spawnpoint.y = r.i32(); a->spawnpoint.angle = r.i32();
        a->spawnpoint.type = r.i32(); a->spawnpoint.flags = r.i32();
        if (a->state < 0 || a->state >= (int)g_states.size()) a->state = 0;
        a->prevx = a->x; a->prevy = a->y; a->prevz = a->z;
        linkToSector(a);
        g_actors.push_back(a);
        actors.push_back(a);
        if (isPlayer) {
            a->player = &g_player;
            g_player.mo = a;
        }
    }
    auto deref = [&](int32_t i) -> Actor* { return (i >= 0 && i < (int32_t)actors.size()) ? actors[i] : nullptr; };
    for (Actor* a : actors) {
        a->target = deref(r.i32());
        a->tracer = deref(r.i32());
    }
    for (Sector& s : g_level.sectors) s.soundTarget = deref(r.i32());
    if (!g_player.mo) return fail("no player");

    Player& p = g_player;
    p.state = PST_LIVE;
    p.health = r.i32(); p.armorpoints = r.i32(); p.armortype = r.i32();
    int32_t nammo = r.i32();
    if (nammo != (int32_t)g_defs.ammo.size()) return fail("ammo");
    p.ammo.assign(nammo, 0);
    p.maxammo.assign(nammo, 0);
    for (int i = 0; i < nammo; ++i) { p.ammo[i] = r.i32(); p.maxammo[i] = r.i32(); }
    int32_t nw = r.i32();
    if (nw != (int32_t)g_defs.weapons.size()) return fail("weapons");
    p.weaponOwned.assign(nw, false);
    for (int i = 0; i < nw; ++i) p.weaponOwned[i] = r.u8() != 0;
    p.backpack = r.u8() != 0; p.readyWeapon = r.i32(); p.pendingWeapon = r.i32();
    for (int k = 0; k < NUMKEYS; ++k) p.keys[k] = r.u8() != 0;
    p.viewz = r.f64(); p.viewheight = r.f64(); p.deltaviewheight = r.f64(); p.bob = r.f64();
    p.prevViewz = p.viewz;
    p.refire = r.i32(); p.damagecount = r.i32(); p.bonuscount = r.i32(); p.attacker = deref(r.i32());
    p.killcount = r.i32(); p.itemcount = r.i32(); p.secretcount = r.i32();
    for (int i = 0; i < NUMPSPRITES; ++i) {
        p.psp[i].state = r.i32(); p.psp[i].tics = r.i32(); p.psp[i].sx = r.f64(); p.psp[i].sy = r.f64();
        if (p.psp[i].state < 0 || p.psp[i].state >= (int)g_states.size()) p.psp[i].state = 0;
    }
    p.extralight = r.i32(); p.fixedcolormap = r.i32(); p.god = r.u8() != 0;
    p.attackDown = r.u8() != 0; p.useDown = r.u8() != 0;
    p.message.clear();
    p.messageTics = 0;
    p.painSoundTics = 0;

    if (!loadThinkers(r)) return fail("specials");
    P_SetRandomState((uint32_t)r.i32());
    if (r.i32() != kEndMark || !r.ok()) return fail("truncated");

    g_gfx.updateAnimations(g_game.leveltime);
    g_sound.updateListener(p.mo->x, p.mo->y, p.mo->angle, p.mo);
    return true;
}

}  // namespace savegame
