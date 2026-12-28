#include "console.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

#include "actor.h"
#include "defs.h"
#include "game.h"
#include "player.h"
#include "savegame.h"
#include "sound.h"

namespace console {
namespace {

bool s_open = false;
std::string s_input;
std::vector<std::string> s_lines;
std::vector<std::string> s_history;
int s_histPos = 0;

std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
std::string upper(std::string s) {
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

bool inLevel() { return g_game.state == GS_LEVEL && g_player.mo && g_player.state == PST_LIVE; }

std::string needLevel() { return "Only available while playing a level"; }

int findWeapon(const std::string& query) {
    std::string q = lower(query);
    if (q == "shotgun") q = "scattergun";
    if (q == "rifle") q = "pulserifle";
    int best = -1;
    for (int i = 0; i < (int)g_defs.weapons.size(); ++i) {
        std::string n = lower(g_defs.weapons[i]->name);
        if (n == q) return i;
        if (best < 0 && n.find(q) != std::string::npos) best = i;
    }
    return best;
}

void giveWeapon(int wi) {
    Player& p = g_player;
    const WeaponDef* w = g_defs.weapons[wi].get();
    p.weaponOwned[wi] = true;
    if (w->ammoType >= 0)
        p.ammo[w->ammoType] = std::min(p.maxammo[w->ammoType], p.ammo[w->ammoType] + std::max(w->ammoGive, 20));
    if (wi != p.readyWeapon) p.pendingWeapon = wi;
}

void fillAmmo() {
    for (size_t i = 0; i < g_player.ammo.size(); ++i) g_player.ammo[i] = g_player.maxammo[i];
}

void setHealth(int h) {
    g_player.health = h;
    g_player.mo->health = h;
}

std::string cmdGive(const std::vector<std::string>& a) {
    if (!inLevel()) return needLevel();
    if (a.size() < 2) return "Usage: give all/ammo/weapons/keys/health [n]/armor [n]/<weapon>/<ammo> [n]";
    Player& p = g_player;
    std::string what = lower(a[1]);
    int n = a.size() > 2 ? atoi(a[2].c_str()) : 0;
    if (what == "all") {
        for (int i = 0; i < (int)g_defs.weapons.size(); ++i) p.weaponOwned[i] = true;
        fillAmmo();
        for (int k = 0; k < NUMKEYS; ++k) p.keys[k] = true;
        p.armorpoints = 200;
        p.armortype = 2;
        if (p.health < 100) setHealth(100);
        return "All weapons, ammo, keys and armor";
    }
    if (what == "ammo") {
        fillAmmo();
        return "Ammo filled";
    }
    if (what == "weapons") {
        for (int i = 0; i < (int)g_defs.weapons.size(); ++i) p.weaponOwned[i] = true;
        fillAmmo();
        return "All weapons";
    }
    if (what == "keys") {
        for (int k = 0; k < NUMKEYS; ++k) p.keys[k] = true;
        return "All keycards";
    }
    if (what == "health") {
        setHealth(n > 0 ? std::min(n, 999) : 100);
        return "Health " + std::to_string(p.health);
    }
    if (what == "armor" || what == "armour") {
        p.armorpoints = n > 0 ? std::min(n, 999) : 200;
        p.armortype = 2;
        return "Armor " + std::to_string(p.armorpoints);
    }
    int ai = g_defs.ammoNum(what);
    if (ai >= 0) {
        p.ammo[ai] = std::min(p.maxammo[ai], p.ammo[ai] + (n > 0 ? n : p.maxammo[ai]));
        return upper(what) + " " + std::to_string(p.ammo[ai]);
    }
    int wi = findWeapon(what);
    if (wi >= 0) {
        giveWeapon(wi);
        return "Got the " + g_defs.weapons[wi]->name;
    }
    std::string list;
    for (auto& w : g_defs.weapons) list += " " + lower(w->name);
    for (auto& am : g_defs.ammo) list += " " + am.name;
    return "Unknown item '" + a[1] + "'. Try:" + list;
}

std::string mapName(const std::vector<std::string>& a) {
    if (a.size() >= 3 && isdigit((unsigned char)a[1][0]) && isdigit((unsigned char)a[2][0]))
        return "E" + a[1].substr(0, 1) + "M" + a[2].substr(0, 1);
    std::string m = upper(a[1]);
    if (!m.empty() && std::all_of(m.begin(), m.end(), [](char c) { return isdigit((unsigned char)c); })) {
        char buf[16];
        snprintf(buf, sizeof buf, "MAP%02d", atoi(m.c_str()));
        if (g_game.hasMap(buf)) return buf;
        char ep[16];
        snprintf(ep, sizeof ep, "E1M%d", atoi(m.c_str()));
        return g_game.hasMap(ep) ? ep : buf;
    }
    return m;
}

std::string cmdMap(const std::vector<std::string>& a) {
    if (a.size() < 2) return "Usage: map MAP02 / map E1M3 / map 2 / map 1 3";
    std::string m = mapName(a);
    if (!g_game.hasMap(m)) return "No map named " + m;
    bool fresh = g_game.state != GS_LEVEL || g_player.state != PST_LIVE || g_player.health <= 0;
    if (g_game.state != GS_LEVEL && g_game.state != GS_INTERMISSION) {
        g_game.newGame(g_game.skill, m);
    } else {
        for (int k = 0; k < NUMKEYS; ++k) g_player.keys[k] = false;
        g_game.loadLevel(m, fresh);
    }
    return g_game.state == GS_LEVEL ? "Entering " + g_game.mapName : "Could not load " + m;
}

std::string cmdKillAll() {
    if (g_game.state != GS_LEVEL) return needLevel();
    int n = 0;
    std::vector<Actor*> list = g_actors;
    for (Actor* a : list) {
        if (a->removed || a->player || !((a->flags | a->def->flags) & MF_COUNTKILL) || a->health <= 0) continue;
        damageActor(a, nullptr, nullptr, a->health + 100000);
        ++n;
    }
    return "Killed " + std::to_string(n) + " monsters";
}

std::string cmdSummon(const std::vector<std::string>& a) {
    if (!inLevel()) return needLevel();
    const ActorDef* d = a.size() > 1 ? g_defs.find(a[1]) : nullptr;
    if (!d || d->name.compare(0, 2, "__") == 0) {
        std::string list;
        for (auto& ad : g_defs.actors)
            if (ad->flags & MF_ISMONSTER) list += " " + lower(ad->name);
        return "Usage: summon <actor> [forward] [right]. Monsters:" + list;
    }
    Actor* mo = g_player.mo;
    double fwd = a.size() > 2 ? atof(a[2].c_str()) : 128, right = a.size() > 3 ? atof(a[3].c_str()) : 0;
    double ca = std::cos(mo->angle), sa = std::sin(mo->angle);
    double x = mo->x + ca * fwd + sa * right, y = mo->y + sa * fwd - ca * right;
    Actor* s = spawnActor(d, x, y, (d->flags & MF_SPAWNCEILING) ? ONCEILINGZ : ONFLOORZ);
    if (s->removed) return "Could not summon " + d->name;
    s->angle = normAngle(mo->angle + PI);
    if (s->flags & MF_COUNTKILL) g_game.totalkills++;
    if (s->flags & MF_COUNTITEM) g_game.totalitems++;
    return "Summoned " + d->name;
}

bool validSlot(const std::string& s) {
    return s == "quick" || s == "auto" || (s.size() == 1 && s[0] >= '1' && s[0] < '1' + savegame::NUM_SLOTS);
}

std::vector<std::string> allSlots() {
    std::vector<std::string> v = {"auto", "quick"};
    for (int i = 1; i <= savegame::NUM_SLOTS; ++i) v.push_back(std::to_string(i));
    return v;
}

std::string cmdSave(const std::vector<std::string>& a) {
    std::string slot = a.size() > 1 ? lower(a[1]) : "quick";
    if (!validSlot(slot) || slot == "auto") return "Usage: save [1-6/quick] [description]";
    std::string desc;
    for (size_t i = 2; i < a.size(); ++i) desc += (i > 2 ? " " : "") + a[i];
    std::string err;
    if (!savegame::save(slot, desc, err)) return err;
    return "Saved: " + savegame::label(slot);
}

std::string cmdLoad(const std::vector<std::string>& a) {
    std::string slot = a.size() > 1 ? lower(a[1]) : "last";
    if (slot == "checkpoint") slot = "auto";
    if (slot == "last") {
        slot = savegame::newestSlot(allSlots());
        if (slot.empty()) return "No saves found in " + savegame::directory();
    }
    if (!validSlot(slot)) return "Usage: load [1-6/quick/auto/last]";
    std::string err;
    if (!savegame::load(slot, err)) return err;
    return "Loaded: " + savegame::label(slot);
}

std::string helpText() {
    return "Commands: god, noclip, give all/ammo/weapons/keys/health [n]/armor [n]/<weapon>/<ammo> [n], "
           "map <name>, summon <actor> [fwd] [right], killall, revealmap, save [slot] [desc], load [slot], saves, "
           "skill <1-5>, where, clear, help";
}

std::string runOne(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> a;
    std::string t;
    while (in >> t) a.push_back(t);
    if (a.empty()) return "";
    std::string c = lower(a[0]);
    if (c == "help" || c == "?") return helpText();
    if (c == "god") {
        if (!inLevel()) return needLevel();
        g_player.god = !g_player.god;
        if (g_player.god && g_player.health < 100) setHealth(100);
        return std::string("God mode ") + (g_player.god ? "ON" : "OFF");
    }
    if (c == "noclip") {
        if (!inLevel()) return needLevel();
        g_player.mo->flags ^= MF_NOCLIP;
        return std::string("No clipping ") + ((g_player.mo->flags & MF_NOCLIP) ? "ON" : "OFF");
    }
    if (c == "give") return cmdGive(a);
    if (c == "map" || c == "warp") return cmdMap(a);
    if (c == "killall") return cmdKillAll();
    if (c == "save") return cmdSave(a);
    if (c == "load") return cmdLoad(a);
    if (c == "saves") {
        for (auto& sl : allSlots()) print(savegame::label(sl));
        return "Saves are in " + savegame::directory() + "/";
    }
    if (c == "summon" || c == "spawn") return cmdSummon(a);
    if (c == "revealmap") {
        if (g_game.state != GS_LEVEL) return needLevel();
        for (auto& l : g_level.lines)
            if (!(l.flags & ML_SECRET)) l.flags |= ML_MAPPED;
        return "Automap revealed";
    }
    if (c == "skill") {
        if (a.size() < 2) return "Skill is " + std::to_string(g_game.skill);
        g_game.skill = std::clamp(atoi(a[1].c_str()), 1, 5);
        return "Skill " + std::to_string(g_game.skill) + " (applies from the next map)";
    }
    if (c == "where") {
        if (!g_player.mo || g_game.state != GS_LEVEL) return needLevel();
        Actor* mo = g_player.mo;
        char buf[160];
        snprintf(buf, sizeof buf, "%s  x %.0f  y %.0f  z %.0f  angle %.0f", g_game.mapName.c_str(), mo->x, mo->y, mo->z,
                 normAngle(mo->angle) * 180 / PI);
        return buf;
    }
    if (c == "clear") {
        s_lines.clear();
        return "";
    }
    return "Unknown command '" + a[0] + "' (type help)";
}

}  // namespace

bool isOpen() { return s_open; }

void open() {
    s_open = true;
    s_input.clear();
    s_histPos = (int)s_history.size();
    if (s_lines.empty()) print("Console: type help for a list of commands");
}

void close() { s_open = false; }

void insertText(const std::string& utf8) {
    for (char c : utf8) {
        if ((unsigned char)c < 32 || (unsigned char)c > 126 || c == '`' || c == '~') continue;
        if (s_input.size() < 60) s_input += c;
    }
}

void backspace() {
    if (!s_input.empty()) s_input.pop_back();
}

void historyPrev() {
    if (s_history.empty()) return;
    if (s_histPos > 0) --s_histPos;
    s_input = s_history[s_histPos];
}

void historyNext() {
    if (s_histPos < (int)s_history.size()) ++s_histPos;
    s_input = s_histPos < (int)s_history.size() ? s_history[s_histPos] : "";
}

void print(const std::string& text) {
    if (text.empty()) return;
    // wrap long lines so they fit the screen
    const size_t width = 50;
    std::string rest = text;
    while (rest.size() > width) {
        size_t cut = rest.rfind(' ', width);
        if (cut == std::string::npos || cut == 0) cut = width;
        s_lines.push_back(rest.substr(0, cut));
        rest = rest.substr(cut + (rest[cut] == ' ' ? 1 : 0));
    }
    s_lines.push_back(rest);
    if (s_lines.size() > 64) s_lines.erase(s_lines.begin(), s_lines.begin() + (s_lines.size() - 64));
}

std::string execute(const std::string& line) {
    std::string last;
    std::stringstream ss(line);
    std::string part;
    while (std::getline(ss, part, ';')) {
        std::string r = runOne(part);
        if (!r.empty()) {
            print(r);
            last = r;
        }
    }
    if (!last.empty() && g_game.state == GS_LEVEL) playerMessage(g_player, last);
    return last;
}

void submit() {
    std::string line = s_input;
    s_input.clear();
    if (line.find_first_not_of(' ') == std::string::npos) return;
    print("> " + line);
    if (s_history.empty() || s_history.back() != line) s_history.push_back(line);
    s_histPos = (int)s_history.size();
    execute(line);
    g_sound.startSound(nullptr, "DSSWTCHN");
}

const std::vector<std::string>& lines() { return s_lines; }
const std::string& input() { return s_input; }

}  // namespace console
