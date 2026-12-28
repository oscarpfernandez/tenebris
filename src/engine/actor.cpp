// Actor lifetime, state machine, movement, collision and damage.
#include "actor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "defs.h"
#include "game.h"
#include "player.h"
#include "sound.h"
#include "specials.h"

std::vector<Actor*> g_actors;
MoveCheck g_tm;
static int s_nextId = 1;
static Line* s_floorLine = nullptr;
bool g_floatok = false;

int randRange(int lo, int hi) {
    if (hi <= lo) return lo;
    int r = (P_Random() << 8) | P_Random();
    return lo + r % (hi - lo + 1);
}

// ---------------------------------------------------------------------------
// Lifetime

void linkToSector(Actor* a) {
    Sector* s = g_level.sectorAt(a->x, a->y);
    a->sector = s;
    a->sprev = nullptr;
    a->snext = s->thingList;
    if (s->thingList) s->thingList->sprev = a;
    s->thingList = a;
}

void unlinkFromSector(Actor* a) {
    if (!a->sector) return;
    if (a->snext) a->snext->sprev = a->sprev;
    if (a->sprev) a->sprev->snext = a->snext;
    else a->sector->thingList = a->snext;
    a->snext = a->sprev = nullptr;
    a->sector = nullptr;
}

Actor* spawnActor(const ActorDef* def, double x, double y, double z) {
    Actor* a = new Actor;
    a->id = s_nextId++;
    a->def = def;
    a->x = x;
    a->y = y;
    a->radius = def->radius;
    a->height = def->height;
    a->flags = def->flags;
    a->health = def->health;
    a->reactiontime = g_game.skill >= 5 ? 0 : def->reactiontime;
    a->state = def->spawnState;
    a->tics = g_states[def->spawnState].tics;
    linkToSector(a);
    a->floorz = a->sector->floorH;
    a->ceilingz = a->sector->ceilH;
    a->dropoffz = a->floorz;
    if (z == ONFLOORZ) a->z = a->floorz;
    else if (z == ONCEILINGZ) a->z = a->ceilingz - a->height;
    else a->z = z;
    a->prevx = a->x;
    a->prevy = a->y;
    a->prevz = a->z;
    g_actors.push_back(a);
    if (def->spawnState == 0) removeActor(a);
    return a;
}

void removeActor(Actor* a) {
    if (a->removed) return;
    a->removed = true;
    unlinkFromSector(a);
    g_sound.actorRemoved(a);
}

void cleanupActors() {
    bool any = false;
    for (Actor* a : g_actors) any |= a->removed;
    if (!any) return;
    for (Actor* a : g_actors) {
        if (a->target && a->target->removed) a->target = nullptr;
        if (a->tracer && a->tracer->removed) a->tracer = nullptr;
    }
    if (g_player.attacker && g_player.attacker->removed) g_player.attacker = nullptr;
    for (auto& s : g_level.sectors)
        if (s.soundTarget && s.soundTarget->removed) s.soundTarget = nullptr;
    auto it = std::remove_if(g_actors.begin(), g_actors.end(), [](Actor* a) {
        if (!a->removed) return false;
        delete a;
        return true;
    });
    g_actors.erase(it, g_actors.end());
}

void clearAllActors() {
    for (Actor* a : g_actors) {
        g_sound.actorRemoved(a);
        delete a;
    }
    g_actors.clear();
    for (auto& s : g_level.sectors) {
        s.thingList = nullptr;
        s.soundTarget = nullptr;
    }
}

bool setActorState(Actor* a, int st) {
    int guard = 0;
    do {
        if (st <= 0 || st >= (int)g_states.size()) {
            a->state = 0;
            removeActor(a);
            return false;
        }
        const State& s = g_states[st];
        a->state = st;
        a->tics = s.tics;
        if (s.action != A_NONE) callActorAction(a, s);
        if (a->removed) return false;
        st = s.next;
    } while (a->tics == 0 && ++guard < 100);
    return true;
}

void stopCharge(Actor* a) {
    if (!(a->flags & MF_CHARGING)) return;
    a->flags &= ~(MF_CHARGING | MF_LEAPING);
    a->momx = a->momy = 0;
    a->chargeTics = 0;
    if (a->health > 0 && a->def->seeState) setActorState(a, a->def->seeState);
}

// A charging / leaping actor ran into something.
static void chargeImpact(Actor* a, Actor* hit) {
    if (hit && (hit->flags & MF_SHOOTABLE) && hit->health > 0) {
        actorPlaySound(a, a->def->attacksound);
        damageActor(hit, a, a, randRange(a->def->meleeMin, a->def->meleeMax));
    }
    if (!a->removed) stopCharge(a);
}

static void actorTick(Actor* a) {
    a->prevx = a->x;
    a->prevy = a->y;
    a->prevz = a->z;
    if ((a->flags & (MF_SEEKER | MF_MISSILE)) == (MF_SEEKER | MF_MISSILE) && a->tracer && a->tracer->health > 0) {
        Actor* t = a->tracer;
        double want = std::atan2(t->y - a->y, t->x - a->x);
        double maxTurn = deg2rad(a->def->seekTurn);
        a->angle = normAngle(a->angle + std::clamp(angleDiff(want, a->angle), -maxTurn, maxTurn));
        double speed = a->def->speed > 0 ? a->def->speed : 10;
        a->momx = std::cos(a->angle) * speed;
        a->momy = std::sin(a->angle) * speed;
        double dist = std::max(1.0, approxDist(t->x - a->x, t->y - a->y) / speed);
        a->momz = std::clamp((t->z + t->height / 2 - a->z) / dist, -speed / 2, speed / 2);
    }
    if ((a->flags & MF_CHARGING) && --a->chargeTics <= 0) {
        stopCharge(a);
        if (a->removed) return;
    }
    if (a->momx != 0 || a->momy != 0) {
        xyMovement(a);
        if (a->removed) return;
    }
    if (a->z != a->floorz || a->momz != 0) {
        zMovement(a);
        if (a->removed) return;
    }
    if (a->tics != -1) {
        if (--a->tics <= 0) setActorState(a, g_states[a->state].next);
    }
}

void runActors() {
    for (size_t i = 0; i < g_actors.size(); ++i) {
        Actor* a = g_actors[i];
        if (!a->removed) actorTick(a);
    }
}

// ---------------------------------------------------------------------------
// Collision

static bool checkLine(Actor* a, const double box[4], Line* l) {
    if (box[BOXRIGHT] <= l->bbox[BOXLEFT] || box[BOXLEFT] >= l->bbox[BOXRIGHT] || box[BOXTOP] <= l->bbox[BOXBOTTOM] ||
        box[BOXBOTTOM] >= l->bbox[BOXTOP])
        return true;
    if (boxOnLineSide(box, l) != -1) return true;
    if (!l->back) {
        g_tm.blockLine = l;
        return false;
    }
    if (!(a->flags & MF_MISSILE)) {
        if (l->flags & ML_BLOCKING) {
            g_tm.blockLine = l;
            return false;
        }
        if (!a->player && (l->flags & ML_BLOCKMONSTERS)) {
            g_tm.blockLine = l;
            return false;
        }
    }
    Opening o = lineOpening(l);
    if (o.top < g_tm.ceilingz) {
        g_tm.ceilingz = o.top;
        g_tm.ceilingLine = l;
    }
    if (o.bottom > g_tm.floorz) {
        g_tm.floorz = o.bottom;
        s_floorLine = l;
    }
    if (o.lowfloor < g_tm.dropoffz) g_tm.dropoffz = o.lowfloor;
    if (l->special) g_tm.specials.push_back(l);
    return true;
}

static bool checkPositionEx(Actor* a, double x, double y, bool pickups, bool things) {
    g_tm.specials.clear();
    g_tm.blockLine = g_tm.ceilingLine = nullptr;
    g_tm.blockThing = nullptr;
    s_floorLine = nullptr;
    double r = a->radius;
    double box[4] = {y + r, y - r, x - r, x + r};
    Sector* sec = g_level.sectorAt(x, y);
    g_tm.floorz = g_tm.dropoffz = sec->floorH;
    g_tm.ceilingz = sec->ceilH;
    if (a->flags & MF_NOCLIP) return true;

    if (things) {
        for (size_t i = 0; i < g_actors.size(); ++i) {
            Actor* b = g_actors[i];
            if (b == a || b->removed) continue;
            if (!(b->flags & (MF_SOLID | MF_SPECIAL | MF_SHOOTABLE))) continue;
            double bd = b->radius + r;
            if (std::fabs(b->x - x) >= bd || std::fabs(b->y - y) >= bd) continue;
            if (a->flags & MF_MISSILE) {
                if (a->z > b->z + b->height) continue;
                if (a->z + a->height < b->z) continue;
                if (b == a->target) continue;
                if (!(b->flags & MF_SHOOTABLE)) {
                    if (b->flags & MF_SOLID) {
                        g_tm.blockThing = b;
                        return false;
                    }
                    continue;
                }
                g_tm.blockThing = b;
                return false;
            }
            if (b->flags & MF_SPECIAL) {
                if (pickups && (a->flags & MF_PICKUP)) touchSpecialThing(b, a);
                if (!(b->flags & MF_SOLID)) continue;
            }
            if (b->flags & MF_SOLID) {
                g_tm.blockThing = b;
                return false;
            }
        }
    }

    ++g_level.validCount;
    int bx0 = g_level.blockX(box[BOXLEFT]), bx1 = g_level.blockX(box[BOXRIGHT]);
    int by0 = g_level.blockY(box[BOXBOTTOM]), by1 = g_level.blockY(box[BOXTOP]);
    for (int bx = bx0; bx <= bx1; ++bx)
        for (int by = by0; by <= by1; ++by)
            if (!g_level.blockLines_(bx, by, [&](Line* l) { return checkLine(a, box, l); })) return false;
    return true;
}

bool checkPosition(Actor* a, double x, double y, bool pickups) { return checkPositionEx(a, x, y, pickups, true); }

// Position test including step / headroom / dropoff rules (no movement).
static bool positionOk(Actor* a, double x, double y, bool pickups) {
    g_floatok = false;
    if (!checkPositionEx(a, x, y, pickups, true)) return false;
    if (a->flags & MF_NOCLIP) return true;
    if (g_tm.ceilingz - g_tm.floorz < a->height) {
        g_tm.blockLine = g_tm.ceilingLine ? g_tm.ceilingLine : s_floorLine;
        return false;
    }
    g_floatok = true;
    if (!(a->flags & MF_TELEPORT) && g_tm.ceilingz - a->z < a->height) {
        g_tm.blockLine = g_tm.ceilingLine;
        return false;
    }
    if (!(a->flags & MF_TELEPORT) && g_tm.floorz - a->z > MAXSTEP) {
        g_tm.blockLine = s_floorLine;
        return false;
    }
    if (!(a->flags & (MF_DROPOFF | MF_FLOAT | MF_MISSILE)) && g_tm.floorz - g_tm.dropoffz > MAXSTEP) return false;
    return true;
}

bool actorFitsAt(Actor* a, double x, double y) { return positionOk(a, x, y, false); }

bool relocateActor(Actor* a, double x, double y) {
    Sector* s = g_level.sectorAt(x, y);
    double oldz = a->z;
    a->z = s->floorH;
    if (!positionOk(a, x, y, false) || std::fabs(g_tm.floorz - s->floorH) > 0.5) {
        a->z = oldz;
        return false;
    }
    unlinkFromSector(a);
    a->x = a->prevx = x;
    a->y = a->prevy = y;
    a->floorz = g_tm.floorz;
    a->ceilingz = g_tm.ceilingz;
    a->dropoffz = g_tm.dropoffz;
    a->z = a->prevz = (a->flags & MF_FLOAT) ? std::clamp(oldz, a->floorz, a->ceilingz - a->height) : a->floorz;
    linkToSector(a);
    return true;
}

bool tryMove(Actor* a, double x, double y) {
    if (!positionOk(a, x, y, true)) return false;
    double oldx = a->x, oldy = a->y;
    unlinkFromSector(a);
    a->x = x;
    a->y = y;
    a->floorz = g_tm.floorz;
    a->ceilingz = g_tm.ceilingz;
    a->dropoffz = g_tm.dropoffz;
    linkToSector(a);
    if (!(a->flags & (MF_TELEPORT | MF_NOCLIP))) {
        std::vector<Line*> spec = g_tm.specials;
        for (int i = (int)spec.size() - 1; i >= 0; --i) {
            Line* l = spec[i];
            if (!l->special) continue;
            int side = pointOnLineSide(x, y, l);
            int oldside = pointOnLineSide(oldx, oldy, l);
            if (side != oldside) crossSpecialLine(l, oldside, a);
            if (a->removed) return true;
        }
    }
    return true;
}

void playerSlideMove(Actor* a, double dx, double dy) {
    Line* hitLine = g_tm.blockLine;
    double lo = 0, hi = 1;
    for (int i = 0; i < 6; ++i) {
        double m = (lo + hi) / 2;
        if (positionOk(a, a->x + dx * m, a->y + dy * m, false)) lo = m;
        else {
            hi = m;
            if (g_tm.blockLine) hitLine = g_tm.blockLine;
        }
    }
    if (lo > 0) tryMove(a, a->x + dx * lo, a->y + dy * lo);
    double rx = dx * (1 - lo), ry = dy * (1 - lo);
    if (hitLine) {
        double len = std::hypot(hitLine->dx, hitLine->dy);
        if (len > 0) {
            double lx = hitLine->dx / len, ly = hitLine->dy / len;
            double dot = rx * lx + ry * ly;
            if (std::fabs(dot) > 0.001 && tryMove(a, a->x + lx * dot, a->y + ly * dot)) {
                double md = a->momx * lx + a->momy * ly;
                a->momx = lx * md;
                a->momy = ly * md;
                return;
            }
        }
    }
    if (tryMove(a, a->x + rx, a->y)) {
        a->momy = 0;
        return;
    }
    if (tryMove(a, a->x, a->y + ry)) {
        a->momx = 0;
        return;
    }
    a->momx = a->momy = 0;
}

bool teleportMove(Actor* a, double x, double y) {
    double r = a->radius;
    for (size_t i = 0; i < g_actors.size(); ++i) {
        Actor* b = g_actors[i];
        if (b == a || b->removed || !(b->flags & MF_SHOOTABLE)) continue;
        double bd = b->radius + r;
        if (std::fabs(b->x - x) >= bd || std::fabs(b->y - y) >= bd) continue;
        if (!a->player) return false;  // only players telefrag
        damageActor(b, a, a, 10000);
    }
    checkPositionEx(a, x, y, false, false);
    unlinkFromSector(a);
    a->x = x;
    a->y = y;
    a->floorz = g_tm.floorz;
    a->ceilingz = g_tm.ceilingz;
    a->dropoffz = g_tm.dropoffz;
    linkToSector(a);
    a->prevx = x;
    a->prevy = y;
    return true;
}

bool heightClip(Actor* a) {
    bool onfloor = std::fabs(a->z - a->floorz) < 0.01;
    checkPositionEx(a, a->x, a->y, false, false);
    a->floorz = g_tm.floorz;
    a->ceilingz = g_tm.ceilingz;
    a->dropoffz = g_tm.dropoffz;
    if (onfloor) {
        a->z = a->floorz;
    } else if (a->z + a->height > a->ceilingz) {
        a->z = a->ceilingz - a->height;
    }
    return a->ceilingz - a->floorz >= a->height;
}

// ---------------------------------------------------------------------------
// Movement

void explodeMissile(Actor* a) {
    if (getenv("TNB_TRACE_MISSILES"))
        logMsg("missile %s explodes at (%.0f,%.0f,%.0f) floor %.0f ceil %.0f mom (%.1f,%.1f,%.1f)\n", a->def->name.c_str(),
               a->x, a->y, a->z, a->floorz, a->ceilingz, a->momx, a->momy, a->momz);
    a->momx = a->momy = a->momz = 0;
    a->flags &= ~MF_MISSILE;
    actorPlaySound(a, a->def->deathsound);
    if (!setActorState(a, a->def->deathState)) return;
    a->tics -= P_Random() & 3;
    if (a->tics < 1) a->tics = 1;
}

static bool missileHitsSky() {
    Line* l = g_tm.ceilingLine;
    return l && l->back && isSkyFlat(l->back->ceilPic) && isSkyFlat(l->front->ceilPic);
}

void xyMovement(Actor* a) {
    a->momx = std::clamp(a->momx, -MAXMOVE, MAXMOVE);
    a->momy = std::clamp(a->momy, -MAXMOVE, MAXMOVE);
    double maxStep = std::max(2.0, std::min(MAXMOVE / 2, a->radius));
    int steps = (int)std::ceil(std::max(std::fabs(a->momx), std::fabs(a->momy)) / maxStep);
    if (steps < 1) steps = 1;
    double sx = a->momx / steps, sy = a->momy / steps;
    for (int i = 0; i < steps; ++i) {
        if (!tryMove(a, a->x + sx, a->y + sy)) {
            if (a->removed) return;
            if (a->player) {
                playerSlideMove(a, sx * (steps - i), sy * (steps - i));
                break;
            }
            if (a->flags & MF_CHARGING) {
                chargeImpact(a, g_tm.blockThing);
                return;
            }
            if (a->flags & MF_MISSILE) {
                Actor* hit = g_tm.blockThing;
                if (hit && (hit->flags & MF_SHOOTABLE)) {
                    bool sameSpecies = a->target && hit->def == a->target->def && !hit->player;
                    if (!sameSpecies) damageActor(hit, a, a->target, (P_Random() % 8 + 1) * a->def->damage);
                } else if (!hit && missileHitsSky()) {
                    removeActor(a);
                    return;
                }
                explodeMissile(a);
                return;
            }
            a->momx = a->momy = 0;
            break;
        }
        if (a->removed) return;
    }
    if (a->flags & (MF_MISSILE | MF_CHARGING)) return;
    if (a->z > a->floorz) return;  // no friction in the air
    if (a->flags & MF_CORPSE) {
        if ((std::fabs(a->momx) > 0.25 || std::fabs(a->momy) > 0.25) && a->floorz != a->sector->floorH) return;
    }
    bool noInput = !a->player || (a->player->cmd.forward == 0 && a->player->cmd.side == 0);
    if (std::fabs(a->momx) < STOPSPEED && std::fabs(a->momy) < STOPSPEED && noInput) {
        a->momx = a->momy = 0;
    } else {
        double fr = (a->sector && (a->sector->special & 0x100)) ? a->sector->friction : FRICTION;  // Boom friction
        a->momx *= fr;
        a->momy *= fr;
    }
}

void zMovement(Actor* a) {
    if (a->player && a->z < a->floorz) {
        Player* p = a->player;
        p->viewheight -= a->floorz - a->z;
        p->deltaviewheight = (VIEWHEIGHT - p->viewheight) / 8;
    }
    a->z += a->momz;
    if ((a->flags & MF_FLOAT) && a->target && !(a->flags & MF_INFLOAT)) {
        double dist = approxDist(a->x - a->target->x, a->y - a->target->y);
        double delta = (a->target->z + a->height / 2) - a->z;
        if (delta < 0 && dist < -(delta * 3)) a->z -= FLOATSPEED;
        else if (delta > 0 && dist < delta * 3) a->z += FLOATSPEED;
    }
    if (a->z <= a->floorz) {
        if ((a->flags & MF_LEAPING) && a->momz < 0) {
            a->z = a->floorz;
            a->momz = 0;
            stopCharge(a);
            return;
        }
        if (a->momz < 0) {
            if (a->player && a->momz < -GRAVITY * 8) {
                a->player->deltaviewheight = a->momz / 8;
                if (a->health > 0) actorPlaySound(a, "DSOOF");
            }
            a->momz = 0;
        }
        a->z = a->floorz;
        if ((a->flags & MF_MISSILE) && !(a->flags & MF_NOCLIP)) {
            explodeMissile(a);
            return;
        }
    } else if (!(a->flags & MF_NOGRAVITY)) {
        if (a->momz == 0) a->momz = -GRAVITY * 2;
        else a->momz -= GRAVITY;
    }
    if (a->z + a->height > a->ceilingz) {
        if (a->momz > 0) a->momz = 0;
        a->z = a->ceilingz - a->height;
        if ((a->flags & MF_MISSILE) && !(a->flags & MF_NOCLIP)) {
            if (isSkyFlat(a->sector->ceilPic)) {
                removeActor(a);
                return;
            }
            explodeMissile(a);
        }
    }
}

// ---------------------------------------------------------------------------
// Damage

void damageActor(Actor* target, Actor* inflictor, Actor* source, int damage) {
    if (!(target->flags & MF_SHOOTABLE) || target->health <= 0) return;
    Player* p = target->player;
    if (p) {
        if (p->god && damage < 1000) return;
        if (g_game.skill == 1) damage >>= 1;
    }
    if (inflictor && !(target->flags & MF_NOCLIP)) {
        double ang = std::atan2(target->y - inflictor->y, target->x - inflictor->x);
        double thrust = damage * 12.5 / std::max(1, target->def->mass);
        if (thrust > 40) thrust = 40;
        target->momx += std::cos(ang) * thrust;
        target->momy += std::sin(ang) * thrust;
    }
    if (p) {
        if (p->armortype) {
            int saved = p->armortype == 1 ? damage / 3 : damage / 2;
            if (p->armorpoints <= saved) {
                saved = p->armorpoints;
                p->armortype = 0;
            }
            p->armorpoints -= saved;
            damage -= saved;
        }
        p->health -= damage;
        if (p->health < 0) p->health = 0;
        p->attacker = source;
        p->damagecount += damage;
        if (p->damagecount > 100) p->damagecount = 100;
    }
    target->health -= damage;
    if (target->health <= 0) {
        killActor(source, target);
        return;
    }
    if (p) {
        if (p->painSoundTics <= 0) {
            actorPlaySound(target, target->def->painsound);
            p->painSoundTics = 12;
        }
    } else if (P_Random() < target->def->painchance && target->def->painState) {
        if (target->flags & MF_CHARGING) {
            target->flags &= ~(MF_CHARGING | MF_LEAPING);
            target->momx = target->momy = 0;
        }
        target->flags |= MF_JUSTHIT;
        if (!setActorState(target, target->def->painState)) return;
    }
    target->reactiontime = 0;
    if (!p && (!target->threshold) && source && source != target && source->health > 0) {
        target->target = source;
        target->threshold = 100;
        if (target->state == target->def->spawnState && target->def->seeState)
            setActorState(target, target->def->seeState);
    }
}

void killActor(Actor* source, Actor* target) {
    target->flags &= ~(MF_SHOOTABLE | MF_FLOAT | MF_CHARGING | MF_LEAPING);
    if (!(target->def->flags & MF_MISSILE)) target->flags &= ~MF_NOGRAVITY;
    target->flags |= MF_CORPSE | MF_DROPOFF;
    target->height /= 4;
    if (target->flags & MF_COUNTKILL) g_player.killcount++;
    if (target->player) {
        target->flags &= ~MF_SOLID;
        target->player->state = PST_DEAD;
        target->player->health = 0;
        dropWeapon(*target->player);
        actorPlaySound(target, target->def->deathsound);
    }
    const ActorDef* d = target->def;
    int st = (target->health < -d->health && d->xdeathState) ? d->xdeathState : d->deathState;
    if (st) {
        if (setActorState(target, st)) {
            target->tics -= P_Random() & 3;
            if (target->tics < 1) target->tics = 1;
        }
    } else if (!target->player) {
        removeActor(target);
    }
    if (d->dropItem) {
        Actor* mo = spawnActor(d->dropItem, target->x, target->y, ONFLOORZ);
        mo->flags |= MF_DROPPED;
    }
}

void touchSpecialThing(Actor* special, Actor* toucher) {
    if (special->removed) return;
    double delta = special->z - toucher->z;
    if (delta > toucher->height || delta < -8) return;
    Player* p = toucher->player;
    if (!p || toucher->health <= 0) return;
    if (!givePickupEffects(*p, special)) return;
    if (special->flags & MF_COUNTITEM) p->itemcount++;
    p->bonuscount += 6;
    if (!special->def->pickupmessage.empty()) playerMessage(*p, special->def->pickupmessage);
    g_sound.startSound(nullptr, special->def->pickupsound);
    removeActor(special);
}

// ---------------------------------------------------------------------------
// Projectiles and effects

static void checkMissileSpawn(Actor* th) {
    th->tics -= P_Random() & 3;
    if (th->tics < 1) th->tics = 1;
    th->x += th->momx / 2;
    th->y += th->momy / 2;
    th->z += th->momz / 2;
    if (!tryMove(th, th->x, th->y)) {
        if (!th->removed) explodeMissile(th);
    }
}

Actor* spawnMissile(Actor* source, Actor* dest, const ActorDef* type, double angleOffset) {
    if (!type || !dest) return nullptr;
    Actor* th = spawnActor(type, source->x, source->y, source->z + source->def->missileHeight);
    if (th->removed) return nullptr;
    actorPlaySound(th, type->seesound);
    th->target = source;
    if (type->flags & MF_SEEKER) th->tracer = dest;
    double an = std::atan2(dest->y - source->y, dest->x - source->x) + angleOffset;
    if (dest->flags & MF_SHADOW) an += (P_Random() - P_Random()) * deg2rad(360.0 / 4096);
    th->angle = an;
    double speed = type->speed > 0 ? type->speed : 10;
    th->momx = std::cos(an) * speed;
    th->momy = std::sin(an) * speed;
    double dist = approxDist(dest->x - source->x, dest->y - source->y) / speed;
    if (dist < 1) dist = 1;
    th->momz = (dest->z + dest->height / 2 - th->z) / dist;
    checkMissileSpawn(th);
    return th->removed ? nullptr : th;
}

// Ballistic projectile (affected by gravity) aimed to come down on dest, kept under the ceiling.
Actor* spawnLobbedMissile(Actor* source, Actor* dest, const ActorDef* type) {
    if (!type || !dest) return nullptr;
    Actor* th = spawnActor(type, source->x, source->y, source->z + source->def->missileHeight);
    if (th->removed) return nullptr;
    actorPlaySound(th, type->seesound);
    th->target = source;
    double dx = dest->x - source->x, dy = dest->y - source->y;
    double dist = std::max(1.0, std::sqrt(dx * dx + dy * dy));
    double an = std::atan2(dy, dx);
    if (dest->flags & MF_SHADOW) an += (P_Random() - P_Random()) * deg2rad(360.0 / 4096);
    double dz = dest->z + 8 - th->z;
    double g = GRAVITY;
    double speed = type->speed > 0 ? type->speed : 12;
    double t = std::max(6.0, dist / speed);
    double vz = (dz + g * t * (t - 1) / 2) / t;
    // Flatten the arc if its apex would hit the ceiling.
    double room = std::min(source->ceilingz, dest->ceilingz) - th->z - th->height - 4;
    // Per-tic integration rises v + (v-g) + ... plus a half step at spawn: about v*(v+2g)/(2g).
    if (!isSkyFlat(source->sector->ceilPic) && vz > 0 && vz * (vz + 2 * g) / (2 * g) > room) {
        double vmax = std::max(0.0, std::sqrt(g * g + 2 * g * std::max(0.0, room)) - g);
        double disc = vmax * vmax - 2 * g * dz;
        if (disc >= 0) {
            t = std::max(2.0, (vmax + std::sqrt(disc)) / g);
            vz = vmax;
        }
    }
    double hs = std::min(dist / t, 40.0);
    th->angle = an;
    th->momx = std::cos(an) * hs;
    th->momy = std::sin(an) * hs;
    th->momz = vz;
    checkMissileSpawn(th);
    return th->removed ? nullptr : th;
}

void spawnPlayerMissile(Actor* source, const ActorDef* type) {
    if (!type) return;
    double an = source->angle;
    AimResult ar = aimLineAttack(source, an, 1024);
    if (!ar.target) {
        an += deg2rad(5.625);
        ar = aimLineAttack(source, an, 1024);
        if (!ar.target) {
            an -= deg2rad(11.25);
            ar = aimLineAttack(source, an, 1024);
        }
        if (!ar.target) {
            an = source->angle;
            ar.slope = 0;
        }
    }
    Actor* th = spawnActor(type, source->x, source->y, source->z + 32);
    if (th->removed) return;
    actorPlaySound(th, type->seesound);
    th->target = source;
    th->angle = an;
    double speed = type->speed > 0 ? type->speed : 20;
    th->momx = std::cos(an) * speed;
    th->momy = std::sin(an) * speed;
    th->momz = speed * ar.slope;
    checkMissileSpawn(th);
}

void spawnPuff(double x, double y, double z) {
    if (!g_defs.puff) return;
    z += (P_Random() - P_Random()) / 64.0;
    Actor* th = spawnActor(g_defs.puff, x, y, z);
    if (th->removed) return;
    th->momz = 1;
    th->tics -= P_Random() & 3;
    if (th->tics < 1) th->tics = 1;
}

void spawnBlood(double x, double y, double z, int damage) {
    if (!g_defs.blood) {
        spawnPuff(x, y, z);
        return;
    }
    z += (P_Random() - P_Random()) / 64.0;
    Actor* th = spawnActor(g_defs.blood, x, y, z);
    if (th->removed) return;
    th->momz = 2;
    th->tics -= P_Random() & 3;
    if (th->tics < 1) th->tics = 1;
    (void)damage;
}
