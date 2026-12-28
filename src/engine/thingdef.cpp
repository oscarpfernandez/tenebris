// THINGDEF parser: see docs/THINGDEF.md for the language.
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "actor.h"
#include "defs.h"
#include "gfx.h"

ThingDefs g_defs;
std::vector<State> g_states(1);  // [0] = null state

namespace {

struct Tok {
    std::string s;
    bool quoted = false;
    int line = 0;
};
using Stmt = std::vector<Tok>;

std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
std::string upper(std::string s) {
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

bool isNumber(const std::string& s) {
    if (s.empty()) return false;
    char* end = nullptr;
    strtod(s.c_str(), &end);
    return end && *end == 0;
}

// Splits text into statements: one per line, with '{' and '}' as their own statements.
std::vector<Stmt> tokenize(const std::string& text) {
    std::vector<Stmt> out;
    int lineNo = 0;
    size_t i = 0;
    while (i <= text.size()) {
        size_t e = text.find('\n', i);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(i, e - i);
        ++lineNo;
        Stmt cur;
        size_t k = 0;
        auto flush = [&]() {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        };
        while (k < line.size()) {
            char c = line[k];
            if (isspace((unsigned char)c)) { ++k; continue; }
            if (c == '#' || (c == '/' && k + 1 < line.size() && line[k + 1] == '/')) break;
            if (c == '{' || c == '}') {
                flush();
                out.push_back(Stmt{Tok{std::string(1, c), false, lineNo}});
                ++k;
                continue;
            }
            if (c == '"') {
                size_t q = line.find('"', k + 1);
                if (q == std::string::npos) q = line.size();
                cur.push_back(Tok{line.substr(k + 1, q - k - 1), true, lineNo});
                k = q + 1;
                continue;
            }
            size_t s = k;
            while (k < line.size() && !isspace((unsigned char)line[k]) && line[k] != '{' && line[k] != '}' &&
                   line[k] != '"')
                ++k;
            cur.push_back(Tok{line.substr(s, k - s), false, lineNo});
        }
        flush();
        i = e + 1;
    }
    return out;
}

struct ActionName {
    const char* name;
    ActionId id;
};
const ActionName kActions[] = {
    {"look", A_LOOK}, {"chase", A_CHASE}, {"facetarget", A_FACETARGET}, {"shoot", A_SHOOT},
    {"melee", A_MELEE}, {"missile", A_MISSILE}, {"comboattack", A_COMBOATTACK}, {"pain", A_PAIN},
    {"scream", A_SCREAM}, {"xscream", A_XSCREAM}, {"fall", A_FALL}, {"explode", A_EXPLODE},
    {"playsound", A_PLAYSOUND}, {"activesound", A_ACTIVESOUND}, {"weaponready", A_WEAPONREADY},
    {"raise", A_RAISE}, {"lower", A_LOWER}, {"firebullets", A_FIREBULLETS}, {"firemissile", A_FIREMISSILE},
    {"refire", A_REFIRE}, {"gunflash", A_GUNFLASH}, {"light0", A_LIGHT0}, {"light1", A_LIGHT1},
    {"light2", A_LIGHT2}, {"charge", A_CHARGE}, {"leap", A_LEAP}, {"lob", A_LOB},
    {"missilespread", A_MISSILESPREAD}, {"keepfiring", A_KEEPFIRING}, {"blink", A_BLINK},
    {"spawnchild", A_SPAWNCHILD}, {"shockwave", A_SHOCKWAVE},
};

struct FlagName {
    const char* name;
    uint32_t bits;
};
const FlagName kFlags[] = {
    {"solid", MF_SOLID}, {"shootable", MF_SHOOTABLE}, {"nogravity", MF_NOGRAVITY}, {"float", MF_FLOAT},
    {"missile", MF_MISSILE}, {"countkill", MF_COUNTKILL}, {"countitem", MF_COUNTITEM},
    {"monster", MF_SOLID | MF_SHOOTABLE | MF_COUNTKILL | MF_ISMONSTER}, {"noblood", MF_NOBLOOD},
    {"shadow", MF_SHADOW}, {"spawnceiling", MF_SPAWNCEILING}, {"dropoff", MF_DROPOFF},
    {"noradiusdmg", MF_NORADIUSDMG}, {"noclip", MF_NOCLIP}, {"translucent", MF_TRANSLUCENT},
    {"seeker", MF_SEEKER},
};

class Parser {
public:
    Parser(ThingDefs& d, const std::string& src) : defs_(d), src_(src) {}

    bool run(const std::string& text, std::string& err) {
        stmts_ = tokenize(text);
        p_ = 0;
        while (p_ < stmts_.size()) {
            const Stmt& st = stmts_[p_++];
            std::string kw = lower(st[0].s);
            if (kw == "ammotype") {
                if (st.size() < 3) return fail(st, "ammotype needs a name and a maximum", err);
                std::string n = lower(st[1].s);
                int idx = defs_.ammoNum(n);
                if (idx < 0) defs_.ammo.push_back({n, atoi(st[2].s.c_str())});
                else defs_.ammo[idx].max = atoi(st[2].s.c_str());
            } else if (kw == "doomednum") {
                if (st.size() < 3 || !isNumber(st[1].s)) return fail(st, "doomednum needs a number and an actor name", err);
                defs_.numberMap.push_back({atoi(st[1].s.c_str()), st[2].s});
            } else if (kw == "actor" || kw == "weapon") {
                if (st.size() < 2) return fail(st, kw + " needs a name", err);
                if (!expectOpen(err)) return false;
                if (kw == "actor") {
                    auto a = std::make_unique<ActorDef>();
                    a->name = st[1].s;
                    cur_ = a.get();
                    curW_ = nullptr;
                    if (!body(err)) return false;
                    defs_.actors.push_back(std::move(a));
                } else {
                    auto w = std::make_unique<WeaponDef>();
                    w->name = st[1].s;
                    curW_ = w.get();
                    cur_ = nullptr;
                    if (!body(err)) return false;
                    defs_.weapons.push_back(std::move(w));
                }
            } else if (kw == "player") {
                if (!expectOpen(err)) return false;
                cur_ = nullptr;
                curW_ = nullptr;
                player_ = true;
                if (!body(err)) return false;
                player_ = false;
            } else {
                return fail(st, "unknown top-level keyword '" + st[0].s + "'", err);
            }
        }
        return true;
    }

private:
    ThingDefs& defs_;
    std::string src_;
    std::vector<Stmt> stmts_;
    size_t p_ = 0;
    ActorDef* cur_ = nullptr;
    WeaponDef* curW_ = nullptr;
    bool player_ = false;

    bool fail(const Stmt& st, const std::string& msg, std::string& err) {
        err = src_ + ":" + std::to_string(st.empty() ? 0 : st[0].line) + ": " + msg;
        return false;
    }

    bool expectOpen(std::string& err) {
        if (p_ >= stmts_.size() || stmts_[p_][0].s != "{") {
            err = src_ + ": expected '{'";
            return false;
        }
        ++p_;
        return true;
    }

    static double num(const Stmt& st, size_t i, double def = 0) {
        return i < st.size() ? atof(st[i].s.c_str()) : def;
    }

    bool body(std::string& err) {
        while (p_ < stmts_.size()) {
            const Stmt& st = stmts_[p_++];
            if (st[0].s == "}") return true;
            std::string kw = lower(st[0].s);
            if (kw == "states") {
                if (!expectOpen(err)) return false;
                if (!states(err)) return false;
                continue;
            }
            bool ok = player_ ? playerProp(kw, st) : curW_ ? weaponProp(kw, st) : actorProp(kw, st, err);
            if (!ok) {
                if (err.empty()) return fail(st, "unknown or malformed property '" + st[0].s + "'", err);
                return false;
            }
        }
        err = src_ + ": unexpected end of file (missing '}')";
        return false;
    }

    bool playerProp(const std::string& kw, const Stmt& st) {
        PlayerDef& pd = defs_.player;
        if (kw == "health") pd.health = (int)num(st, 1, 100);
        else if (kw == "startweapon" && st.size() > 1) pd.startWeapons.push_back(st[1].s);
        else if (kw == "startammo" && st.size() > 2) pd.startAmmo.push_back({lower(st[1].s), (int)num(st, 2)});
        else if (kw == "painsound" && st.size() > 1) pd.painsound = upper(st[1].s);
        else if (kw == "deathsound" && st.size() > 1) pd.deathsound = upper(st[1].s);
        else return false;
        return true;
    }

    bool weaponProp(const std::string& kw, const Stmt& st) {
        WeaponDef& w = *curW_;
        if (kw == "slot") w.slot = (int)num(st, 1, 1);
        else if (kw == "priority") w.priority = (int)num(st, 1);
        else if (kw == "ammotype" && st.size() > 1) w.ammoName = lower(st[1].s);
        else if (kw == "ammouse") w.ammoUse = (int)num(st, 1, 1);
        else if (kw == "ammogive") w.ammoGive = (int)num(st, 1);
        else if (kw == "hitscan" && st.size() >= 5) {
            w.hsMin = (int)num(st, 1); w.hsMax = (int)num(st, 2); w.hsCount = (int)num(st, 3); w.hsSpread = num(st, 4);
        } else if (kw == "missiletype" && st.size() > 1) w.missileName = st[1].s;
        else if (kw == "melee" && st.size() >= 3) {
            w.meleeMin = (int)num(st, 1); w.meleeMax = (int)num(st, 2); w.meleeRange = num(st, 3, 64);
        } else if (kw == "attacksound" && st.size() > 1) w.attacksound = upper(st[1].s);
        else if (kw == "noautofire") w.noAutofire = true;
        else return false;
        return true;
    }

    bool actorProp(const std::string& kw, const Stmt& st, std::string& err) {
        ActorDef& a = *cur_;
        auto snd = [&](std::string& dst) {
            if (st.size() > 1) dst = upper(st[1].s);
        };
        if (kw == "doomednum") a.doomednum = (int)num(st, 1, -1);
        else if (kw == "radius") a.radius = num(st, 1, 20);
        else if (kw == "height") a.height = num(st, 1, 16);
        else if (kw == "health") a.health = (int)num(st, 1, 1000);
        else if (kw == "speed") a.speed = num(st, 1);
        else if (kw == "painchance") a.painchance = (int)num(st, 1);
        else if (kw == "reactiontime") a.reactiontime = (int)num(st, 1, 8);
        else if (kw == "mass") a.mass = (int)num(st, 1, 100);
        else if (kw == "damage") a.damage = (int)num(st, 1);
        else if (kw == "flags") {
            for (size_t i = 1; i < st.size(); ++i) {
                std::string f = lower(st[i].s);
                bool found = false;
                for (auto& fl : kFlags)
                    if (f == fl.name) { a.flags |= fl.bits; found = true; }
                if (!found) logMsg("thingdef: %s: unknown flag '%s'\n", a.name.c_str(), st[i].s.c_str());
            }
        } else if (kw == "seesound") snd(a.seesound);
        else if (kw == "attacksound") snd(a.attacksound);
        else if (kw == "painsound") snd(a.painsound);
        else if (kw == "deathsound") snd(a.deathsound);
        else if (kw == "xdeathsound") snd(a.xdeathsound);
        else if (kw == "activesound") snd(a.activesound);
        else if (kw == "pickupsound") snd(a.pickupsound);
        else if (kw == "pickupmessage") a.pickupmessage = st.size() > 1 ? st[1].s : "";
        else if (kw == "melee" && st.size() >= 3) { a.meleeMin = (int)num(st, 1); a.meleeMax = (int)num(st, 2); }
        else if (kw == "meleerange") a.meleeRange = num(st, 1, 64);
        else if (kw == "hitscan" && st.size() >= 5) {
            a.hsMin = (int)num(st, 1); a.hsMax = (int)num(st, 2); a.hsCount = (int)num(st, 3); a.hsSpread = num(st, 4);
        } else if (kw == "missiletype" && st.size() > 1) a.missileName = st[1].s;
        else if (kw == "missileheight") a.missileHeight = num(st, 1, 32);
        else if (kw == "seekturn") a.seekTurn = num(st, 1, 8);
        else if (kw == "dropitem" && st.size() > 1) a.dropName = st[1].s;
        else if (kw == "explode") { a.explodeDamage = (int)num(st, 1, 128); a.explodeRadius = num(st, 2, 128); }
        else if (kw == "pickup" && st.size() >= 2) {
            Pickup pk;
            std::string k = lower(st[1].s);
            if (k == "health") { pk.kind = Pickup::HEALTH; pk.amount = (int)num(st, 2); pk.max = (int)num(st, 3, 100); }
            else if (k == "armor") { pk.kind = Pickup::ARMOR; pk.amount = (int)num(st, 2); pk.max = (int)num(st, 3, 200); pk.cls = (int)num(st, 4); }
            else if (k == "ammo" && st.size() >= 4) { pk.kind = Pickup::AMMO; pk.name = lower(st[2].s); pk.amount = (int)num(st, 3); }
            else if (k == "weapon" && st.size() >= 3) { pk.kind = Pickup::WEAPON; pk.name = st[2].s; }
            else if (k == "key" && st.size() >= 3) {
                pk.kind = Pickup::KEY;
                std::string c = lower(st[2].s);
                pk.key = c == "blue" ? 0 : c == "yellow" ? 1 : c == "red" ? 2 : -1;
                if (pk.key < 0) return fail(st, "unknown key colour '" + st[2].s + "'", err);
            } else if (k == "backpack") pk.kind = Pickup::BACKPACK;
            else return fail(st, "malformed pickup", err);
            a.pickups.push_back(pk);
            a.flags |= MF_SPECIAL;
        } else return false;
        return true;
    }

    bool states(std::string& err) {
        std::map<std::string, int>& labels = cur_ ? cur_->labels : curW_->labels;
        std::vector<std::string> pending;
        std::vector<std::pair<int, std::string>> gotos;
        int prev = -1, loopTarget = -1;
        int first = (int)g_states.size();
        while (p_ < stmts_.size()) {
            const Stmt& st = stmts_[p_++];
            if (st[0].s == "}") {
                if (prev >= 0 && g_states[prev].next == -1) g_states[prev].next = 0;
                for (auto& g : gotos) {
                    auto it = labels.find(g.second);
                    if (it == labels.end()) {
                        err = src_ + ": goto unknown label '" + g.second + "'";
                        return false;
                    }
                    g_states[g.first].next = it->second;
                }
                for (int i = first; i < (int)g_states.size(); ++i)
                    if (g_states[i].next == -1) g_states[i].next = 0;
                return true;
            }
            size_t idx = 0;
            while (idx < st.size() && !st[idx].quoted && st[idx].s.size() > 1 && st[idx].s.back() == ':') {
                pending.push_back(upper(st[idx].s.substr(0, st[idx].s.size() - 1)));
                ++idx;
            }
            if (idx >= st.size()) continue;
            std::string kw = lower(st[idx].s);
            if (kw == "loop") {
                if (prev >= 0) g_states[prev].next = loopTarget >= 0 ? loopTarget : prev;
                prev = -1;
            } else if (kw == "stop") {
                if (prev >= 0) g_states[prev].next = 0;
                prev = -1;
            } else if (kw == "wait") {
                if (prev >= 0) g_states[prev].next = prev;
                prev = -1;
            } else if (kw == "goto") {
                if (idx + 1 >= st.size()) return fail(st, "goto needs a label", err);
                if (prev >= 0) gotos.push_back({prev, upper(st[idx + 1].s)});
                prev = -1;
            } else {
                if (idx + 2 >= st.size()) return fail(st, "frame line needs: SPRITE FRAMES TICS", err);
                std::string spr = upper(st[idx].s);
                std::string frames = upper(st[idx + 1].s);
                if (!isNumber(st[idx + 2].s)) return fail(st, "tics must be a number", err);
                int tics = atoi(st[idx + 2].s.c_str());
                size_t k = idx + 3;
                bool bright = false;
                if (k < st.size() && lower(st[k].s) == "bright") { bright = true; ++k; }
                ActionId act = A_NONE;
                State proto;
                if (k < st.size()) {
                    std::string an = lower(st[k].s);
                    if (an.size() > 2 && an[0] == 'a' && an[1] == '_') an = an.substr(2);
                    for (auto& a : kActions)
                        if (an == a.name) act = a.id;
                    if (act == A_NONE) logMsg("thingdef: %s:%d: unknown action '%s'\n", src_.c_str(), st[k].line, st[k].s.c_str());
                    ++k;
                    for (; k < st.size(); ++k) {
                        if (isNumber(st[k].s) && proto.nargs < 2) proto.args[proto.nargs++] = atof(st[k].s.c_str());
                        else if (proto.sarg.empty()) proto.sarg = upper(st[k].s);
                    }
                }
                for (char fc : frames) {
                    if (fc < 'A' || fc > ']') return fail(st, "bad frame letter", err);
                    State s = proto;
                    s.spriteName = spr;
                    s.frame = fc - 'A';
                    s.tics = tics;
                    s.bright = bright;
                    s.action = act;
                    s.next = -1;
                    int si = (int)g_states.size();
                    g_states.push_back(s);
                    if (prev >= 0 && g_states[prev].next == -1) g_states[prev].next = si;
                    if (!pending.empty()) {
                        for (auto& l : pending) labels[l] = si;
                        pending.clear();
                        loopTarget = si;
                    }
                    prev = si;
                }
            }
        }
        err = src_ + ": unexpected end of states block";
        return false;
    }
};

int labelOr0(const std::map<std::string, int>& m, const char* name) {
    auto it = m.find(name);
    return it == m.end() ? 0 : it->second;
}

}  // namespace

bool ThingDefs::parse(const std::string& text, const std::string& source, std::string& err) {
    Parser p(*this, source);
    return p.run(text, err);
}

const ActorDef* ThingDefs::find(const std::string& name) const {
    auto it = byName_.find(lower(name));
    return it == byName_.end() ? nullptr : it->second;
}

const ActorDef* ThingDefs::byDoomednum(int n) const {
    auto it = byNum_.find(n);
    return it == byNum_.end() ? nullptr : it->second;
}

int ThingDefs::weaponNum(const std::string& name) const {
    std::string n = lower(name);
    for (int i = (int)weapons.size() - 1; i >= 0; --i)
        if (lower(weapons[i]->name) == n) return i;
    return -1;
}

int ThingDefs::ammoNum(const std::string& name) const {
    std::string n = lower(name);
    for (size_t i = 0; i < ammo.size(); ++i)
        if (ammo[i].name == n) return (int)i;
    return -1;
}

void ThingDefs::finalize() {
    // Built-in player body and teleport destination marker.
    auto makeInvisibleState = [](int tics) {
        State s;
        s.spriteName = "TNT1";
        s.tics = tics;
        s.next = 0;
        g_states.push_back(s);
        return (int)g_states.size() - 1;
    };
    {
        auto p = std::make_unique<ActorDef>();
        p->name = "__player";
        p->radius = 16;
        p->height = 56;
        p->health = player.health;
        p->mass = 100;
        p->painchance = 255;
        p->reactiontime = 0;
        p->flags = MF_SOLID | MF_SHOOTABLE | MF_DROPOFF | MF_PICKUP;
        p->painsound = player.painsound;
        p->deathsound = player.deathsound;
        p->labels["SPAWN"] = makeInvisibleState(-1);
        playerActor = p.get();
        actors.push_back(std::move(p));
    }

    byName_.clear();
    byNum_.clear();
    for (auto& a : actors) {
        byName_[lower(a->name)] = a.get();
        if (a->doomednum >= 0) byNum_[a->doomednum] = a.get();
    }
    if (!byNum_.count(14)) {
        auto t = std::make_unique<ActorDef>();
        t->name = "__teleportdest";
        t->doomednum = 14;
        t->flags = MF_NOGRAVITY;
        t->labels["SPAWN"] = makeInvisibleState(-1);
        teleportDest = t.get();
        byNum_[14] = t.get();
        byName_[t->name] = t.get();
        actors.push_back(std::move(t));
    } else {
        teleportDest = byNum_[14];
    }
    // Top-level number mappings (later statements win).
    for (auto& nm : numberMap) {
        if (nm.first == 14 || (nm.first >= 1 && nm.first <= 4) || nm.first == 11) continue;
        if (lower(nm.second) == "none") {
            byNum_.erase(nm.first);
            continue;
        }
        auto it = byName_.find(lower(nm.second));
        if (it == byName_.end()) logMsg("thingdef: doomednum %d: unknown actor '%s'\n", nm.first, nm.second.c_str());
        else byNum_[nm.first] = it->second;
    }
    // Remove engine-reserved numbers from the definition table.
    for (int r : {1, 2, 3, 4, 11}) byNum_.erase(r);

    for (auto& s : g_states) s.sprite = (s.spriteName.empty() || s.spriteName == "TNT1") ? -1 : g_gfx.spriteNum(s.spriteName);

    std::map<std::string, bool> warned;
    auto resolve = [&](const std::string& n, const std::string& who) -> const ActorDef* {
        if (n.empty()) return nullptr;
        const ActorDef* d = find(n);
        if (!d && !warned[n]) {
            logMsg("thingdef: %s references unknown actor '%s'\n", who.c_str(), n.c_str());
            warned[n] = true;
        }
        return d;
    };
    for (auto& a : actors) {
        a->missileType = resolve(a->missileName, a->name);
        a->dropItem = resolve(a->dropName, a->name);
        a->spawnState = labelOr0(a->labels, "SPAWN");
        a->seeState = labelOr0(a->labels, "SEE");
        a->meleeState = labelOr0(a->labels, "MELEE");
        a->missileState = labelOr0(a->labels, "MISSILE");
        a->painState = labelOr0(a->labels, "PAIN");
        a->deathState = labelOr0(a->labels, "DEATH");
        a->xdeathState = labelOr0(a->labels, "XDEATH");
        a->crushState = labelOr0(a->labels, "CRUSH");
        for (auto& pk : a->pickups) {
            if (pk.kind == Pickup::AMMO) {
                pk.ammoType = ammoNum(pk.name);
                if (pk.ammoType < 0) logMsg("thingdef: %s: unknown ammo type '%s'\n", a->name.c_str(), pk.name.c_str());
            } else if (pk.kind == Pickup::WEAPON) {
                pk.weapon = weaponNum(pk.name);
                if (pk.weapon < 0) logMsg("thingdef: %s: unknown weapon '%s'\n", a->name.c_str(), pk.name.c_str());
            }
        }
        if (a->spawnState == 0 && a.get() != playerActor)
            logMsg("thingdef: actor '%s' has no Spawn state\n", a->name.c_str());
    }
    for (auto& w : weapons) {
        w->ammoType = (w->ammoName.empty() || w->ammoName == "none") ? -1 : ammoNum(w->ammoName);
        if (!w->ammoName.empty() && w->ammoName != "none" && w->ammoType < 0)
            logMsg("thingdef: weapon %s: unknown ammo '%s'\n", w->name.c_str(), w->ammoName.c_str());
        w->missileType = resolve(w->missileName, w->name);
        w->readyState = labelOr0(w->labels, "READY");
        w->selectState = labelOr0(w->labels, "SELECT");
        w->deselectState = labelOr0(w->labels, "DESELECT");
        w->fireState = labelOr0(w->labels, "FIRE");
        w->flashState = labelOr0(w->labels, "FLASH");
    }
    puff = find("Puff");
    blood = find("Blood");
    teleportFog = find("TeleportFog");
}
