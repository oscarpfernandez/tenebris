#include "game.h"

#include <cctype>
#include <algorithm>
#include <set>
#include <vector>

#include "actor.h"
#include "defs.h"
#include "gfx.h"
#include "player.h"
#include "savegame.h"
#include "sound.h"
#include "specials.h"

Game g_game;

static bool isMapLump(int l) { return l >= 0 && l + 1 < g_wad.count() && g_wad.name(l + 1) == "THINGS"; }
static bool mapExists(const std::string& n) { return isMapLump(g_wad.find(n)); }

bool Game::hasMap(const std::string& name) const { return mapExists(toLumpName(name)); }

std::string Game::firstMap() const {
    for (const char* n : {"MAP01", "E1M1"})
        if (mapExists(n)) return n;
    for (int l = 0; l < g_wad.count(); ++l)
        if (isMapLump(l)) return g_wad.name(l);
    return "MAP01";
}

void Game::newGame(int sk, const std::string& map) {
    skill = sk < 1 ? 1 : sk > 5 ? 5 : sk;
    P_ClearRandom();
    playerResetInventory(g_player);
    secretReturn.clear();
    loadLevel(map.empty() ? firstMap() : map, false);
}

// Music for a map: D_<MAP>, otherwise (MAPxx naming) the xx-th music lump in WAD order.
static std::string musicFor(const std::string& map) {
    std::string direct = "D_" + map;
    if (g_wad.find(direct) >= 0) return direct;
    if (map.size() == 5 && map.compare(0, 3, "MAP") == 0) {
        int n = atoi(map.c_str() + 3);
        std::vector<std::string> list;
        for (int l = 0; l < g_wad.count(); ++l) {
            const std::string& nm = g_wad.name(l);
            if (nm.size() > 2 && nm.compare(0, 2, "D_") == 0 && std::find(list.begin(), list.end(), nm) == list.end())
                list.push_back(nm);
        }
        if (n >= 1 && n <= (int)list.size()) return list[n - 1];
    }
    return "";
}

static void chooseSky(const std::string& map) {
    std::string sky = "SKY1";
    if (map.size() == 4 && map[0] == 'E' && map[2] == 'M') {
        sky = std::string("SKY") + map[1];
    } else if (map.size() == 5 && map.compare(0, 3, "MAP") == 0) {
        int n = atoi(map.c_str() + 3);
        sky = n < 12 ? "SKY1" : n < 21 ? "SKY2" : "SKY3";
    }
    int t = g_gfx.textureNum(sky);
    if (t <= 0) t = g_gfx.textureNum("SKY1");
    g_gfx.skyTexture = t > 0 ? t : 0;
}

bool Game::restoreLevel(const std::string& map) {
    clearThinkers();
    clearAllActors();
    g_sound.stopAll();
    g_player.mo = nullptr;
    std::string err;
    if (!g_level.load(map, err)) {
        logMsg("error: %s\n", err.c_str());
        state = GS_TITLE;
        return false;
    }
    mapName = g_level.name;
    leveltime = 0;
    exitPending = 0;
    checkpointPending = false;
    chooseSky(mapName);
    setupStaticSpecials();
    state = GS_LEVEL;
    stateTics = 0;
    g_sound.playMusic(musicFor(mapName));
    return true;
}

bool Game::loadLevel(const std::string& map, bool resetInventory) {
    clearThinkers();
    clearAllActors();
    g_sound.stopAll();
    g_player.mo = nullptr;
    if (resetInventory) playerResetInventory(g_player);
    std::string err;
    if (!g_level.load(map, err)) {
        logMsg("error: %s\n", err.c_str());
        state = GS_TITLE;
        return false;
    }
    mapName = g_level.name;
    leveltime = 0;
    exitPending = 0;
    totalkills = totalitems = 0;
    totalsecrets = countSecrets();
    chooseSky(mapName);

    bool spawned = false;
    std::set<int> unknown;
    int bit = skill <= 2 ? 1 : skill >= 4 ? 4 : 2;
    for (const MapThing& mt : g_level.things) {
        if (mt.type == 1) {
            if (!spawned) playerSpawn(g_player, mt.x, mt.y, deg2rad(mt.angle));
            spawned = true;
            continue;
        }
        if ((mt.type >= 2 && mt.type <= 4) || mt.type == 11) continue;
        if (mt.flags & 16) continue;
        if (!(mt.flags & bit)) continue;
        const ActorDef* def = g_defs.byDoomednum(mt.type);
        if (!def) {
            unknown.insert(mt.type);
            continue;
        }
        if (nomonsters && (def->flags & (MF_ISMONSTER | MF_COUNTKILL))) continue;
        Actor* a = spawnActor(def, mt.x, mt.y, (def->flags & MF_SPAWNCEILING) ? ONCEILINGZ : ONFLOORZ);
        if (a->removed) continue;
        a->angle = deg2rad(45.0 * (mt.angle / 45));
        a->spawnpoint = mt;
        if (mt.flags & 8) a->flags |= MF_AMBUSH;
        if (a->flags & MF_COUNTKILL) ++totalkills;
        if (a->flags & MF_COUNTITEM) ++totalitems;
        if (a->tics > 0) a->tics = 1 + P_Random() % a->tics;
    }
    if (!unknown.empty()) {
        std::string list;
        for (int t : unknown) list += " " + std::to_string(t);
        logMsg("level: no THINGDEF entry for thing types:%s\n", list.c_str());
    }
    if (!spawned) {
        logMsg("error: %s has no player 1 start\n", mapName.c_str());
        state = GS_TITLE;
        return false;
    }
    spawnSpecials();
    g_gfx.updateAnimations(0);
    state = GS_LEVEL;
    checkpointPending = autosave;
    g_sound.playMusic(musicFor(mapName));
    g_sound.updateListener(g_player.mo->x, g_player.mo->y, g_player.mo->angle, g_player.mo);
    return true;
}

std::string Game::nextMap(bool secret) {
    std::string cur = mapName;
    if (cur.size() == 4 && cur[0] == 'E' && cur[2] == 'M' && isdigit((unsigned char)cur[1]) && isdigit((unsigned char)cur[3])) {
        int m = cur[3] - '0';
        std::string base = cur.substr(0, 3);
        if (secret && mapExists(base + "9")) {
            secretReturn = base + std::to_string(m + 1);
            return base + "9";
        }
        if (m == 9 && !secretReturn.empty()) {
            std::string r = secretReturn;
            secretReturn.clear();
            return mapExists(r) ? r : "";
        }
        std::string n = base + std::to_string(m + 1);
        return (m < 9 && mapExists(n)) ? n : "";
    }
    if (cur.size() == 5 && cur.compare(0, 3, "MAP") == 0) {
        int n = atoi(cur.c_str() + 3);
        char buf[8];
        if (secret) {
            int s = n == 31 ? 32 : 31;
            snprintf(buf, sizeof buf, "MAP%02d", s);
            if (mapExists(buf)) {
                if (secretReturn.empty()) {
                    char rb[8];
                    snprintf(rb, sizeof rb, "MAP%02d", n + 1);
                    secretReturn = rb;
                }
                return buf;
            }
        }
        if ((n == 31 || n == 32) && !secretReturn.empty()) {
            std::string r = secretReturn;
            secretReturn.clear();
            return mapExists(r) ? r : "";
        }
        snprintf(buf, sizeof buf, "MAP%02d", n + 1);
        return mapExists(buf) ? buf : "";
    }
    return "";
}

void Game::ticker() {
    ++stateTics;
    switch (state) {
        case GS_LEVEL: {
            if (g_player.state == PST_REBORN) {
                std::string m = mapName;
                loadLevel(m, true);
                return;
            }
            ++leveltime;
            g_gfx.updateAnimations(leveltime);
            playerThink(g_player);
            runActors();
            runThinkers();
            cleanupActors();
            if (g_player.mo)
                g_sound.updateListener(g_player.mo->x, g_player.mo->y, g_player.mo->angle, g_player.mo);
            if (checkpointPending && !exitPending && g_player.state == PST_LIVE) {
                checkpointPending = false;
                std::string err;
                if (savegame::save("auto", savegame::autoDescription(), err)) playerMessage(g_player, "Checkpoint saved");
                else logMsg("checkpoint: %s\n", err.c_str());
            }
            if (exitPending) {
                bool secret = exitPending == 2;
                inter.map = mapName;
                inter.next = nextMap(secret);
                inter.kills = g_player.killcount;
                inter.totalKills = totalkills;
                inter.items = g_player.itemcount;
                inter.totalItems = totalitems;
                inter.secrets = g_player.secretcount;
                inter.totalSecrets = totalsecrets;
                inter.tics = leveltime;
                for (int k = 0; k < NUMKEYS; ++k) g_player.keys[k] = false;
                g_player.health = g_player.mo ? g_player.mo->health : g_player.health;
                exitPending = 0;
                state = GS_INTERMISSION;
                stateTics = 0;
                g_sound.stopAll();
                g_sound.playMusic("D_INTER");
            }
            break;
        }
        default:
            break;
    }
}

void Game::continueFromIntermission() {
    if (inter.next.empty()) {
        state = GS_VICTORY;
        stateTics = 0;
        return;
    }
    loadLevel(inter.next, false);
}
