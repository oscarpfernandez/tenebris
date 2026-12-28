// Line traces through the blockmap: hitscan, autoaim, sight, use, explosions, noise.
#include <algorithm>
#include <cmath>

#include "actor.h"
#include "defs.h"
#include "player.h"
#include "sound.h"
#include "specials.h"

namespace {

struct Intercept {
    double frac;
    Line* line;
    Actor* thing;
};

// Collects lines (via blockmap DDA) and/or things crossed by the segment, sorted by distance.
void collectIntercepts(double x1, double y1, double x2, double y2, bool lines, bool things,
                       std::vector<Intercept>& out) {
    out.clear();
    double dx = x2 - x1, dy = y2 - y1;
    if (lines) {
        ++g_level.validCount;
        double gx1 = (x1 - g_level.bmapOrgX) / 128.0, gy1 = (y1 - g_level.bmapOrgY) / 128.0;
        double gx2 = (x2 - g_level.bmapOrgX) / 128.0, gy2 = (y2 - g_level.bmapOrgY) / 128.0;
        int cx = (int)std::floor(gx1), cy = (int)std::floor(gy1);
        int ex = (int)std::floor(gx2), ey = (int)std::floor(gy2);
        int stepX = gx2 > gx1 ? 1 : -1, stepY = gy2 > gy1 ? 1 : -1;
        double tdx = gx2 != gx1 ? std::fabs(1.0 / (gx2 - gx1)) : 1e30;
        double tdy = gy2 != gy1 ? std::fabs(1.0 / (gy2 - gy1)) : 1e30;
        double tmx = gx2 != gx1 ? (stepX > 0 ? (cx + 1 - gx1) : (gx1 - cx)) * tdx : 1e30;
        double tmy = gy2 != gy1 ? (stepY > 0 ? (cy + 1 - gy1) : (gy1 - cy)) * tdy : 1e30;
        int n = std::abs(ex - cx) + std::abs(ey - cy) + 1;
        auto visit = [&](Line* l) {
            double ex_ = l->dx, ey_ = l->dy;
            double den = dx * ey_ - dy * ex_;
            if (std::fabs(den) < 1e-9) return true;
            double ax = l->v1->x - x1, ay = l->v1->y - y1;
            double t = (ax * ey_ - ay * ex_) / den;
            double u = (ax * dy - ay * dx) / den;
            if (t >= 0 && t <= 1 && u >= 0 && u <= 1) out.push_back({t, l, nullptr});
            return true;
        };
        for (int i = 0; i < n && i < 4096; ++i) {
            g_level.blockLines_(cx, cy, visit);
            if (tmx < tmy) { tmx += tdx; cx += stepX; }
            else { tmy += tdy; cy += stepY; }
        }
    }
    if (things) {
        double len2 = dx * dx + dy * dy;
        if (len2 > 0) {
            double len = std::sqrt(len2);
            for (Actor* a : g_actors) {
                if (a->removed) continue;
                double wx = a->x - x1, wy = a->y - y1;
                double proj = (wx * dx + wy * dy) / len2;
                if (proj <= 0) continue;
                double px = wx - proj * dx, py = wy - proj * dy;
                double d2 = px * px + py * py;
                double r = a->radius;
                if (d2 > r * r) continue;
                double t = proj - std::sqrt(r * r - d2) / len;
                if (t < 0) t = 0;
                if (t <= 1) out.push_back({t, nullptr, a});
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Intercept& a, const Intercept& b) { return a.frac < b.frac; });
}

std::vector<Intercept> s_ints;

}  // namespace

AimResult aimLineAttack(Actor* t1, double angle, double distance) {
    double x2 = t1->x + std::cos(angle) * distance, y2 = t1->y + std::sin(angle) * distance;
    double shootz = t1->z + t1->height / 2 + 8;
    double topslope = 100.0 / 160, bottomslope = -100.0 / 160;
    AimResult res{nullptr, 0};
    std::vector<Intercept> ints;
    collectIntercepts(t1->x, t1->y, x2, y2, true, true, ints);
    for (const Intercept& in : ints) {
        double dist = in.frac * distance;
        if (in.line) {
            Line* l = in.line;
            if (!l->back) return res;
            Opening o = lineOpening(l);
            if (o.bottom >= o.top) return res;
            if (dist < 1) continue;
            if (l->front->floorH != l->back->floorH) bottomslope = std::max(bottomslope, (o.bottom - shootz) / dist);
            if (l->front->ceilH != l->back->ceilH) topslope = std::min(topslope, (o.top - shootz) / dist);
            if (topslope <= bottomslope) return res;
            continue;
        }
        Actor* th = in.thing;
        if (th == t1 || !(th->flags & MF_SHOOTABLE)) continue;
        if (dist < 1) dist = 1;
        double thingtop = (th->z + th->height - shootz) / dist;
        if (thingtop < bottomslope) continue;
        double thingbottom = (th->z - shootz) / dist;
        if (thingbottom > topslope) continue;
        thingtop = std::min(thingtop, topslope);
        thingbottom = std::max(thingbottom, bottomslope);
        res.target = th;
        res.slope = (thingtop + thingbottom) / 2;
        return res;
    }
    return res;
}

void lineAttack(Actor* t1, double angle, double distance, double slope, int damage) {
    double cx = std::cos(angle), cy = std::sin(angle);
    double x2 = t1->x + cx * distance, y2 = t1->y + cy * distance;
    double shootz = t1->z + t1->height / 2 + 8;
    std::vector<Intercept> ints;
    collectIntercepts(t1->x, t1->y, x2, y2, true, true, ints);
    for (const Intercept& in : ints) {
        double dist = in.frac * distance;
        if (in.line) {
            Line* l = in.line;
            if (l->special) shootSpecialLine(t1, l);
            bool hit = !l->back;
            double z = shootz + slope * dist;
            if (!hit) {
                Opening o = lineOpening(l);
                if (z < o.bottom || z > o.top) hit = true;
            }
            if (!hit) continue;
            // Back off slightly from the wall.
            double d = std::max(0.0, dist - 4);
            z = shootz + slope * d;
            Sector* s = l->front;
            if (l->back && pointOnLineSide(t1->x, t1->y, l)) s = l->back;
            if (isSkyFlat(s->ceilPic) && z > s->ceilH) return;
            if (l->back && isSkyFlat(l->back->ceilPic) && isSkyFlat(l->front->ceilPic) &&
                z > std::min(l->front->ceilH, l->back->ceilH))
                return;
            spawnPuff(t1->x + cx * d, t1->y + cy * d, z);
            return;
        }
        Actor* th = in.thing;
        if (th == t1 || !(th->flags & MF_SHOOTABLE)) continue;
        double z = shootz + slope * dist;
        if (z > th->z + th->height || z < th->z) continue;
        double d = std::max(0.0, dist - 10);
        double hx = t1->x + cx * d, hy = t1->y + cy * d;
        if (th->flags & MF_NOBLOOD) spawnPuff(hx, hy, z);
        else spawnBlood(hx, hy, z, damage);
        if (damage) damageActor(th, t1, t1, damage);
        return;
    }
}

bool checkSight(Actor* t1, Actor* t2) {
    if (!t1->sector || !t2->sector) return false;
    if (g_level.rejectBlocks(t1->sector, t2->sector)) return false;
    double sightz = t1->z + t1->height - t1->height / 4;
    double dx = t2->x - t1->x, dy = t2->y - t1->y;
    double total = std::sqrt(dx * dx + dy * dy);
    if (total < 1) return true;
    double topslope = (t2->z + t2->height - sightz) / total;
    double bottomslope = (t2->z - sightz) / total;
    std::vector<Intercept> ints;
    collectIntercepts(t1->x, t1->y, t2->x, t2->y, true, false, ints);
    for (const Intercept& in : ints) {
        Line* l = in.line;
        if (!l->back) return false;
        Opening o = lineOpening(l);
        if (o.bottom >= o.top) return false;
        double dist = in.frac * total;
        if (dist < 1) continue;
        if (l->front->floorH != l->back->floorH) bottomslope = std::max(bottomslope, (o.bottom - sightz) / dist);
        if (l->front->ceilH != l->back->ceilH) topslope = std::min(topslope, (o.top - sightz) / dist);
        if (topslope <= bottomslope) return false;
    }
    return true;
}

void useLines(Player* p) {
    Actor* mo = p->mo;
    double x2 = mo->x + std::cos(mo->angle) * USERANGE, y2 = mo->y + std::sin(mo->angle) * USERANGE;
    std::vector<Intercept> ints;
    collectIntercepts(mo->x, mo->y, x2, y2, true, false, ints);
    for (const Intercept& in : ints) {
        Line* l = in.line;
        if (!l->special) {
            Opening o = lineOpening(l);
            if (o.range <= 0) {
                actorPlaySound(mo, "DSNOWAY");
                return;
            }
            continue;
        }
        int side = pointOnLineSide(mo->x, mo->y, l);
        useSpecialLine(mo, l, side);
        if (l->flags & 512) continue;  // Boom PASSUSE: the use goes through to lines behind
        return;
    }
}

void radiusAttack(Actor* spot, Actor* source, int damage, double radius) {
    if (radius <= 0) radius = damage;
    std::vector<Actor*> list = g_actors;
    for (Actor* th : list) {
        if (th->removed || !(th->flags & MF_SHOOTABLE) || (th->flags & MF_NORADIUSDMG)) continue;
        double dx = std::fabs(th->x - spot->x), dy = std::fabs(th->y - spot->y);
        double dist = std::max(dx, dy) - th->radius;
        if (dist < 0) dist = 0;
        if (dist >= radius) continue;
        if (!checkSight(th, spot)) continue;
        int dmg = (int)(damage * (1.0 - dist / radius));
        if (dmg > 0) damageActor(th, spot, source, dmg);
    }
}

static void recursiveSound(Sector* sec, int soundblocks, Actor* target) {
    if (sec->validCount == g_level.validCount && sec->soundTraversed <= soundblocks + 1) return;
    sec->validCount = g_level.validCount;
    sec->soundTraversed = soundblocks + 1;
    sec->soundTarget = target;
    for (Line* l : sec->lines) {
        if (!l->back) continue;
        Opening o = lineOpening(l);
        if (o.range <= 0) continue;
        Sector* other = l->front == sec ? l->back : l->front;
        if (l->flags & ML_SOUNDBLOCK) {
            if (!soundblocks) recursiveSound(other, 1, target);
        } else {
            recursiveSound(other, soundblocks, target);
        }
    }
}

void noiseAlert(Actor* target, Actor* emitter) {
    ++g_level.validCount;
    recursiveSound(emitter->sector, 0, target);
}

// Ground-pound: damages and knocks upward everything around the source (not the source).
void shockwave(Actor* src, int damage, double radius) {
    if (radius <= 0) radius = 128;
    std::vector<Actor*> list = g_actors;
    for (Actor* th : list) {
        if (th == src || th->removed || !(th->flags & MF_SHOOTABLE)) continue;
        double dist = std::max(std::fabs(th->x - src->x), std::fabs(th->y - src->y)) - th->radius;
        if (dist < 0) dist = 0;
        if (dist >= radius || !checkSight(th, src)) continue;
        double f = 1.0 - dist / radius;
        if (th->z <= th->floorz + 1) th->momz += 9 * f;
        int dmg = (int)(damage * f);
        if (dmg > 0) damageActor(th, src, src, dmg);
    }
}
