// Monster behaviour and the actor-state action dispatcher.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "actor.h"
#include "defs.h"
#include "game.h"
#include "player.h"
#include "sound.h"
#include "specials.h"

extern bool g_floatok;

namespace {

enum { DI_EAST, DI_NORTHEAST, DI_NORTH, DI_NORTHWEST, DI_WEST, DI_SOUTHWEST, DI_SOUTH, DI_SOUTHEAST, DI_NODIR };
const double kXSpeed[8] = {1, 0.70710678, 0, -0.70710678, -1, -0.70710678, 0, 0.70710678};
const double kYSpeed[8] = {0, 0.70710678, 1, 0.70710678, 0, -0.70710678, -1, -0.70710678};
const int kOpposite[9] = {DI_WEST, DI_SOUTHWEST, DI_SOUTH, DI_SOUTHEAST, DI_EAST, DI_NORTHEAST, DI_NORTH, DI_NORTHWEST, DI_NODIR};
const int kDiags[4] = {DI_NORTHWEST, DI_NORTHEAST, DI_SOUTHWEST, DI_SOUTHEAST};

bool targetAlive(Actor* a) { return a->target && !a->target->removed && a->target->health > 0; }

bool lookForPlayers(Actor* a, bool allaround) {
    Player& p = g_player;
    if (!p.mo || p.mo->health <= 0 || p.state != PST_LIVE) return false;
    if (!checkSight(a, p.mo)) return false;
    if (!allaround) {
        double an = angleDiff(std::atan2(p.mo->y - a->y, p.mo->x - a->x), a->angle);
        if (std::fabs(an) > PI / 2) {
            double dist = approxDist(p.mo->x - a->x, p.mo->y - a->y);
            if (dist > a->def->meleeRange) return false;  // behind and not close
        }
    }
    a->target = p.mo;
    return true;
}

bool checkMeleeRange(Actor* a) {
    if (!targetAlive(a)) return false;
    Actor* t = a->target;
    double dist = approxDist(t->x - a->x, t->y - a->y);
    if (dist >= a->def->meleeRange - 20 + t->radius) return false;
    return checkSight(a, t);
}

bool checkMissileRange(Actor* a) {
    if (!checkSight(a, a->target)) return false;
    if (a->flags & MF_JUSTHIT) {
        a->flags &= ~MF_JUSTHIT;
        return true;
    }
    if (a->reactiontime) return false;
    double dist = approxDist(a->x - a->target->x, a->y - a->target->y) - 64;
    if (!a->def->meleeState) dist -= 128;
    if (dist > 200) dist = 200;
    return P_Random() >= dist;
}

bool moveInDir(Actor* a) {
    if (a->movedir == DI_NODIR) return false;
    double tx = a->x + a->def->speed * kXSpeed[a->movedir];
    double ty = a->y + a->def->speed * kYSpeed[a->movedir];
    if (!tryMove(a, tx, ty)) {
        if (a->removed) return false;
        if ((a->flags & MF_FLOAT) && g_floatok) {
            if (a->z < g_tm.floorz) a->z += FLOATSPEED;
            else a->z -= FLOATSPEED;
            a->flags |= MF_INFLOAT;
            return true;
        }
        if (g_tm.specials.empty()) return false;
        a->movedir = DI_NODIR;
        bool good = false;
        std::vector<Line*> spec = g_tm.specials;
        for (Line* l : spec)
            if (useSpecialLine(a, l, 0)) good = true;
        return good;
    }
    a->flags &= ~MF_INFLOAT;
    if (!(a->flags & MF_FLOAT)) a->z = a->floorz;
    return true;
}

bool tryWalk(Actor* a) {
    if (!moveInDir(a)) return false;
    a->movecount = P_Random() & 15;
    return true;
}

void newChaseDir(Actor* a) {
    if (!a->target) return;
    int olddir = a->movedir;
    int turnaround = kOpposite[olddir];
    double dx = a->target->x - a->x, dy = a->target->y - a->y;
    int d1 = dx > 10 ? DI_EAST : dx < -10 ? DI_WEST : DI_NODIR;
    int d2 = dy < -10 ? DI_SOUTH : dy > 10 ? DI_NORTH : DI_NODIR;
    if (d1 != DI_NODIR && d2 != DI_NODIR) {
        a->movedir = kDiags[((dy < 0) << 1) + (dx > 0)];
        if (a->movedir != turnaround && tryWalk(a)) return;
    }
    if (P_Random() > 200 || std::fabs(dy) > std::fabs(dx)) std::swap(d1, d2);
    if (d1 == turnaround) d1 = DI_NODIR;
    if (d2 == turnaround) d2 = DI_NODIR;
    if (d1 != DI_NODIR) {
        a->movedir = d1;
        if (tryWalk(a)) return;
    }
    if (d2 != DI_NODIR) {
        a->movedir = d2;
        if (tryWalk(a)) return;
    }
    if (olddir != DI_NODIR) {
        a->movedir = olddir;
        if (tryWalk(a)) return;
    }
    if (P_Random() & 1) {
        for (int t = DI_EAST; t <= DI_SOUTHEAST; ++t)
            if (t != turnaround) { a->movedir = t; if (tryWalk(a)) return; }
    } else {
        for (int t = DI_SOUTHEAST; t >= DI_EAST; --t)
            if (t != turnaround) { a->movedir = t; if (tryWalk(a)) return; }
    }
    if (turnaround != DI_NODIR) {
        a->movedir = turnaround;
        if (tryWalk(a)) return;
    }
    a->movedir = DI_NODIR;
}

void faceTarget(Actor* a) {
    if (!a->target) return;
    a->flags &= ~MF_AMBUSH;
    a->angle = std::atan2(a->target->y - a->y, a->target->x - a->x);
    if (a->target->flags & MF_SHADOW) a->angle += (P_Random() - P_Random()) * deg2rad(360.0 / 2048);
}

void doMelee(Actor* a) {
    if (!a->target) return;
    faceTarget(a);
    if (checkMeleeRange(a)) {
        actorPlaySound(a, a->def->attacksound);
        damageActor(a->target, a, a, randRange(a->def->meleeMin, a->def->meleeMax));
    }
}

void doMissile(Actor* a) {
    if (!a->target) return;
    faceTarget(a);
    actorPlaySound(a, a->def->attacksound);
    spawnMissile(a, a->target, a->def->missileType);
}

}  // namespace

void actorPlaySound(Actor* a, const std::string& lump) {
    if (!lump.empty()) g_sound.startSound(a, lump);
}

void callActorAction(Actor* a, const State& st) {
    const ActorDef* d = a->def;
    static const bool traceActions = getenv("TNB_TRACE_ACTIONS") != nullptr;
    if (traceActions && st.action >= A_CHARGE && st.action <= A_SHOCKWAVE)
        logMsg("tic %d action %d by %s at (%.0f,%.0f,%.0f)\n", g_game.leveltime, (int)st.action, d->name.c_str(),
               a->x, a->y, a->z);
    switch (st.action) {
        case A_LOOK: {
            a->threshold = 0;
            Actor* targ = a->sector ? a->sector->soundTarget : nullptr;
            bool found = false;
            if (targ && (targ->flags & MF_SHOOTABLE) && targ->health > 0) {
                a->target = targ;
                if (!(a->flags & MF_AMBUSH) || checkSight(a, targ)) found = true;
            }
            if (!found && !lookForPlayers(a, false)) return;
            actorPlaySound(a, d->seesound);
            if (d->seeState) setActorState(a, d->seeState);
            break;
        }
        case A_CHASE: {
            if (a->reactiontime) a->reactiontime--;
            if (a->threshold) {
                if (!targetAlive(a)) a->threshold = 0;
                else a->threshold--;
            }
            if (a->movedir < 8) {
                double want = a->movedir * (PI / 4);
                double delta = angleDiff(want, a->angle);
                if (std::fabs(delta) <= PI / 4 + 1e-6) a->angle = want;
                else a->angle += delta > 0 ? PI / 4 : -PI / 4;
                a->angle = normAngle(a->angle);
            }
            if (!targetAlive(a) || !(a->target->flags & MF_SHOOTABLE)) {
                if (lookForPlayers(a, true)) return;
                setActorState(a, d->spawnState);
                return;
            }
            if (a->flags & MF_JUSTATTACKED) {
                a->flags &= ~MF_JUSTATTACKED;
                if (g_game.skill < 5) newChaseDir(a);
                return;
            }
            if (d->meleeState && checkMeleeRange(a)) {
                setActorState(a, d->meleeState);
                return;
            }
            if (d->missileState && !(g_game.skill < 5 && a->movecount) && checkMissileRange(a)) {
                a->flags |= MF_JUSTATTACKED;
                setActorState(a, d->missileState);
                return;
            }
            if (--a->movecount < 0 || !moveInDir(a)) {
                if (!a->removed) newChaseDir(a);
            }
            if (!a->removed && !d->activesound.empty() && P_Random() < 3) actorPlaySound(a, d->activesound);
            break;
        }
        case A_FACETARGET:
            faceTarget(a);
            break;
        case A_SHOOT: {
            if (!a->target) return;
            faceTarget(a);
            actorPlaySound(a, d->attacksound);
            double slope = aimLineAttack(a, a->angle, MISSILERANGE).slope;
            int count = d->hsCount > 0 ? d->hsCount : 1;
            for (int i = 0; i < count; ++i) {
                double an = a->angle + (P_Random() - P_Random()) / 255.0 * deg2rad(d->hsSpread);
                lineAttack(a, an, MISSILERANGE, slope, randRange(d->hsMin, d->hsMax));
            }
            break;
        }
        case A_MELEE:
            doMelee(a);
            break;
        case A_MISSILE:
            doMissile(a);
            break;
        case A_COMBOATTACK:
            if (!a->target) return;
            if (checkMeleeRange(a)) doMelee(a);
            else doMissile(a);
            break;
        case A_PAIN:
            actorPlaySound(a, d->painsound);
            break;
        case A_SCREAM:
            actorPlaySound(a, d->deathsound);
            break;
        case A_XSCREAM:
            actorPlaySound(a, d->xdeathsound.empty() ? "DSGIB" : d->xdeathsound);
            break;
        case A_FALL:
            a->flags &= ~MF_SOLID;
            break;
        case A_EXPLODE: {
            int dmg = st.nargs >= 1 ? (int)st.args[0] : d->explodeDamage;
            double rad = st.nargs >= 2 ? st.args[1] : d->explodeRadius;
            radiusAttack(a, a->target ? a->target : a, dmg, rad);
            break;
        }
        case A_CHARGE: {
            if (!targetAlive(a)) return;
            faceTarget(a);
            double speed = st.nargs >= 1 ? st.args[0] : 20;
            double an = std::atan2(a->target->y - a->y, a->target->x - a->x);
            a->flags |= MF_CHARGING;
            a->chargeTics = TICRATE;
            a->momx = std::cos(an) * speed;
            a->momy = std::sin(an) * speed;
            break;
        }
        case A_LEAP: {
            if (!targetAlive(a)) return;
            faceTarget(a);
            double maxSpeed = st.nargs >= 1 ? st.args[0] : 12;
            double vz = st.nargs >= 2 ? st.args[1] : 8;
            double dx = a->target->x - a->x, dy = a->target->y - a->y;
            double airtime = 2 * vz / GRAVITY + 1;
            double speed = std::clamp(std::sqrt(dx * dx + dy * dy) / airtime, 4.0, maxSpeed);
            double an = std::atan2(dy, dx);
            a->flags |= MF_CHARGING | MF_LEAPING;
            a->chargeTics = 2 * TICRATE;
            a->momx = std::cos(an) * speed;
            a->momy = std::sin(an) * speed;
            a->momz = vz;
            break;
        }
        case A_LOB:
            if (!targetAlive(a)) return;
            faceTarget(a);
            actorPlaySound(a, d->attacksound);
            spawnLobbedMissile(a, a->target, d->missileType);
            break;
        case A_MISSILESPREAD: {
            if (!targetAlive(a)) return;
            faceTarget(a);
            actorPlaySound(a, d->attacksound);
            int count = st.nargs >= 1 ? std::max(1, (int)st.args[0]) : 3;
            double spread = deg2rad(st.nargs >= 2 ? st.args[1] : 10);
            for (int i = 0; i < count; ++i) {
                double off = count == 1 ? 0 : -spread + 2 * spread * i / (count - 1);
                spawnMissile(a, a->target, d->missileType, off);
                if (a->removed || !a->target) break;
            }
            break;
        }
        case A_KEEPFIRING: {
            faceTarget(a);
            int chance = st.nargs >= 1 ? (int)st.args[0] : 40;
            if (P_Random() < chance) return;
            if (!targetAlive(a) || !checkSight(a, a->target)) setActorState(a, d->seeState);
            break;
        }
        case A_BLINK: {
            if (!targetAlive(a)) return;
            Actor* t = a->target;
            double mind = st.nargs >= 1 ? st.args[0] : 128, maxd = st.nargs >= 2 ? st.args[1] : 256;
            double ox = a->x, oy = a->y;
            for (int tries = 0; tries < 16; ++tries) {
                // prefer spots behind the target (outside its view)
                double spread = tries < 8 ? PI / 2 : PI;
                double an = t->angle + PI + (P_Random() - 128) / 128.0 * spread;
                double d = mind + (maxd - mind) * P_Random() / 255.0;
                double nx = t->x + std::cos(an) * d, ny = t->y + std::sin(an) * d;
                if (!relocateActor(a, nx, ny)) continue;
                if (checkSight(a, t)) {
                    faceTarget(a);
                    return;
                }
                relocateActor(a, ox, oy);
            }
            break;
        }
        case A_SPAWNCHILD: {
            const ActorDef* cd = st.sarg.empty() ? nullptr : g_defs.find(st.sarg);
            if (!cd) return;
            int count = st.nargs >= 1 ? std::max(1, (int)st.args[0]) : 1;
            // Optional cap on living offspring of this type in the level (default 6).
            int maxAlive = st.nargs >= 2 ? (int)st.args[1] : 6;
            int alive = 0;
            for (const Actor* o : g_actors)
                if (!o->removed && o->def == cd && o->health > 0) ++alive;
            count = std::min(count, std::max(0, maxAlive - alive));
            for (int i = 0; i < count; ++i) {
                double an = a->angle + (i - (count - 1) / 2.0) * 0.6;
                double d = a->radius + cd->radius + 6;
                double cx = a->x + std::cos(an) * d, cy = a->y + std::sin(an) * d;
                Actor* c = spawnActor(cd, cx, cy, (cd->flags & MF_FLOAT) ? a->z + a->height / 2 : ONFLOORZ);
                if (c->removed) continue;
                if (!actorFitsAt(c, cx, cy)) {
                    removeActor(c);
                    continue;
                }
                c->flags &= ~MF_COUNTKILL;  // offspring do not count towards kills
                c->angle = an;
                c->target = a->target;
                c->momx = std::cos(an) * 4;
                c->momy = std::sin(an) * 4;
                if (cd->seeState) setActorState(c, cd->seeState);
            }
            break;
        }
        case A_SHOCKWAVE:
            shockwave(a, st.nargs >= 1 ? (int)st.args[0] : 60, st.nargs >= 2 ? st.args[1] : 192);
            break;
        case A_PLAYSOUND:
            actorPlaySound(a, st.sarg);
            break;
        case A_ACTIVESOUND:
            actorPlaySound(a, d->activesound);
            break;
        default:
            break;  // weapon actions are ignored on actors
    }
}
