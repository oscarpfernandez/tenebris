#include "specials.h"

#include <algorithm>
#include <cmath>

#include "actor.h"
#include "defs.h"
#include "game.h"
#include "gfx.h"
#include "player.h"
#include "sound.h"

namespace {

std::vector<std::unique_ptr<Thinker>> s_thinkers;

enum MoveResult { MR_OK, MR_CRUSHED, MR_PASTDEST };

void sectorSound(Sector* s, const char* lump) { g_sound.startSoundAt(s->soundX, s->soundY, lump, s); }

template <typename F>
void forTaggedSectors(int tag, F f) {
    for (auto& s : g_level.sectors)
        if (s.tag == tag) f(s);
}

double lowestFloorSurrounding(Sector* sec) {
    double f = sec->floorH;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec)) f = std::min(f, o->floorH);
    return f;
}
double highestFloorSurrounding(Sector* sec) {
    double f = -500;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec)) f = std::max(f, o->floorH);
    return f;
}
double nextHighestFloor(Sector* sec, double cur) {
    double best = 1e9;
    bool found = false;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec))
            if (o->floorH > cur && o->floorH < best) { best = o->floorH; found = true; }
    return found ? best : cur;
}
double lowestCeilingSurrounding(Sector* sec) {
    double c = 1e9;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec)) c = std::min(c, o->ceilH);
    return c >= 1e9 ? sec->ceilH : c;
}
double highestCeilingSurrounding(Sector* sec) {
    double c = 0;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec)) c = std::max(c, o->ceilH);
    return c;
}
int minSurroundingLight(Sector* sec, int max) {
    int m = max;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec)) m = std::min(m, o->light);
    return m;
}

bool changeSector(Sector* sec, bool crush) {
    bool nofit = false;
    const double* bb = sec->bbox;
    std::vector<Actor*> list = g_actors;
    for (Actor* a : list) {
        if (a->removed) continue;
        if (a->x + a->radius < bb[BOXLEFT] || a->x - a->radius > bb[BOXRIGHT] || a->y + a->radius < bb[BOXBOTTOM] ||
            a->y - a->radius > bb[BOXTOP])
            continue;
        if (heightClip(a)) continue;
        if (a->health <= 0 && !a->player && (a->flags & MF_CORPSE)) {
            if (a->def->crushState) setActorState(a, a->def->crushState);
            else {
                for (int i = 0; i < 3; ++i) spawnBlood(a->x, a->y, a->z + 8, 10);
                actorPlaySound(a, "DSSLOP");
                removeActor(a);
            }
            if (!a->removed) {
                a->flags &= ~MF_SOLID;
                a->height = 0;
                a->radius = 0;
            }
            continue;
        }
        if (a->flags & MF_DROPPED) {
            removeActor(a);
            continue;
        }
        if (!(a->flags & MF_SHOOTABLE)) continue;
        nofit = true;
        if (crush && !(g_game.leveltime & 3)) {
            damageActor(a, nullptr, nullptr, 10);
            spawnBlood(a->x, a->y, a->z + a->height / 2, 10);
        }
    }
    return nofit;
}

MoveResult movePlane(Sector* sec, double speed, double dest, bool crush, bool ceiling, int dir) {
    double& h = ceiling ? sec->ceilH : sec->floorH;
    double last = h;
    if (dir < 0) {
        if (h - speed < dest) {
            h = dest;
            if (changeSector(sec, crush)) {
                h = last;
                changeSector(sec, crush);
            }
            return MR_PASTDEST;
        }
        h -= speed;
        if (changeSector(sec, crush)) {
            if (ceiling && crush) return MR_CRUSHED;
            h = last;
            changeSector(sec, crush);
            return MR_CRUSHED;
        }
    } else {
        if (h + speed > dest) {
            h = dest;
            if (changeSector(sec, crush)) {
                h = last;
                changeSector(sec, crush);
            }
            return MR_PASTDEST;
        }
        h += speed;
        if (changeSector(sec, crush)) {
            if (!ceiling) {
                if (crush) return MR_CRUSHED;
                h = last;
                changeSector(sec, crush);
                return MR_CRUSHED;
            }
        }
    }
    return MR_OK;
}

// ---------------------------------------------------------------------------
// Doors

enum DoorType { DOOR_NORMAL, DOOR_CLOSE30OPEN, DOOR_CLOSE, DOOR_OPEN, DOOR_RAISEIN5MINS, DOOR_BLAZERAISE, DOOR_BLAZEOPEN, DOOR_BLAZECLOSE };
constexpr double VDOORSPEED = 2;
constexpr int VDOORWAIT = 150;

struct Door : Thinker {
    Sector* sec = nullptr;
    DoorType type = DOOR_NORMAL;
    double topheight = 0, speed = VDOORSPEED;
    int direction = 1, topwait = VDOORWAIT, topcountdown = 0;
    int closeWait = 35 * 30;  // close-wait-open delay

    void finish() {
        sec->ceilingData = nullptr;
        removed = true;
    }
    void tick() override {
        switch (direction) {
            case 0:
                if (--topcountdown <= 0) {
                    if (type == DOOR_BLAZERAISE) { direction = -1; sectorSound(sec, "DSBDCLS"); }
                    else if (type == DOOR_NORMAL) { direction = -1; sectorSound(sec, "DSDORCLS"); }
                    else if (type == DOOR_CLOSE30OPEN) { direction = 1; sectorSound(sec, "DSDOROPN"); }
                }
                break;
            case 2:
                if (--topcountdown <= 0 && type == DOOR_RAISEIN5MINS) {
                    direction = 1;
                    type = DOOR_NORMAL;
                    sectorSound(sec, "DSDOROPN");
                }
                break;
            case -1: {
                MoveResult r = movePlane(sec, speed, sec->floorH, false, true, -1);
                if (r == MR_PASTDEST) {
                    switch (type) {
                        case DOOR_BLAZERAISE:
                        case DOOR_BLAZECLOSE: finish(); sectorSound(sec, "DSBDCLS"); break;
                        case DOOR_NORMAL:
                        case DOOR_CLOSE: finish(); break;
                        case DOOR_CLOSE30OPEN: direction = 0; topcountdown = closeWait; break;
                        default: break;
                    }
                } else if (r == MR_CRUSHED) {
                    if (type != DOOR_BLAZECLOSE && type != DOOR_CLOSE) {
                        direction = 1;
                        sectorSound(sec, "DSDOROPN");
                    }
                }
                break;
            }
            case 1: {
                MoveResult r = movePlane(sec, speed, topheight, false, true, 1);
                if (r == MR_PASTDEST) {
                    switch (type) {
                        case DOOR_BLAZERAISE:
                        case DOOR_NORMAL: direction = 0; topcountdown = topwait; break;
                        case DOOR_CLOSE30OPEN:
                        case DOOR_BLAZEOPEN:
                        case DOOR_OPEN: finish(); break;
                        default: break;
                    }
                }
                break;
            }
        }
    }
};

bool doDoor(Line* line, DoorType type) {
    bool rtn = false;
    forTaggedSectors(line->tag, [&](Sector& s) {
        if (s.ceilingData) return;
        Door* d = new Door;
        addThinker(d);
        s.ceilingData = d;
        d->sec = &s;
        d->type = type;
        double top = lowestCeilingSurrounding(&s) - 4;
        switch (type) {
            case DOOR_BLAZECLOSE:
                d->topheight = top; d->direction = -1; d->speed = VDOORSPEED * 4; sectorSound(&s, "DSBDCLS"); break;
            case DOOR_CLOSE:
                d->topheight = top; d->direction = -1; sectorSound(&s, "DSDORCLS"); break;
            case DOOR_CLOSE30OPEN:
                d->topheight = s.ceilH; d->direction = -1; sectorSound(&s, "DSDORCLS"); break;
            case DOOR_BLAZERAISE:
            case DOOR_BLAZEOPEN:
                d->direction = 1; d->topheight = top; d->speed = VDOORSPEED * 4;
                if (top != s.ceilH) sectorSound(&s, "DSBDOPN");
                break;
            default:
                d->direction = 1; d->topheight = top;
                if (top != s.ceilH) sectorSound(&s, "DSDOROPN");
                break;
        }
        rtn = true;
    });
    return rtn;
}

bool hasKey(Actor* thing, int key, const char* color) {
    Player* p = thing->player;
    if (!p) return false;
    if (p->keys[key]) return true;
    playerMessage(*p, std::string("You need the ") + color + " keycard to open this door");
    g_sound.startSound(nullptr, "DSNOWAY");
    return false;
}

void verticalDoor(Line* line, Actor* thing) {
    switch (line->special) {
        case 26: case 32: if (!hasKey(thing, KEY_BLUE, "blue")) return; break;
        case 27: case 34: if (!hasKey(thing, KEY_YELLOW, "yellow")) return; break;
        case 28: case 33: if (!hasKey(thing, KEY_RED, "red")) return; break;
    }
    if (line->sidenum[1] < 0) return;
    Sector* sec = g_level.sides[line->sidenum[1]].sector;
    if (sec->ceilingData) {
        Door* d = dynamic_cast<Door*>(sec->ceilingData);
        switch (line->special) {
            case 1: case 26: case 27: case 28: case 117:
                if (!d) return;
                if (d->direction == -1) d->direction = 1;
                else {
                    if (!thing->player) return;
                    d->direction = -1;
                }
                return;
        }
        return;
    }
    sectorSound(sec, (line->special == 117 || line->special == 118) ? "DSBDOPN" : "DSDOROPN");
    Door* d = new Door;
    addThinker(d);
    sec->ceilingData = d;
    d->sec = sec;
    d->direction = 1;
    switch (line->special) {
        case 1: case 26: case 27: case 28: d->type = DOOR_NORMAL; break;
        case 31: case 32: case 33: case 34: d->type = DOOR_OPEN; line->special = 0; break;
        case 117: d->type = DOOR_BLAZERAISE; d->speed = VDOORSPEED * 4; break;
        case 118: d->type = DOOR_BLAZEOPEN; d->speed = VDOORSPEED * 4; line->special = 0; break;
    }
    d->topheight = lowestCeilingSurrounding(sec) - 4;
}

bool doLockedDoor(Line* line, DoorType type, Actor* thing) {
    if (!thing->player) return false;
    switch (line->special) {
        case 99: case 133: if (!hasKey(thing, KEY_BLUE, "blue")) return false; break;
        case 134: case 135: if (!hasKey(thing, KEY_RED, "red")) return false; break;
        case 136: case 137: if (!hasKey(thing, KEY_YELLOW, "yellow")) return false; break;
    }
    return doDoor(line, type);
}

// ---------------------------------------------------------------------------
// Lifts / platforms

enum PlatType { PLAT_PERPETUAL, PLAT_DWUS, PLAT_RAISECHANGE, PLAT_RAISENEARESTCHANGE, PLAT_BLAZEDWUS };
enum PlatStatus { PS_UP, PS_DOWN, PS_WAITING, PS_STASIS };
constexpr double PLATSPEED = 1;
constexpr int PLATWAIT = 3;

struct Plat;
std::vector<Plat*> s_plats;

struct Plat : Thinker {
    Sector* sec = nullptr;
    PlatType type = PLAT_DWUS;
    double speed = 1, low = 0, high = 0;
    int wait = 0, count = 0, tag = 0;
    PlatStatus status = PS_UP, oldstatus = PS_UP;
    bool crush = false;

    void finish() {
        sec->floorData = nullptr;
        removed = true;
        s_plats.erase(std::remove(s_plats.begin(), s_plats.end(), this), s_plats.end());
    }
    void tick() override {
        switch (status) {
            case PS_UP: {
                MoveResult r = movePlane(sec, speed, high, crush, false, 1);
                if ((type == PLAT_RAISECHANGE || type == PLAT_RAISENEARESTCHANGE) && !(g_game.leveltime & 7))
                    sectorSound(sec, "DSSTNMOV");
                if (r == MR_CRUSHED && !crush) {
                    count = wait;
                    status = PS_DOWN;
                    sectorSound(sec, "DSPSTART");
                } else if (r == MR_PASTDEST) {
                    count = wait;
                    status = PS_WAITING;
                    sectorSound(sec, "DSPSTOP");
                    if (type != PLAT_PERPETUAL) finish();
                }
                break;
            }
            case PS_DOWN:
                if (movePlane(sec, speed, low, false, false, -1) == MR_PASTDEST) {
                    count = wait;
                    status = PS_WAITING;
                    sectorSound(sec, "DSPSTOP");
                }
                break;
            case PS_WAITING:
                if (--count <= 0) {
                    status = sec->floorH == low ? PS_UP : PS_DOWN;
                    sectorSound(sec, "DSPSTART");
                }
                break;
            case PS_STASIS: break;
        }
    }
};

void activateInStasisPlats(int tag) {
    for (Plat* p : s_plats)
        if (p->tag == tag && p->status == PS_STASIS) p->status = p->oldstatus;
}

void stopPlat(Line* line) {
    for (Plat* p : s_plats)
        if (p->tag == line->tag && p->status != PS_STASIS) {
            p->oldstatus = p->status;
            p->status = PS_STASIS;
        }
}

bool doPlat(Line* line, PlatType type, double amount) {
    bool rtn = false;
    if (type == PLAT_PERPETUAL) activateInStasisPlats(line->tag);
    forTaggedSectors(line->tag, [&](Sector& s) {
        if (s.floorData) return;
        rtn = true;
        Plat* p = new Plat;
        addThinker(p);
        p->type = type;
        p->sec = &s;
        p->tag = line->tag;
        s.floorData = p;
        switch (type) {
            case PLAT_RAISENEARESTCHANGE:
                p->speed = PLATSPEED / 2;
                s.floorPic = line->front->floorPic;
                p->high = nextHighestFloor(&s, s.floorH);
                p->status = PS_UP;
                s.special = 0;
                sectorSound(&s, "DSSTNMOV");
                break;
            case PLAT_RAISECHANGE:
                p->speed = PLATSPEED / 2;
                s.floorPic = line->front->floorPic;
                p->high = s.floorH + amount;
                p->status = PS_UP;
                sectorSound(&s, "DSSTNMOV");
                break;
            case PLAT_DWUS:
            case PLAT_BLAZEDWUS:
                p->speed = PLATSPEED * (type == PLAT_DWUS ? 4 : 8);
                p->low = std::min(lowestFloorSurrounding(&s), s.floorH);
                p->high = s.floorH;
                p->wait = TICRATE * PLATWAIT;
                p->status = PS_DOWN;
                sectorSound(&s, "DSPSTART");
                break;
            case PLAT_PERPETUAL:
                p->speed = PLATSPEED * 4;
                p->low = std::min(lowestFloorSurrounding(&s), s.floorH);
                p->high = std::max(highestFloorSurrounding(&s), s.floorH);
                p->wait = TICRATE * PLATWAIT;
                p->status = (P_Random() & 1) ? PS_UP : PS_DOWN;
                sectorSound(&s, "DSPSTART");
                break;
        }
        s_plats.push_back(p);
    });
    return rtn;
}

// ---------------------------------------------------------------------------
// Floors and stairs

enum FloorType {
    FL_LOWER, FL_LOWERTOLOWEST, FL_TURBOLOWER, FL_RAISE, FL_RAISETONEAREST, FL_RAISETOTEXTURE,
    FL_LOWERANDCHANGE, FL_RAISE24, FL_RAISE24CHANGE, FL_RAISECRUSH, FL_RAISETURBO, FL_RAISE512, FL_STAIRS, FL_GENERIC
};
constexpr double FLOORSPEED = 1;

struct Floor : Thinker {
    Sector* sec = nullptr;
    FloorType type = FL_LOWER;
    bool crush = false;
    int direction = 1;
    double dest = 0, speed = FLOORSPEED;
    int newspecial = 0, texture = -1;
    int changeType = 0;  // generalized: 1 texture + zero special, 2 texture only, 3 texture + special

    void tick() override {
        MoveResult r = movePlane(sec, speed, dest, crush, false, direction);
        if (!(g_game.leveltime & 7)) sectorSound(sec, "DSSTNMOV");
        if (r == MR_PASTDEST) {
            sec->floorData = nullptr;
            if (direction == -1 && type == FL_LOWERANDCHANGE && texture >= 0) {
                sec->special = newspecial;
                sec->floorPic = texture;
            }
            if (type == FL_GENERIC && changeType && texture >= 0) {
                sec->floorPic = texture;
                if (changeType == 1) sec->special = 0;
                else if (changeType == 3) sec->special = newspecial;
            }
            removed = true;
            sectorSound(sec, "DSPSTOP");
        }
    }
};

Floor* newFloor(Sector& s, FloorType type) {
    Floor* f = new Floor;
    addThinker(f);
    s.floorData = f;
    f->sec = &s;
    f->type = type;
    return f;
}

bool doFloor(Line* line, FloorType type) {
    bool rtn = false;
    forTaggedSectors(line->tag, [&](Sector& s) {
        if (s.floorData) return;
        rtn = true;
        Floor* f = newFloor(s, type);
        switch (type) {
            case FL_LOWER: f->direction = -1; f->dest = highestFloorSurrounding(&s); break;
            case FL_LOWERTOLOWEST: f->direction = -1; f->dest = lowestFloorSurrounding(&s); break;
            case FL_TURBOLOWER:
                f->direction = -1; f->speed = FLOORSPEED * 4; f->dest = highestFloorSurrounding(&s);
                if (f->dest != s.floorH) f->dest += 8;
                break;
            case FL_RAISECRUSH:
            case FL_RAISE:
                f->crush = type == FL_RAISECRUSH;
                f->dest = std::min(lowestCeilingSurrounding(&s), s.ceilH);
                if (f->crush) f->dest -= 8;
                break;
            case FL_RAISETURBO: f->speed = FLOORSPEED * 4; f->dest = nextHighestFloor(&s, s.floorH); break;
            case FL_RAISETONEAREST: f->dest = nextHighestFloor(&s, s.floorH); break;
            case FL_RAISE24: f->dest = s.floorH + 24; break;
            case FL_RAISE512: f->dest = s.floorH + 512; break;
            case FL_RAISE24CHANGE:
                f->dest = s.floorH + 24;
                s.floorPic = line->front->floorPic;
                s.special = line->front->special;
                break;
            case FL_RAISETOTEXTURE: {
                double minsize = 32000;
                for (Line* l : s.lines) {
                    if (!l->back) continue;
                    for (int k = 0; k < 2; ++k) {
                        int t = g_level.sides[l->sidenum[k]].bottomTex;
                        if (t > 0) minsize = std::min(minsize, (double)g_gfx.textures[t].height);
                    }
                }
                f->dest = s.floorH + (minsize >= 32000 ? 0 : minsize);
                break;
            }
            case FL_LOWERANDCHANGE:
                f->direction = -1;
                f->dest = lowestFloorSurrounding(&s);
                f->texture = s.floorPic;
                for (Line* l : s.lines) {
                    Sector* o = getNextSector(l, &s);
                    if (o && o->floorH == f->dest) {
                        f->texture = o->floorPic;
                        f->newspecial = o->special;
                        break;
                    }
                }
                break;
            default: break;
        }
    });
    return rtn;
}

bool buildStairs(Line* line, bool turbo) {
    bool rtn = false;
    double speed = turbo ? FLOORSPEED * 4 : FLOORSPEED / 4;
    double stairsize = turbo ? 16 : 8;
    forTaggedSectors(line->tag, [&](Sector& s) {
        if (s.floorData) return;
        rtn = true;
        Floor* f = newFloor(s, FL_STAIRS);
        f->speed = speed;
        double height = s.floorH + stairsize;
        f->dest = height;
        int texture = s.floorPic;
        Sector* sec = &s;
        bool ok;
        int guard = 0;
        do {
            ok = false;
            for (Line* l : sec->lines) {
                if (!l->back || l->front != sec) continue;
                Sector* t = l->back;
                if (t->floorPic != texture) continue;
                height += stairsize;
                if (t->floorData) continue;
                sec = t;
                Floor* nf = newFloor(*t, FL_STAIRS);
                nf->speed = speed;
                nf->dest = height;
                ok = true;
                break;
            }
        } while (ok && ++guard < 1000);
    });
    return rtn;
}

// ---------------------------------------------------------------------------
// Ceilings / crushers

enum CeilType { CL_LOWERTOFLOOR, CL_RAISETOHIGHEST, CL_LOWERANDCRUSH, CL_CRUSHANDRAISE, CL_FASTCRUSHANDRAISE, CL_SILENTCRUSHANDRAISE, CL_GENERIC };
constexpr double CEILSPEED = 1;

struct Ceiling;
std::vector<Ceiling*> s_ceilings;

struct Ceiling : Thinker {
    Sector* sec = nullptr;
    CeilType type = CL_LOWERTOFLOOR;
    double bottom = 0, top = 0, speed = CEILSPEED;
    bool crush = false;
    int direction = -1, olddirection = -1, tag = 0;
    double baseSpeed = CEILSPEED;
    int changeType = 0, texture = -1, newspecial = 0;

    void applyChange() {
        if (!changeType || texture < 0) return;
        sec->ceilPic = texture;
        if (changeType == 1) sec->special = 0;
        else if (changeType == 3) sec->special = newspecial;
    }
    void finish() {
        sec->ceilingData = nullptr;
        removed = true;
        s_ceilings.erase(std::remove(s_ceilings.begin(), s_ceilings.end(), this), s_ceilings.end());
    }
    void tick() override {
        switch (direction) {
            case 0: break;
            case 1: {
                MoveResult r = movePlane(sec, speed, top, false, true, 1);
                if (!(g_game.leveltime & 7) && type != CL_SILENTCRUSHANDRAISE) sectorSound(sec, "DSSTNMOV");
                if (r == MR_PASTDEST) {
                    switch (type) {
                        case CL_GENERIC: applyChange(); finish(); break;
                        case CL_RAISETOHIGHEST: finish(); break;
                        case CL_SILENTCRUSHANDRAISE: sectorSound(sec, "DSPSTOP"); direction = -1; break;
                        case CL_CRUSHANDRAISE:
                        case CL_FASTCRUSHANDRAISE: direction = -1; break;
                        default: break;
                    }
                }
                break;
            }
            case -1: {
                MoveResult r = movePlane(sec, speed, bottom, crush, true, -1);
                if (!(g_game.leveltime & 7) && type != CL_SILENTCRUSHANDRAISE) sectorSound(sec, "DSSTNMOV");
                if (r == MR_PASTDEST) {
                    switch (type) {
                        case CL_GENERIC: applyChange(); finish(); break;
                        case CL_SILENTCRUSHANDRAISE: sectorSound(sec, "DSPSTOP"); speed = baseSpeed; direction = 1; break;
                        case CL_CRUSHANDRAISE: speed = baseSpeed; direction = 1; break;
                        case CL_FASTCRUSHANDRAISE: direction = 1; break;
                        case CL_LOWERANDCRUSH:
                        case CL_LOWERTOFLOOR: finish(); break;
                        default: break;
                    }
                } else if (r == MR_CRUSHED) {
                    // Slow crushers creep while crushing; fast and turbo ones (Boom: >= 3x) keep going.
                    if ((type == CL_SILENTCRUSHANDRAISE || type == CL_CRUSHANDRAISE || type == CL_LOWERANDCRUSH) &&
                        baseSpeed < 3 * CEILSPEED)
                        speed = baseSpeed / 8;
                }
                break;
            }
        }
    }
};

bool doCeiling(Line* line, CeilType type) {
    bool rtn = false;
    if (type == CL_CRUSHANDRAISE || type == CL_FASTCRUSHANDRAISE || type == CL_SILENTCRUSHANDRAISE) {
        for (Ceiling* c : s_ceilings)
            if (c->tag == line->tag && c->direction == 0) {
                c->direction = c->olddirection;
                rtn = true;
            }
    }
    forTaggedSectors(line->tag, [&](Sector& s) {
        if (s.ceilingData) return;
        rtn = true;
        Ceiling* c = new Ceiling;
        addThinker(c);
        s.ceilingData = c;
        c->sec = &s;
        c->type = type;
        c->tag = s.tag;
        switch (type) {
            case CL_FASTCRUSHANDRAISE:
                c->crush = true; c->top = s.ceilH; c->bottom = s.floorH + 8; c->direction = -1; c->speed = CEILSPEED * 2; break;
            case CL_SILENTCRUSHANDRAISE:
            case CL_CRUSHANDRAISE:
                c->crush = true; c->top = s.ceilH;
                [[fallthrough]];
            case CL_LOWERANDCRUSH:
            case CL_LOWERTOFLOOR:
                c->bottom = s.floorH + (type != CL_LOWERTOFLOOR ? 8 : 0);
                c->direction = -1;
                break;
            case CL_RAISETOHIGHEST:
                c->top = highestCeilingSurrounding(&s); c->direction = 1; break;
            default: break;
        }
        s_ceilings.push_back(c);
    });
    return rtn;
}

bool crushStop(Line* line) {
    bool rtn = false;
    for (Ceiling* c : s_ceilings)
        if (c->tag == line->tag && c->direction != 0) {
            c->olddirection = c->direction;
            c->direction = 0;
            rtn = true;
        }
    return rtn;
}

// ---------------------------------------------------------------------------
// Lights

struct LightFlash : Thinker {
    Sector* sec;
    int count, maxlight, minlight;
    void tick() override {
        if (--count > 0) return;
        if (sec->light == maxlight) { sec->light = minlight; count = (P_Random() & 7) + 1; }
        else { sec->light = maxlight; count = (P_Random() & 63) + 1; }
    }
};

struct Strobe : Thinker {
    Sector* sec;
    int count, minlight, maxlight, darktime, brighttime;
    void tick() override {
        if (--count > 0) return;
        if (sec->light == minlight) { sec->light = maxlight; count = brighttime; }
        else { sec->light = minlight; count = darktime; }
    }
};

struct Glow : Thinker {
    Sector* sec;
    int minlight, maxlight, direction = -1;
    void tick() override {
        if (direction == -1) {
            sec->light -= 8;
            if (sec->light <= minlight) { sec->light += 8; direction = 1; }
        } else {
            sec->light += 8;
            if (sec->light >= maxlight) { sec->light -= 8; direction = -1; }
        }
    }
};

struct FireFlicker : Thinker {
    Sector* sec;
    int count = 4, maxlight, minlight;
    void tick() override {
        if (--count > 0) return;
        int amount = (P_Random() & 3) * 16;
        sec->light = (sec->light - amount < minlight) ? minlight : maxlight - amount;
        count = 4;
    }
};

constexpr int STROBEBRIGHT = 5, FASTDARK = 15, SLOWDARK = 35;

void spawnStrobe(Sector& s, int dark, bool sync) {
    Strobe* f = new Strobe;
    addThinker(f);
    f->sec = &s;
    f->darktime = dark;
    f->brighttime = STROBEBRIGHT;
    f->maxlight = s.light;
    f->minlight = minSurroundingLight(&s, s.light);
    if (f->minlight == f->maxlight) f->minlight = 0;
    f->count = sync ? 1 : (P_Random() & 7) + 1;
    s.special = 0;
}

void lightTurnOn(Line* line, int bright) {
    forTaggedSectors(line->tag, [&](Sector& s) {
        int b = bright;
        if (!b) {
            for (Line* l : s.lines)
                if (Sector* o = getNextSector(l, &s)) b = std::max(b, o->light);
        }
        s.light = b;
    });
}

void turnTagLightsOff(Line* line) {
    forTaggedSectors(line->tag, [&](Sector& s) { s.light = minSurroundingLight(&s, s.light); });
}

// ---------------------------------------------------------------------------
// Switches, scrollers, teleporters

struct Button : Thinker {
    Line* line;
    int where, texture, timer;
    void tick() override {
        if (--timer > 0) return;
        Side& s = g_level.sides[line->sidenum[0]];
        (where == 0 ? s.topTex : where == 1 ? s.midTex : s.bottomTex) = texture;
        sectorSound(line->front, "DSSWTCHN");
        removed = true;
    }
};

void changeSwitchTexture(Line* line, bool useAgain) {
    bool isExit = line->special == 11 || line->special == 51;
    if (!useAgain) line->special = 0;
    if (line->sidenum[0] < 0) return;
    Side& s = g_level.sides[line->sidenum[0]];
    int* slots[3] = {&s.topTex, &s.midTex, &s.bottomTex};
    for (int w = 0; w < 3; ++w) {
        int partner = g_gfx.switchPartner(*slots[w]);
        if (partner < 0) continue;
        int original = *slots[w];
        g_sound.startSoundAt(s.sector->soundX, s.sector->soundY, isExit ? "DSSWTCHX" : "DSSWTCHN", line);
        *slots[w] = partner;
        if (useAgain) {
            Button* b = new Button;
            b->line = line;
            b->where = w;
            b->texture = original;
            b->timer = TICRATE;
            addThinker(b);
        }
        return;
    }
}

struct Scroller : Thinker {
    Side* side;
    double dx = 1, dy = 0;
    void tick() override {
        side->xoff += dx;
        side->yoff += dy;
    }
};

// Boom 250-253: scrolling floor/ceiling textures and conveyor carrying.
enum { FS_FLOOR = 1, FS_CEIL = 2, FS_CARRY = 4 };
constexpr double CARRYFACTOR = 3.0 / 32;
struct FlatScroller : Thinker {
    Sector* sec;
    double dx = 0, dy = 0;
    int mode = FS_FLOOR;
    void tick() override {
        if (mode & FS_FLOOR) { sec->floorXOff += dx; sec->floorYOff += dy; }
        if (mode & FS_CEIL) { sec->ceilXOff += dx; sec->ceilYOff += dy; }
        if (mode & FS_CARRY) {
            for (Actor* a = sec->thingList; a; a = a->snext) {
                if (a->flags & (MF_NOGRAVITY | MF_NOCLIP)) continue;
                if (a->z > a->floorz + 1 || std::fabs(a->floorz - sec->floorH) > 1) continue;
                a->momx += dx * CARRYFACTOR * 32 / 32;
                a->momy += dy * CARRYFACTOR * 32 / 32;
            }
        }
    }
};

// Boom 224 (wind) / 225 (current): constant push in sectors with the pusher bit (0x200).
struct Pusher : Thinker {
    Sector* sec;
    double xm = 0, ym = 0;
    bool wind = true;
    void tick() override {
        if (!(sec->special & 0x200)) return;
        for (Actor* a = sec->thingList; a; a = a->snext) {
            if (a->flags & (MF_NOGRAVITY | MF_NOCLIP | MF_MISSILE)) continue;
            bool onGround = a->z <= a->floorz + 1;
            double f;
            if (wind) f = onGround ? 0.5 : 1.0;
            else if (onGround) f = 1.0;
            else continue;
            a->momx += xm * f;
            a->momy += ym * f;
        }
    }
};

// Boom silent teleport (207/208, monster-only 268/269): no fog or freeze; keeps momentum
// rotated by the destination angle.
bool teleportSilent(Line* line, int side, Actor* thing) {
    if (thing->flags & MF_MISSILE) return false;
    if (side == 1) return false;
    for (auto& s : g_level.sectors) {
        if (s.tag != line->tag) continue;
        for (Actor* m : g_actors) {
            if (m->removed || m->def != g_defs.teleportDest || m->sector != &s) continue;
            double turn = angleDiff(m->angle, thing->angle);
            double dz = thing->z - thing->floorz;
            if (!teleportMove(thing, m->x, m->y)) return false;
            thing->z = thing->prevz = thing->floorz + dz;
            double c = std::cos(turn), sn = std::sin(turn);
            double mx = thing->momx, my = thing->momy;
            thing->momx = mx * c - my * sn;
            thing->momy = mx * sn + my * c;
            thing->angle = normAngle(thing->angle + turn);
            if (thing->player) {
                thing->player->viewz = thing->z + thing->player->viewheight;
                thing->player->prevViewz = thing->player->viewz;
            }
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Boom generalized linedefs

double nextLowestFloor(Sector* sec, double cur) {
    double best = -1e9;
    bool found = false;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec))
            if (o->floorH < cur && o->floorH > best) { best = o->floorH; found = true; }
    return found ? best : cur;
}
double nextHighestCeiling(Sector* sec, double cur) {
    double best = 1e9;
    bool found = false;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec))
            if (o->ceilH > cur && o->ceilH < best) { best = o->ceilH; found = true; }
    return found ? best : cur;
}
double nextLowestCeiling(Sector* sec, double cur) {
    double best = -1e9;
    bool found = false;
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec))
            if (o->ceilH < cur && o->ceilH > best) { best = o->ceilH; found = true; }
    return found ? best : cur;
}
double shortestTex(Sector* sec, bool lower) {
    double m = 32000;
    for (Line* l : sec->lines) {
        if (!l->back) continue;
        for (int k = 0; k < 2; ++k) {
            const Side& sd = g_level.sides[l->sidenum[k]];
            int t = lower ? sd.bottomTex : sd.topTex;
            if (t > 0) m = std::min(m, (double)g_gfx.textures[t].height);
        }
    }
    return m >= 32000 ? 0 : m;
}
Sector* modelSector(Sector* sec, double height, bool floor) {
    for (Line* l : sec->lines)
        if (Sector* o = getNextSector(l, sec))
            if ((floor ? o->floorH : o->ceilH) == height) return o;
    return nullptr;
}

std::vector<Sector*> genTargets(Line* line, bool manual) {
    std::vector<Sector*> v;
    if (manual) {
        if (line->back) v.push_back(line->back);
    } else {
        forTaggedSectors(line->tag, [&](Sector& s) { v.push_back(&s); });
    }
    return v;
}

bool genFloor(Line* line, int sp, bool manual) {
    bool any = false;
    const double speeds[4] = {1, 2, 4, 8};
    for (Sector* s : genTargets(line, manual)) {
        if (s->floorData) continue;
        bool up = (sp >> 6) & 1;
        int target = (sp >> 7) & 7, change = (sp >> 10) & 3;
        bool numeric = (sp >> 5) & 1;
        double cur = s->floorH, dest = cur;
        switch (target) {
            case 0: dest = highestFloorSurrounding(s); break;
            case 1: dest = lowestFloorSurrounding(s); break;
            case 2: dest = up ? nextHighestFloor(s, cur) : nextLowestFloor(s, cur); break;
            case 3: dest = std::min(lowestCeilingSurrounding(s), s->ceilH); break;
            case 4: dest = s->ceilH; break;
            case 5: dest = cur + (up ? 1 : -1) * shortestTex(s, true); break;
            case 6: dest = cur + (up ? 24 : -24); break;
            case 7: dest = cur + (up ? 32 : -32); break;
        }
        if (up) dest = std::max(dest, cur);
        else dest = std::min(dest, cur);
        Floor* f = newFloor(*s, FL_GENERIC);
        f->direction = up ? 1 : -1;
        f->speed = speeds[(sp >> 3) & 3];
        f->dest = dest;
        f->crush = (sp & 0x1000) != 0;
        if (change) {
            Sector* src = numeric ? modelSector(s, dest, true) : line->front;
            if (src) {
                f->changeType = change;
                f->texture = src->floorPic;
                f->newspecial = src->special;
            }
        }
        any = true;
    }
    return any;
}

bool genCeiling(Line* line, int sp, bool manual) {
    bool any = false;
    const double speeds[4] = {1, 2, 4, 8};
    for (Sector* s : genTargets(line, manual)) {
        if (s->ceilingData) continue;
        bool up = (sp >> 6) & 1;
        int target = (sp >> 7) & 7, change = (sp >> 10) & 3;
        bool numeric = (sp >> 5) & 1;
        double cur = s->ceilH, dest = cur;
        switch (target) {
            case 0: dest = highestCeilingSurrounding(s); break;
            case 1: dest = lowestCeilingSurrounding(s); break;
            case 2: dest = up ? nextHighestCeiling(s, cur) : nextLowestCeiling(s, cur); break;
            case 3: dest = highestFloorSurrounding(s); break;
            case 4: dest = s->floorH; break;
            case 5: dest = cur + (up ? 1 : -1) * shortestTex(s, false); break;
            case 6: dest = cur + (up ? 24 : -24); break;
            case 7: dest = cur + (up ? 32 : -32); break;
        }
        if (up) dest = std::max(dest, cur);
        else dest = std::max(std::min(dest, cur), s->floorH);
        Ceiling* c = new Ceiling;
        addThinker(c);
        s->ceilingData = c;
        c->sec = s;
        c->type = CL_GENERIC;
        c->tag = s->tag;
        c->direction = up ? 1 : -1;
        c->speed = c->baseSpeed = CEILSPEED * speeds[(sp >> 3) & 3];
        c->top = c->bottom = dest;
        c->crush = (sp & 0x1000) != 0;
        if (change) {
            Sector* src = numeric ? modelSector(s, dest, false) : line->front;
            if (src) {
                c->changeType = change;
                c->texture = src->ceilPic;
                c->newspecial = src->special;
            }
        }
        any = true;
    }
    return any;
}

// kind: 0 open-wait-close, 1 open-stay, 2 close-wait-open, 3 close-stay
bool genDoorCommon(Line* line, Actor* thing, int kind, double speed, int delay, bool manual, bool repeat) {
    bool any = false;
    bool fast = speed >= VDOORSPEED * 4;
    for (Sector* s : genTargets(line, manual)) {
        if (s->ceilingData) {
            Door* d = dynamic_cast<Door*>(s->ceilingData);
            if (manual && repeat && d && (kind == 0 || kind == 2)) {
                if (d->direction == -1) d->direction = 1;
                else if (thing->player) d->direction = -1;
                any = true;
            }
            continue;
        }
        Door* d = new Door;
        addThinker(d);
        s->ceilingData = d;
        d->sec = s;
        d->speed = speed;
        d->topwait = delay;
        d->closeWait = delay;
        double top = lowestCeilingSurrounding(s) - 4;
        switch (kind) {
            case 0: d->type = fast ? DOOR_BLAZERAISE : DOOR_NORMAL; d->direction = 1; d->topheight = top; break;
            case 1: d->type = fast ? DOOR_BLAZEOPEN : DOOR_OPEN; d->direction = 1; d->topheight = top; break;
            case 2: d->type = DOOR_CLOSE30OPEN; d->direction = -1; d->topheight = s->ceilH; break;
            default: d->type = fast ? DOOR_BLAZECLOSE : DOOR_CLOSE; d->direction = -1; d->topheight = top; break;
        }
        if (d->direction == 1) {
            if (top != s->ceilH) sectorSound(s, fast ? "DSBDOPN" : "DSDOROPN");
        } else {
            sectorSound(s, fast ? "DSBDCLS" : "DSDORCLS");
        }
        any = true;
    }
    return any;
}

bool genDoor(Line* line, Actor* thing, int sp, bool manual, bool repeat) {
    const int delays[4] = {35, 150, 315, 1050};
    return genDoorCommon(line, thing, (sp >> 5) & 3, VDOORSPEED * (1 << ((sp >> 3) & 3)), delays[(sp >> 8) & 3], manual,
                         repeat);
}

bool genLockedDoor(Line* line, Actor* thing, int sp, bool manual, bool repeat) {
    Player* p = thing->player;
    if (!p) return false;
    int key = (sp >> 6) & 7;
    bool ok;
    const char* need = "a";
    switch (key) {
        case 0: ok = p->keys[KEY_BLUE] || p->keys[KEY_YELLOW] || p->keys[KEY_RED]; need = "any"; break;
        case 1: case 4: ok = p->keys[KEY_RED]; need = "the red"; break;
        case 2: case 5: ok = p->keys[KEY_BLUE]; need = "the blue"; break;
        case 3: case 6: ok = p->keys[KEY_YELLOW]; need = "the yellow"; break;
        default: ok = p->keys[KEY_BLUE] && p->keys[KEY_YELLOW] && p->keys[KEY_RED]; need = "all three"; break;
    }
    if (!ok) {
        playerMessage(*p, std::string("You need ") + need + (key == 7 ? " keycards" : " keycard") + " to open this");
        g_sound.startSound(nullptr, "DSNOWAY");
        return false;
    }
    return genDoorCommon(line, thing, (sp >> 5) & 1, VDOORSPEED * (1 << ((sp >> 3) & 3)), 150, manual, repeat);
}

bool genLift(Line* line, int sp, bool manual) {
    const int delays[4] = {35, 105, 175, 350};
    int target = (sp >> 8) & 3;
    if (target == 3) activateInStasisPlats(line->tag);
    bool any = false;
    for (Sector* s : genTargets(line, manual)) {
        if (s->floorData) continue;
        Plat* p = new Plat;
        addThinker(p);
        s->floorData = p;
        p->sec = s;
        p->tag = s->tag;
        p->speed = PLATSPEED * (2 << ((sp >> 3) & 3));
        p->wait = delays[(sp >> 6) & 3];
        p->high = s->floorH;
        switch (target) {
            case 0: p->low = std::min(lowestFloorSurrounding(s), s->floorH); break;
            case 1: p->low = std::min(nextLowestFloor(s, s->floorH), s->floorH); break;
            case 2: p->low = std::min(lowestCeilingSurrounding(s), s->floorH); break;
            default:
                p->low = std::min(lowestFloorSurrounding(s), s->floorH);
                p->high = std::max(highestFloorSurrounding(s), s->floorH);
                break;
        }
        p->type = target == 3 ? PLAT_PERPETUAL : PLAT_DWUS;
        p->status = target == 3 ? ((P_Random() & 1) ? PS_UP : PS_DOWN) : PS_DOWN;
        sectorSound(s, "DSPSTART");
        s_plats.push_back(p);
        any = true;
    }
    return any;
}

bool genStairs(Line* line, int sp, bool manual) {
    const double speeds[4] = {FLOORSPEED / 4, FLOORSPEED / 2, FLOORSPEED * 2, FLOORSPEED * 4};
    const double steps[4] = {4, 8, 16, 24};
    double speed = speeds[(sp >> 3) & 3], step = steps[(sp >> 6) & 3] * (((sp >> 8) & 1) ? 1 : -1);
    bool ignoreTex = (sp >> 9) & 1;
    bool any = false;
    for (Sector* start : genTargets(line, manual)) {
        if (start->floorData) continue;
        any = true;
        double height = start->floorH + step;
        Floor* f = newFloor(*start, FL_STAIRS);
        f->speed = speed;
        f->dest = height;
        f->direction = step > 0 ? 1 : -1;
        int texture = start->floorPic;
        Sector* sec = start;
        bool ok;
        int guard = 0;
        do {
            ok = false;
            for (Line* l : sec->lines) {
                if (!l->back || l->front != sec) continue;
                Sector* t = l->back;
                if (!ignoreTex && t->floorPic != texture) continue;
                if (t->floorData) continue;
                height += step;
                sec = t;
                Floor* nf = newFloor(*t, FL_STAIRS);
                nf->speed = speed;
                nf->dest = height;
                nf->direction = step > 0 ? 1 : -1;
                ok = true;
                break;
            }
        } while (ok && ++guard < 1000);
    }
    return any;
}

bool genCrusher(Line* line, int sp, bool manual) {
    bool silent = (sp >> 6) & 1;
    double speed = CEILSPEED * (1 << ((sp >> 3) & 3));
    bool any = false;
    for (Ceiling* c : s_ceilings)
        if (c->tag == line->tag && c->direction == 0) { c->direction = c->olddirection; any = true; }
    for (Sector* s : genTargets(line, manual)) {
        if (s->ceilingData) continue;
        Ceiling* c = new Ceiling;
        addThinker(c);
        s->ceilingData = c;
        c->sec = s;
        c->tag = s->tag;
        c->type = silent ? CL_SILENTCRUSHANDRAISE : CL_CRUSHANDRAISE;
        c->crush = true;
        c->top = s->ceilH;
        c->bottom = s->floorH + 8;
        c->direction = -1;
        c->speed = c->baseSpeed = speed;
        s_ceilings.push_back(c);
        any = true;
    }
    return any;
}

// how: 0 = walked over, 1 = used, 2 = shot. Returns true if the line is a generalized type.
bool generalized(Line* line, Actor* thing, int side, int how) {
    int sp = line->special;
    if (sp < 0x2F80 || sp > 0x7FFF) return false;
    int trig = sp & 7;
    bool repeat = trig & 1;
    bool walk = trig <= 1, sw = trig == 2 || trig == 3, gun = trig == 4 || trig == 5, push = trig >= 6;
    if ((how == 0 && !walk) || (how == 1 && !(sw || push)) || (how == 2 && !gun)) return true;
    if (how == 1 && side == 1) return true;
    bool monsterBit = false;
    int cat = sp >= 0x6000 ? 0 : sp >= 0x4000 ? 1 : sp >= 0x3C00 ? 2 : sp >= 0x3800 ? 3 : sp >= 0x3400 ? 4 : sp >= 0x3000 ? 5 : 6;
    if (cat == 2) monsterBit = (sp >> 7) & 1;
    else if (cat >= 4) monsterBit = (sp >> 5) & 1;
    if (!thing->player) {
        if ((thing->flags & MF_MISSILE) || !monsterBit || sw || gun) return true;
        if (line->flags & ML_SECRET) return true;
    }
    bool ok = false;
    switch (cat) {
        case 0: ok = genFloor(line, sp, push); break;
        case 1: ok = genCeiling(line, sp, push); break;
        case 2: ok = genDoor(line, thing, sp, push, repeat); break;
        case 3: ok = genLockedDoor(line, thing, sp, push, repeat); break;
        case 4: ok = genLift(line, sp, push); break;
        case 5: ok = genStairs(line, sp, push); break;
        default: ok = genCrusher(line, sp, push); break;
    }
    if (ok) {
        if (sw || gun) changeSwitchTexture(line, repeat);
        else if (!repeat) line->special = 0;
    }
    return true;
}

bool teleport(Line* line, int side, Actor* thing) {
    if (thing->flags & MF_MISSILE) return false;
    if (side == 1) return false;
    for (auto& s : g_level.sectors) {
        if (s.tag != line->tag) continue;
        for (Actor* m : g_actors) {
            if (m->removed || m->def != g_defs.teleportDest || m->sector != &s) continue;
            double ox = thing->x, oy = thing->y, oz = thing->z;
            if (!teleportMove(thing, m->x, m->y)) return false;
            thing->z = thing->floorz;
            thing->prevz = thing->z;
            if (thing->player) {
                thing->player->viewz = thing->z + thing->player->viewheight;
                thing->player->prevViewz = thing->player->viewz;
            }
            if (g_defs.teleportFog) {
                Actor* f1 = spawnActor(g_defs.teleportFog, ox, oy, oz);
                actorPlaySound(f1, "DSTELEPT");
                Actor* f2 = spawnActor(g_defs.teleportFog, m->x + 20 * std::cos(m->angle),
                                       m->y + 20 * std::sin(m->angle), thing->z);
                actorPlaySound(f2, "DSTELEPT");
            } else {
                g_sound.startSound(nullptr, "DSTELEPT");
            }
            if (thing->player) thing->reactiontime = 18;
            thing->angle = m->angle;
            thing->momx = thing->momy = thing->momz = 0;
            return true;
        }
    }
    return false;
}

}  // namespace

// ---------------------------------------------------------------------------

void addThinker(Thinker* t) { s_thinkers.emplace_back(t); }

void runThinkers() {
    for (size_t i = 0; i < s_thinkers.size(); ++i) {
        Thinker* t = s_thinkers[i].get();
        if (!t->removed) t->tick();
    }
    s_thinkers.erase(std::remove_if(s_thinkers.begin(), s_thinkers.end(),
                                    [](const std::unique_ptr<Thinker>& t) { return t->removed; }),
                     s_thinkers.end());
}

void clearThinkers() {
    s_thinkers.clear();
    s_plats.clear();
    s_ceilings.clear();
}

void crossSpecialLine(Line* line, int side, Actor* thing) {
    if (generalized(line, thing, side, 0)) return;
    if (!thing->player) {
        if (thing->flags & MF_MISSILE) return;
        switch (line->special) {
            case 39: case 97: case 125: case 126: case 4: case 10: case 88: case 207: case 208: case 268: case 269: break;
            default: return;
        }
    }
    auto once = [&]() { line->special = 0; };
    switch (line->special) {
        // --- W1 ---
        case 2: doDoor(line, DOOR_OPEN); once(); break;
        case 3: doDoor(line, DOOR_CLOSE); once(); break;
        case 4: doDoor(line, DOOR_NORMAL); once(); break;
        case 5: doFloor(line, FL_RAISE); once(); break;
        case 6: doCeiling(line, CL_FASTCRUSHANDRAISE); once(); break;
        case 8: buildStairs(line, false); once(); break;
        case 10: doPlat(line, PLAT_DWUS, 0); once(); break;
        case 12: lightTurnOn(line, 0); once(); break;
        case 13: lightTurnOn(line, 255); once(); break;
        case 16: doDoor(line, DOOR_CLOSE30OPEN); once(); break;
        case 17:
            forTaggedSectors(line->tag, [](Sector& s) { spawnStrobe(s, SLOWDARK, false); });
            once();
            break;
        case 19: doFloor(line, FL_LOWER); once(); break;
        case 22: doPlat(line, PLAT_RAISENEARESTCHANGE, 0); once(); break;
        case 25: doCeiling(line, CL_CRUSHANDRAISE); once(); break;
        case 30: doFloor(line, FL_RAISETOTEXTURE); once(); break;
        case 35: lightTurnOn(line, 35); once(); break;
        case 36: doFloor(line, FL_TURBOLOWER); once(); break;
        case 37: doFloor(line, FL_LOWERANDCHANGE); once(); break;
        case 38: doFloor(line, FL_LOWERTOLOWEST); once(); break;
        case 39: if (teleport(line, side, thing)) once(); break;
        case 40: doCeiling(line, CL_RAISETOHIGHEST); doFloor(line, FL_LOWERTOLOWEST); once(); break;
        case 44: doCeiling(line, CL_LOWERANDCRUSH); once(); break;
        case 52: g_game.exitLevel(false); break;
        case 53: doPlat(line, PLAT_PERPETUAL, 0); once(); break;
        case 54: stopPlat(line); once(); break;
        case 56: doFloor(line, FL_RAISECRUSH); once(); break;
        case 57: crushStop(line); once(); break;
        case 58: doFloor(line, FL_RAISE24); once(); break;
        case 59: doFloor(line, FL_RAISE24CHANGE); once(); break;
        case 100: buildStairs(line, true); once(); break;
        case 104: turnTagLightsOff(line); once(); break;
        case 108: doDoor(line, DOOR_BLAZERAISE); once(); break;
        case 109: doDoor(line, DOOR_BLAZEOPEN); once(); break;
        case 110: doDoor(line, DOOR_BLAZECLOSE); once(); break;
        case 119: doFloor(line, FL_RAISETONEAREST); once(); break;
        case 121: doPlat(line, PLAT_BLAZEDWUS, 0); once(); break;
        case 124: g_game.exitLevel(true); break;
        case 125: if (!thing->player && teleport(line, side, thing)) once(); break;
        case 130: doFloor(line, FL_RAISETURBO); once(); break;
        case 141: doCeiling(line, CL_SILENTCRUSHANDRAISE); once(); break;
        // --- WR ---
        case 72: doCeiling(line, CL_LOWERANDCRUSH); break;
        case 73: doCeiling(line, CL_CRUSHANDRAISE); break;
        case 74: crushStop(line); break;
        case 75: doDoor(line, DOOR_CLOSE); break;
        case 76: doDoor(line, DOOR_CLOSE30OPEN); break;
        case 77: doCeiling(line, CL_FASTCRUSHANDRAISE); break;
        case 79: lightTurnOn(line, 35); break;
        case 80: lightTurnOn(line, 0); break;
        case 81: lightTurnOn(line, 255); break;
        case 82: doFloor(line, FL_LOWERTOLOWEST); break;
        case 83: doFloor(line, FL_LOWER); break;
        case 84: doFloor(line, FL_LOWERANDCHANGE); break;
        case 86: doDoor(line, DOOR_OPEN); break;
        case 87: doPlat(line, PLAT_PERPETUAL, 0); break;
        case 88: doPlat(line, PLAT_DWUS, 0); break;
        case 89: stopPlat(line); break;
        case 90: doDoor(line, DOOR_NORMAL); break;
        case 91: doFloor(line, FL_RAISE); break;
        case 92: doFloor(line, FL_RAISE24); break;
        case 93: doFloor(line, FL_RAISE24CHANGE); break;
        case 94: doFloor(line, FL_RAISECRUSH); break;
        case 95: doPlat(line, PLAT_RAISENEARESTCHANGE, 0); break;
        case 96: doFloor(line, FL_RAISETOTEXTURE); break;
        case 97: teleport(line, side, thing); break;
        case 98: doFloor(line, FL_TURBOLOWER); break;
        case 105: doDoor(line, DOOR_BLAZERAISE); break;
        case 106: doDoor(line, DOOR_BLAZEOPEN); break;
        case 107: doDoor(line, DOOR_BLAZECLOSE); break;
        case 120: doPlat(line, PLAT_BLAZEDWUS, 0); break;
        case 126: if (!thing->player) teleport(line, side, thing); break;
        case 128: doFloor(line, FL_RAISETONEAREST); break;
        case 129: doFloor(line, FL_RAISETURBO); break;
        // --- Boom ---
        case 207: if (teleportSilent(line, side, thing)) once(); break;
        case 208: teleportSilent(line, side, thing); break;
        case 268: if (!thing->player && teleportSilent(line, side, thing)) once(); break;
        case 269: if (!thing->player) teleportSilent(line, side, thing); break;
        default: break;
    }
}

bool useSpecialLine(Actor* thing, Line* line, int side) {
    if (line->special >= 0x2F80) {
        int before = line->special;
        generalized(line, thing, side, 1);
        return before != 0;
    }
    if (side) return false;
    if (!thing->player) {
        if (line->flags & ML_SECRET) return false;
        switch (line->special) {
            case 1: case 32: case 33: case 34: break;
            default: return false;
        }
    }
    auto sw = [&](bool ok, bool repeat) {
        if (ok) changeSwitchTexture(line, repeat);
    };
    switch (line->special) {
        // manual doors
        case 1: case 26: case 27: case 28: case 31: case 32: case 33: case 34: case 117: case 118:
            verticalDoor(line, thing);
            break;
        // S1 switches
        case 7: sw(buildStairs(line, false), false); break;
        case 9: sw(doFloor(line, FL_LOWERTOLOWEST), false); break;  // donut approximation
        case 11:
            changeSwitchTexture(line, false);
            g_game.exitLevel(false);
            break;
        case 14: sw(doPlat(line, PLAT_RAISECHANGE, 32), false); break;
        case 15: sw(doPlat(line, PLAT_RAISECHANGE, 24), false); break;
        case 18: sw(doFloor(line, FL_RAISETONEAREST), false); break;
        case 20: sw(doPlat(line, PLAT_RAISENEARESTCHANGE, 0), false); break;
        case 21: sw(doPlat(line, PLAT_DWUS, 0), false); break;
        case 23: sw(doFloor(line, FL_LOWERTOLOWEST), false); break;
        case 29: sw(doDoor(line, DOOR_NORMAL), false); break;
        case 41: sw(doCeiling(line, CL_LOWERTOFLOOR), false); break;
        case 49: sw(doCeiling(line, CL_CRUSHANDRAISE), false); break;
        case 50: sw(doDoor(line, DOOR_CLOSE), false); break;
        case 51:
            changeSwitchTexture(line, false);
            g_game.exitLevel(true);
            break;
        case 55: sw(doFloor(line, FL_RAISECRUSH), false); break;
        case 71: sw(doFloor(line, FL_TURBOLOWER), false); break;
        case 101: sw(doFloor(line, FL_RAISE), false); break;
        case 102: sw(doFloor(line, FL_LOWER), false); break;
        case 103: sw(doDoor(line, DOOR_OPEN), false); break;
        case 111: sw(doDoor(line, DOOR_BLAZERAISE), false); break;
        case 112: sw(doDoor(line, DOOR_BLAZEOPEN), false); break;
        case 113: sw(doDoor(line, DOOR_BLAZECLOSE), false); break;
        case 122: sw(doPlat(line, PLAT_BLAZEDWUS, 0), false); break;
        case 127: sw(buildStairs(line, true), false); break;
        case 131: sw(doFloor(line, FL_RAISETURBO), false); break;
        case 133: case 135: case 137: sw(doLockedDoor(line, DOOR_BLAZEOPEN, thing), false); break;
        case 140: sw(doFloor(line, FL_RAISE512), false); break;
        // SR switches
        case 42: sw(doDoor(line, DOOR_CLOSE), true); break;
        case 43: sw(doCeiling(line, CL_LOWERTOFLOOR), true); break;
        case 45: sw(doFloor(line, FL_LOWER), true); break;
        case 60: sw(doFloor(line, FL_LOWERTOLOWEST), true); break;
        case 61: sw(doDoor(line, DOOR_OPEN), true); break;
        case 62: sw(doPlat(line, PLAT_DWUS, 0), true); break;
        case 63: sw(doDoor(line, DOOR_NORMAL), true); break;
        case 64: sw(doFloor(line, FL_RAISE), true); break;
        case 65: sw(doFloor(line, FL_RAISECRUSH), true); break;
        case 66: sw(doPlat(line, PLAT_RAISECHANGE, 24), true); break;
        case 67: sw(doPlat(line, PLAT_RAISECHANGE, 32), true); break;
        case 68: sw(doPlat(line, PLAT_RAISENEARESTCHANGE, 0), true); break;
        case 69: sw(doFloor(line, FL_RAISETONEAREST), true); break;
        case 70: sw(doFloor(line, FL_TURBOLOWER), true); break;
        case 99: case 134: case 136: sw(doLockedDoor(line, DOOR_BLAZEOPEN, thing), true); break;
        case 114: sw(doDoor(line, DOOR_BLAZERAISE), true); break;
        case 115: sw(doDoor(line, DOOR_BLAZEOPEN), true); break;
        case 116: sw(doDoor(line, DOOR_BLAZECLOSE), true); break;
        case 123: sw(doPlat(line, PLAT_BLAZEDWUS, 0), true); break;
        case 132: sw(doFloor(line, FL_RAISETURBO), true); break;
        case 138: lightTurnOn(line, 255); changeSwitchTexture(line, true); break;
        case 139: lightTurnOn(line, 35); changeSwitchTexture(line, true); break;
        default: return false;
    }
    return true;
}

void shootSpecialLine(Actor* thing, Line* line) {
    if (generalized(line, thing, 0, 2)) return;
    if (!thing->player && line->special != 46) return;
    switch (line->special) {
        case 24: if (doFloor(line, FL_RAISE)) changeSwitchTexture(line, false); break;
        case 46: if (doDoor(line, DOOR_OPEN)) changeSwitchTexture(line, true); break;
        case 47: if (doPlat(line, PLAT_RAISENEARESTCHANGE, 0)) changeSwitchTexture(line, false); break;
        case 197: changeSwitchTexture(line, false); g_game.exitLevel(false); break;  // Boom G1 exit
        case 198: changeSwitchTexture(line, false); g_game.exitLevel(true); break;   // Boom G1 secret exit
        default: break;
    }
}

void playerInSpecialSector(Player& p) {
    Sector* sec = p.mo->sector;
    if (!sec || std::fabs(p.mo->z - sec->floorH) > 0.01) return;
    bool tick32 = !(g_game.leveltime & 0x1f);
    if (sec->special & 0x80) {  // Boom secret bit
        p.secretcount++;
        sec->special &= ~0x80;
        playerMessage(p, "You found a secret area!");
        g_sound.startSound(nullptr, "DSSECRET");
    }
    if ((sec->special & 0x60) && tick32) {  // Boom damage bits: 5 / 10 / 20
        static const int dmg[4] = {0, 5, 10, 20};
        damageActor(p.mo, nullptr, nullptr, dmg[(sec->special >> 5) & 3]);
    }
    switch (sec->special & 31) {
        case 5: if (tick32) damageActor(p.mo, nullptr, nullptr, 10); break;
        case 7: if (tick32) damageActor(p.mo, nullptr, nullptr, 5); break;
        case 16:
        case 4: if (tick32) damageActor(p.mo, nullptr, nullptr, 20); break;
        case 9:
            p.secretcount++;
            sec->special &= ~31;
            playerMessage(p, "You found a secret area!");
            g_sound.startSound(nullptr, "DSSECRET");
            break;
        case 11:
            p.god = false;
            if (tick32) damageActor(p.mo, nullptr, nullptr, 20);
            if (p.health <= 10) g_game.exitLevel(false);
            break;
        default: break;
    }
}

void spawnSpecials() {
    setupStaticSpecials();
    for (auto& s : g_level.sectors) {
        int boomBits = s.special & ~31;
        switch (s.special & 31) {
            case 1: {
                LightFlash* f = new LightFlash;
                addThinker(f);
                f->sec = &s;
                f->maxlight = s.light;
                f->minlight = minSurroundingLight(&s, s.light);
                f->count = (P_Random() & 63) + 1;
                s.special = boomBits;
                break;
            }
            case 2: spawnStrobe(s, FASTDARK, false); break;
            case 3: spawnStrobe(s, SLOWDARK, false); break;
            case 4: spawnStrobe(s, FASTDARK, false); s.special = boomBits | 4; break;
            case 8: {
                Glow* g = new Glow;
                addThinker(g);
                g->sec = &s;
                g->minlight = minSurroundingLight(&s, s.light);
                g->maxlight = s.light;
                s.special = boomBits;
                break;
            }
            case 10: {
                Door* d = new Door;
                addThinker(d);
                s.ceilingData = d;
                d->sec = &s;
                d->direction = 0;
                d->type = DOOR_NORMAL;
                d->topcountdown = 30 * TICRATE;
                d->topheight = s.ceilH;
                s.special = boomBits;
                break;
            }
            case 12: spawnStrobe(s, SLOWDARK, true); break;
            case 13: spawnStrobe(s, FASTDARK, true); break;
            case 14: {
                Door* d = new Door;
                addThinker(d);
                s.ceilingData = d;
                d->sec = &s;
                d->direction = 2;
                d->type = DOOR_RAISEIN5MINS;
                d->topheight = lowestCeilingSurrounding(&s) - 4;
                d->topcountdown = 5 * 60 * TICRATE;
                s.special = boomBits;
                break;
            }
            case 17: {
                FireFlicker* f = new FireFlicker;
                addThinker(f);
                f->sec = &s;
                f->maxlight = s.light;
                f->minlight = minSurroundingLight(&s, s.light) + 16;
                s.special = boomBits;
                break;
            }
            default: break;
        }
    }
    for (auto& l : g_level.lines) {
        Side* front = l.sidenum[0] >= 0 ? &g_level.sides[l.sidenum[0]] : nullptr;
        auto wall = [&](Side* sd, double dx, double dy) {
            Scroller* sc = new Scroller;
            sc->side = sd;
            sc->dx = dx;
            sc->dy = dy;
            addThinker(sc);
        };
        double ldx = l.dx / 32, ldy = l.dy / 32;  // Boom scroll speed: line vector >> 5
        switch (l.special) {
            case 48: if (front) wall(front, 1, 0); break;
            case 85: if (front) wall(front, -1, 0); break;  // Boom: scroll right
            case 255: if (front) wall(front, -front->xoff, front->yoff); break;
            case 254: {  // scroll tagged walls along the control line
                for (auto& o : g_level.lines) {
                    if (&o == &l || o.tag != l.tag || o.sidenum[0] < 0) continue;
                    double len = std::hypot(o.dx, o.dy);
                    if (len <= 0) continue;
                    double x = (ldx * o.dx + ldy * o.dy) / len, y = (ldy * o.dx - ldx * o.dy) / len;
                    wall(&g_level.sides[o.sidenum[0]], x, y);
                }
                break;
            }
            case 250: case 251: case 252: case 253: {
                int mode = l.special == 250 ? FS_CEIL : l.special == 251 ? FS_FLOOR : l.special == 252 ? FS_CARRY
                                                                                     : (FS_FLOOR | FS_CARRY);
                forTaggedSectors(l.tag, [&](Sector& sec) {
                    FlatScroller* f = new FlatScroller;
                    f->sec = &sec;
                    f->dx = ldx;
                    f->dy = ldy;
                    f->mode = mode;
                    addThinker(f);
                });
                break;
            }
            case 224: case 225:
                forTaggedSectors(l.tag, [&](Sector& sec) {
                    Pusher* p = new Pusher;
                    p->sec = &sec;
                    p->xm = l.dx / 128;
                    p->ym = l.dy / 128;
                    p->wind = l.special == 224;
                    addThinker(p);
                });
                break;
            default: break;
        }
    }
}

int countSecrets() {
    int n = 0;
    for (auto& s : g_level.sectors) n += (s.special & 31) == 9 || (s.special & 0x80);
    return n;
}

// Boom/MBF effects that are pure level data (re-applied after loading a save).
void setupStaticSpecials() {
    for (auto& l : g_level.lines) {
        auto tagged = [&](auto f) { forTaggedSectors(l.tag, f); };
        switch (l.special) {
            case 213: tagged([&](Sector& s) { s.floorLightSec = l.front; }); break;
            case 261: tagged([&](Sector& s) { s.ceilLightSec = l.front; }); break;
            case 223: {  // friction from the line length (Boom formula)
                double len = std::hypot(l.dx, l.dy);
                double fr = (0x1EB8 * len) / 0x80 + 0xD000;
                fr = std::clamp(fr, 0.0, 65536.0);
                double mf = fr > 0xE800 ? ((0x10092 - fr) * 0x70) / 0x158 : ((fr - 0xDB34) * 0x0A) / 0x80;
                if (mf < 32) mf = 32;
                tagged([&](Sector& s) {
                    s.friction = fr / 65536.0;
                    s.moveFactor = mf / 2048.0;
                });
                break;
            }
            case 260:
                if (l.tag == 0) l.translucent = true;
                else
                    for (auto& o : g_level.lines)
                        if (o.tag == l.tag) o.translucent = true;
                break;
            case 271:
            case 272: tagged([&](Sector& s) { s.skyLine = &l; s.skyFlip = l.special == 272; }); break;
            default: break;
        }
    }
}

// ---------------------------------------------------------------------------
// Save / load of active thinkers (see savegame.h)

#include "savegame.h"

namespace {
enum ThinkerTag { TK_DOOR = 1, TK_PLAT, TK_FLOOR, TK_CEILING, TK_FLASH, TK_STROBE, TK_GLOW, TK_FLICKER, TK_BUTTON, TK_SCROLLER, TK_FLATSCROLL, TK_PUSHER, TK_END = 255 };
int secIdx(const Sector* s) { return s ? s->index : -1; }
Sector* secAt(int i) { return (i >= 0 && i < (int)g_level.sectors.size()) ? &g_level.sectors[i] : nullptr; }
}  // namespace

void saveThinkers(SaveWriter& w) {
    for (auto& up : s_thinkers) {
        Thinker* t = up.get();
        if (t->removed) continue;
        if (auto* d = dynamic_cast<Door*>(t)) {
            w.u8(TK_DOOR); w.i32(secIdx(d->sec)); w.i32(d->type); w.f64(d->topheight); w.f64(d->speed);
            w.i32(d->direction); w.i32(d->topwait); w.i32(d->topcountdown); w.i32(d->closeWait);
        } else if (auto* p = dynamic_cast<Plat*>(t)) {
            w.u8(TK_PLAT); w.i32(secIdx(p->sec)); w.i32(p->type); w.f64(p->speed); w.f64(p->low); w.f64(p->high);
            w.i32(p->wait); w.i32(p->count); w.i32(p->tag); w.i32(p->status); w.i32(p->oldstatus); w.u8(p->crush);
        } else if (auto* f = dynamic_cast<Floor*>(t)) {
            w.u8(TK_FLOOR); w.i32(secIdx(f->sec)); w.i32(f->type); w.u8(f->crush); w.i32(f->direction); w.f64(f->dest);
            w.f64(f->speed); w.i32(f->newspecial); w.i32(f->texture); w.i32(f->changeType);
        } else if (auto* c = dynamic_cast<Ceiling*>(t)) {
            w.u8(TK_CEILING); w.i32(secIdx(c->sec)); w.i32(c->type); w.f64(c->bottom); w.f64(c->top); w.f64(c->speed);
            w.u8(c->crush); w.i32(c->direction); w.i32(c->olddirection); w.i32(c->tag);
            w.f64(c->baseSpeed); w.i32(c->changeType); w.i32(c->texture); w.i32(c->newspecial);
        } else if (auto* l = dynamic_cast<LightFlash*>(t)) {
            w.u8(TK_FLASH); w.i32(secIdx(l->sec)); w.i32(l->count); w.i32(l->maxlight); w.i32(l->minlight);
        } else if (auto* s = dynamic_cast<Strobe*>(t)) {
            w.u8(TK_STROBE); w.i32(secIdx(s->sec)); w.i32(s->count); w.i32(s->minlight); w.i32(s->maxlight);
            w.i32(s->darktime); w.i32(s->brighttime);
        } else if (auto* g = dynamic_cast<Glow*>(t)) {
            w.u8(TK_GLOW); w.i32(secIdx(g->sec)); w.i32(g->minlight); w.i32(g->maxlight); w.i32(g->direction);
        } else if (auto* ff = dynamic_cast<FireFlicker*>(t)) {
            w.u8(TK_FLICKER); w.i32(secIdx(ff->sec)); w.i32(ff->count); w.i32(ff->maxlight); w.i32(ff->minlight);
        } else if (auto* b = dynamic_cast<Button*>(t)) {
            w.u8(TK_BUTTON); w.i32(b->line->index); w.i32(b->where); w.i32(b->texture); w.i32(b->timer);
        } else if (auto* sc = dynamic_cast<Scroller*>(t)) {
            w.u8(TK_SCROLLER); w.i32((int32_t)(sc->side - &g_level.sides[0])); w.f64(sc->dx); w.f64(sc->dy);
        } else if (auto* fs = dynamic_cast<FlatScroller*>(t)) {
            w.u8(TK_FLATSCROLL); w.i32(secIdx(fs->sec)); w.f64(fs->dx); w.f64(fs->dy); w.i32(fs->mode);
        } else if (auto* pu = dynamic_cast<Pusher*>(t)) {
            w.u8(TK_PUSHER); w.i32(secIdx(pu->sec)); w.f64(pu->xm); w.f64(pu->ym); w.u8(pu->wind);
        }
    }
    w.u8(TK_END);
}

bool loadThinkers(SaveReader& r) {
    clearThinkers();
    for (;;) {
        int tag = r.u8();
        if (!r.ok()) return false;
        if (tag == TK_END) return true;
        switch (tag) {
            case TK_DOOR: {
                Door* d = new Door;
                d->sec = secAt(r.i32()); d->type = (DoorType)r.i32(); d->topheight = r.f64(); d->speed = r.f64();
                d->direction = r.i32(); d->topwait = r.i32(); d->topcountdown = r.i32(); d->closeWait = r.i32();
                if (!d->sec || !r.ok()) { delete d; return false; }
                addThinker(d);
                d->sec->ceilingData = d;
                break;
            }
            case TK_PLAT: {
                Plat* p = new Plat;
                p->sec = secAt(r.i32()); p->type = (PlatType)r.i32(); p->speed = r.f64(); p->low = r.f64(); p->high = r.f64();
                p->wait = r.i32(); p->count = r.i32(); p->tag = r.i32(); p->status = (PlatStatus)r.i32();
                p->oldstatus = (PlatStatus)r.i32(); p->crush = r.u8() != 0;
                if (!p->sec || !r.ok()) { delete p; return false; }
                addThinker(p);
                p->sec->floorData = p;
                s_plats.push_back(p);
                break;
            }
            case TK_FLOOR: {
                Floor* f = new Floor;
                f->sec = secAt(r.i32()); f->type = (FloorType)r.i32(); f->crush = r.u8() != 0; f->direction = r.i32();
                f->dest = r.f64(); f->speed = r.f64(); f->newspecial = r.i32(); f->texture = r.i32();
                f->changeType = r.i32();
                if (!f->sec || !r.ok()) { delete f; return false; }
                addThinker(f);
                f->sec->floorData = f;
                break;
            }
            case TK_CEILING: {
                Ceiling* c = new Ceiling;
                c->sec = secAt(r.i32()); c->type = (CeilType)r.i32(); c->bottom = r.f64(); c->top = r.f64(); c->speed = r.f64();
                c->crush = r.u8() != 0; c->direction = r.i32(); c->olddirection = r.i32(); c->tag = r.i32();
                c->baseSpeed = r.f64(); c->changeType = r.i32(); c->texture = r.i32(); c->newspecial = r.i32();
                if (!c->sec || !r.ok()) { delete c; return false; }
                addThinker(c);
                c->sec->ceilingData = c;
                s_ceilings.push_back(c);
                break;
            }
            case TK_FLASH: {
                LightFlash* l = new LightFlash;
                l->sec = secAt(r.i32()); l->count = r.i32(); l->maxlight = r.i32(); l->minlight = r.i32();
                if (!l->sec || !r.ok()) { delete l; return false; }
                addThinker(l);
                break;
            }
            case TK_STROBE: {
                Strobe* s = new Strobe;
                s->sec = secAt(r.i32()); s->count = r.i32(); s->minlight = r.i32(); s->maxlight = r.i32();
                s->darktime = r.i32(); s->brighttime = r.i32();
                if (!s->sec || !r.ok()) { delete s; return false; }
                addThinker(s);
                break;
            }
            case TK_GLOW: {
                Glow* g = new Glow;
                g->sec = secAt(r.i32()); g->minlight = r.i32(); g->maxlight = r.i32(); g->direction = r.i32();
                if (!g->sec || !r.ok()) { delete g; return false; }
                addThinker(g);
                break;
            }
            case TK_FLICKER: {
                FireFlicker* f = new FireFlicker;
                f->sec = secAt(r.i32()); f->count = r.i32(); f->maxlight = r.i32(); f->minlight = r.i32();
                if (!f->sec || !r.ok()) { delete f; return false; }
                addThinker(f);
                break;
            }
            case TK_BUTTON: {
                int li = r.i32();
                Button* b = new Button;
                b->where = r.i32(); b->texture = r.i32(); b->timer = r.i32();
                if (li < 0 || li >= (int)g_level.lines.size() || !r.ok()) { delete b; return false; }
                b->line = &g_level.lines[li];
                addThinker(b);
                break;
            }
            case TK_SCROLLER: {
                int si = r.i32();
                if (si < 0 || si >= (int)g_level.sides.size() || !r.ok()) return false;
                Scroller* sc = new Scroller;
                sc->side = &g_level.sides[si];
                sc->dx = r.f64();
                sc->dy = r.f64();
                addThinker(sc);
                break;
            }
            case TK_FLATSCROLL: {
                FlatScroller* f = new FlatScroller;
                f->sec = secAt(r.i32()); f->dx = r.f64(); f->dy = r.f64(); f->mode = r.i32();
                if (!f->sec || !r.ok()) { delete f; return false; }
                addThinker(f);
                break;
            }
            case TK_PUSHER: {
                Pusher* pu = new Pusher;
                pu->sec = secAt(r.i32()); pu->xm = r.f64(); pu->ym = r.f64(); pu->wind = r.u8() != 0;
                if (!pu->sec || !r.ok()) { delete pu; return false; }
                addThinker(pu);
                break;
            }
            default:
                return false;
        }
    }
}
