#include "player.h"

#include <algorithm>
#include <cmath>

#include "actor.h"
#include "defs.h"
#include "game.h"
#include "sound.h"
#include "specials.h"

Player g_player;

static constexpr double LOWERSPEED = 6, RAISESPEED = 6;

void playerMessage(Player& p, const std::string& msg) {
    p.message = msg;
    p.messageTics = 4 * TICRATE;
}

void playerResetInventory(Player& p) {
    p.health = g_defs.player.health;
    p.armorpoints = p.armortype = 0;
    p.ammo.assign(g_defs.ammo.size(), 0);
    p.maxammo.assign(g_defs.ammo.size(), 0);
    for (size_t i = 0; i < g_defs.ammo.size(); ++i) p.maxammo[i] = g_defs.ammo[i].max;
    p.weaponOwned.assign(g_defs.weapons.size(), false);
    p.backpack = false;
    for (int k = 0; k < NUMKEYS; ++k) p.keys[k] = false;
    int best = -1;
    for (auto& w : g_defs.player.startWeapons) {
        int wi = g_defs.weaponNum(w);
        if (wi < 0) continue;
        p.weaponOwned[wi] = true;
        if (best < 0 || g_defs.weapons[wi]->priority > g_defs.weapons[best]->priority) best = wi;
    }
    for (auto& a : g_defs.player.startAmmo) {
        int ai = g_defs.ammoNum(a.first);
        if (ai >= 0) p.ammo[ai] = std::min(a.second, p.maxammo[ai]);
    }
    p.readyWeapon = best;
    p.pendingWeapon = best;
}

void playerSpawn(Player& p, double x, double y, double angle) {
    Actor* mo = spawnActor(g_defs.playerActor, x, y, ONFLOORZ);
    mo->angle = angle;
    mo->player = &p;
    mo->health = p.health;
    p.mo = mo;
    p.state = PST_LIVE;
    p.refire = 0;
    p.message.clear();
    p.messageTics = 0;
    p.damagecount = p.bonuscount = 0;
    p.extralight = 0;
    p.fixedcolormap = -1;
    p.viewheight = VIEWHEIGHT;
    p.deltaviewheight = 0;
    p.viewz = mo->z + VIEWHEIGHT;
    p.prevViewz = p.viewz;
    p.attacker = nullptr;
    p.attackDown = true;  // don't fire immediately on spawn
    p.useDown = true;
    p.killcount = p.itemcount = p.secretcount = 0;
    for (auto& ps : p.psp) ps = PSprite();
    p.pendingWeapon = p.readyWeapon;
    bringUpWeapon(p);
}

// ---------------------------------------------------------------------------
// Weapons

static const WeaponDef* weaponDef(int i) {
    return (i >= 0 && i < (int)g_defs.weapons.size()) ? g_defs.weapons[i].get() : nullptr;
}

void setPsprite(Player& p, int pos, int st) {
    PSprite& psp = p.psp[pos];
    int guard = 0;
    do {
        if (st <= 0 || st >= (int)g_states.size()) {
            psp.state = 0;
            return;
        }
        const State& s = g_states[st];
        psp.state = st;
        psp.tics = s.tics;
        if (s.action != A_NONE) {
            callWeaponAction(p, pos, st);
            if (psp.state != st) return;  // action switched state
        }
        st = s.next;
    } while (psp.tics == 0 && ++guard < 100);
}

void bringUpWeapon(Player& p) {
    if (p.pendingWeapon < 0) p.pendingWeapon = p.readyWeapon;
    const WeaponDef* w = weaponDef(p.pendingWeapon);
    p.readyWeapon = p.pendingWeapon;
    p.pendingWeapon = -1;
    p.psp[PS_WEAPON].sy = WEAPONBOTTOM;
    p.psp[PS_FLASH].state = 0;
    if (w) setPsprite(p, PS_WEAPON, w->selectState);
    else p.psp[PS_WEAPON].state = 0;
}

void dropWeapon(Player& p) {
    const WeaponDef* w = weaponDef(p.readyWeapon);
    if (w) setPsprite(p, PS_WEAPON, w->deselectState);
}

static bool hasAmmoFor(const Player& p, int wi) {
    const WeaponDef* w = weaponDef(wi);
    if (!w) return false;
    if (w->ammoType < 0) return true;
    return p.ammo[w->ammoType] >= w->ammoUse;
}

static bool checkAmmo(Player& p) {
    if (hasAmmoFor(p, p.readyWeapon)) return true;
    // Out of ammo: pick the best weapon that can fire.
    int best = -1;
    for (int i = 0; i < (int)g_defs.weapons.size(); ++i) {
        if (!p.weaponOwned[i] || !hasAmmoFor(p, i)) continue;
        if (best < 0 || g_defs.weapons[i]->priority > g_defs.weapons[best]->priority) best = i;
    }
    if (best >= 0 && best != p.readyWeapon) {
        p.pendingWeapon = best;
        const WeaponDef* w = weaponDef(p.readyWeapon);
        if (w) setPsprite(p, PS_WEAPON, w->deselectState);
    }
    return false;
}

static void useAmmo(Player& p, const WeaponDef* w) {
    if (w->ammoType >= 0) p.ammo[w->ammoType] = std::max(0, p.ammo[w->ammoType] - w->ammoUse);
}

static void fireWeapon(Player& p) {
    if (!checkAmmo(p)) return;
    const WeaponDef* w = weaponDef(p.readyWeapon);
    if (!w) return;
    setPsprite(p, PS_WEAPON, w->fireState);
    noiseAlert(p.mo, p.mo);
}

static void startFlash(Player& p, const WeaponDef* w) {
    if (w->flashState) setPsprite(p, PS_FLASH, w->flashState);
}

static double bulletSlope(Player& p) {
    Actor* mo = p.mo;
    AimResult ar = aimLineAttack(mo, mo->angle, 1024);
    if (!ar.target) {
        ar = aimLineAttack(mo, mo->angle + deg2rad(5.625), 1024);
        if (!ar.target) ar = aimLineAttack(mo, mo->angle - deg2rad(5.625), 1024);
    }
    return ar.target ? ar.slope : 0;
}

void callWeaponAction(Player& p, int pos, int st) {
    const State& s = g_states[st];
    const WeaponDef* w = weaponDef(p.readyWeapon);
    PSprite& psp = p.psp[pos];
    Actor* mo = p.mo;
    switch (s.action) {
        case A_WEAPONREADY: {
            if (p.pendingWeapon >= 0 || p.health <= 0) {
                if (w) setPsprite(p, PS_WEAPON, w->deselectState);
                return;
            }
            if (p.cmd.attack) {
                if (!p.attackDown || !w || !w->noAutofire) {
                    p.attackDown = true;
                    fireWeapon(p);
                    return;
                }
            } else {
                p.attackDown = false;
            }
            double angle = (128.0 * g_game.leveltime / 8192.0) * TWO_PI;  // bob cycle
            psp.sx = 1 + p.bob * std::cos(angle);
            psp.sy = WEAPONTOP + p.bob * std::fabs(std::sin(angle));
            break;
        }
        case A_RAISE:
            psp.sy -= RAISESPEED;
            if (psp.sy > WEAPONTOP) return;
            psp.sy = WEAPONTOP;
            if (w) setPsprite(p, PS_WEAPON, w->readyState);
            break;
        case A_LOWER:
            psp.sy += LOWERSPEED;
            if (psp.sy < WEAPONBOTTOM) return;
            if (p.state == PST_DEAD) {
                psp.sy = WEAPONBOTTOM;
                return;
            }
            if (p.health <= 0) {
                setPsprite(p, PS_WEAPON, 0);
                return;
            }
            p.readyWeapon = p.pendingWeapon >= 0 ? p.pendingWeapon : p.readyWeapon;
            bringUpWeapon(p);
            break;
        case A_REFIRE:
            if (p.cmd.attack && p.pendingWeapon < 0 && p.health > 0) {
                p.refire++;
                fireWeapon(p);
            } else {
                p.refire = 0;
                checkAmmo(p);
            }
            break;
        case A_GUNFLASH:
            if (w) startFlash(p, w);
            break;
        case A_LIGHT0: p.extralight = 0; break;
        case A_LIGHT1: p.extralight = 1; break;
        case A_LIGHT2: p.extralight = 2; break;
        // Weapon sounds are heard at the player; a separate channel keeps the shot's tail playing.
        case A_PLAYSOUND: g_sound.startSound(nullptr, s.sarg); break;
        case A_FIREBULLETS: {
            if (!w) break;
            useAmmo(p, w);
            startFlash(p, w);
            actorPlaySound(mo, w->attacksound);
            double slope = bulletSlope(p);
            int count = std::max(1, w->hsCount);
            bool accurate = count == 1 && p.refire == 0;
            for (int i = 0; i < count; ++i) {
                double an = mo->angle;
                if (!accurate) an += (P_Random() - P_Random()) / 255.0 * deg2rad(w->hsSpread);
                lineAttack(mo, an, MISSILERANGE, slope, randRange(w->hsMin, w->hsMax));
            }
            break;
        }
        case A_FIREMISSILE:
            if (!w) break;
            useAmmo(p, w);
            startFlash(p, w);
            actorPlaySound(mo, w->attacksound);
            spawnPlayerMissile(mo, w->missileType);
            break;
        case A_MELEE: {
            if (!w) break;
            useAmmo(p, w);
            double range = w->meleeRange > 0 ? w->meleeRange : 64;
            double an = mo->angle + (P_Random() - P_Random()) * deg2rad(360.0 / 65536 * 64);
            AimResult ar = aimLineAttack(mo, an, range + 1);
            int dmg = randRange(w->meleeMin, w->meleeMax);
            lineAttack(mo, an, range + 1, ar.slope, dmg);
            if (ar.target) {
                actorPlaySound(mo, w->attacksound.empty() ? "DSPUNCH" : w->attacksound);
                mo->angle = std::atan2(ar.target->y - mo->y, ar.target->x - mo->x);
            }
            break;
        }
        default:
            break;
    }
}

static void movePsprites(Player& p) {
    for (int i = 0; i < NUMPSPRITES; ++i) {
        PSprite& psp = p.psp[i];
        if (!psp.state) continue;
        if (psp.tics != -1 && --psp.tics <= 0) setPsprite(p, i, g_states[psp.state].next);
    }
    p.psp[PS_FLASH].sx = p.psp[PS_WEAPON].sx;
    p.psp[PS_FLASH].sy = p.psp[PS_WEAPON].sy;
}

// ---------------------------------------------------------------------------
// Pickups

bool givePickupEffects(Player& p, Actor* special) {
    bool any = false;
    bool dropped = (special->flags & MF_DROPPED) != 0;
    for (const Pickup& pk : special->def->pickups) {
        switch (pk.kind) {
            case Pickup::HEALTH:
                if (p.health < pk.max) {
                    p.health = std::min(p.health + pk.amount, pk.max);
                    p.mo->health = p.health;
                    any = true;
                }
                break;
            case Pickup::ARMOR:
                if (p.armorpoints < pk.max) {
                    p.armorpoints = std::min(p.armorpoints + pk.amount, pk.max);
                    if (pk.cls > 0) p.armortype = pk.cls;
                    else if (!p.armortype) p.armortype = 1;
                    any = true;
                }
                break;
            case Pickup::AMMO: {
                if (pk.ammoType < 0) break;
                int& a = p.ammo[pk.ammoType];
                if (a >= p.maxammo[pk.ammoType]) break;
                int amount = pk.amount;
                if (dropped) amount = std::max(1, amount / 2);
                if (g_game.skill == 1 || g_game.skill == 5) amount *= 2;
                bool wasEmpty = a == 0;
                a = std::min(a + amount, p.maxammo[pk.ammoType]);
                any = true;
                // switch to a better weapon that uses this ammo if the current one is weak
                if (wasEmpty) {
                    const WeaponDef* cur = weaponDef(p.readyWeapon);
                    for (int i = 0; i < (int)g_defs.weapons.size(); ++i) {
                        const WeaponDef* w = g_defs.weapons[i].get();
                        if (p.weaponOwned[i] && w->ammoType == pk.ammoType && cur && cur->ammoType < 0 &&
                            w->priority > cur->priority) {
                            p.pendingWeapon = i;
                            break;
                        }
                    }
                }
                break;
            }
            case Pickup::WEAPON: {
                if (pk.weapon < 0) break;
                const WeaponDef* w = g_defs.weapons[pk.weapon].get();
                bool gaveAmmo = false;
                if (w->ammoType >= 0 && w->ammoGive > 0) {
                    int& a = p.ammo[w->ammoType];
                    if (a < p.maxammo[w->ammoType]) {
                        a = std::min(a + (dropped ? w->ammoGive / 2 : w->ammoGive), p.maxammo[w->ammoType]);
                        gaveAmmo = true;
                    }
                }
                bool newWeapon = !p.weaponOwned[pk.weapon];
                if (newWeapon) {
                    p.weaponOwned[pk.weapon] = true;
                    p.pendingWeapon = pk.weapon;
                }
                if (newWeapon || gaveAmmo) {
                    any = true;
                    if (newWeapon) g_sound.startSound(nullptr, "DSWPNUP");
                }
                break;
            }
            case Pickup::KEY:
                if (pk.key >= 0 && !p.keys[pk.key]) {
                    p.keys[pk.key] = true;
                    any = true;
                    g_game.checkpointPending = g_game.autosave;  // keycards are checkpoints
                }
                break;
            case Pickup::BACKPACK:
                if (!p.backpack) {
                    for (auto& m : p.maxammo) m *= 2;
                    p.backpack = true;
                }
                any = true;
                break;
        }
    }
    return any;
}

// ---------------------------------------------------------------------------
// Movement and view

static void calcHeight(Player& p, bool onground) {
    Actor* mo = p.mo;
    p.bob = (mo->momx * mo->momx + mo->momy * mo->momy) / 4;
    if (p.bob > 16) p.bob = 16;
    if (!onground) {
        p.viewz = std::min(mo->z + VIEWHEIGHT, mo->ceilingz - 4);
        return;
    }
    double angle = TWO_PI * (g_game.leveltime % 20) / 20.0;
    double bob = p.bob / 2 * std::sin(angle);
    if (p.state == PST_LIVE) {
        p.viewheight += p.deltaviewheight;
        if (p.viewheight > VIEWHEIGHT) {
            p.viewheight = VIEWHEIGHT;
            p.deltaviewheight = 0;
        }
        if (p.viewheight < VIEWHEIGHT / 2) {
            p.viewheight = VIEWHEIGHT / 2;
            if (p.deltaviewheight <= 0) p.deltaviewheight = 1.0 / 65536;
        }
        if (p.deltaviewheight != 0) {
            p.deltaviewheight += 0.25;
            if (p.deltaviewheight == 0) p.deltaviewheight = 1.0 / 65536;
        }
    }
    p.viewz = mo->z + p.viewheight + bob;
    if (p.viewz > mo->ceilingz - 4) p.viewz = mo->ceilingz - 4;
}

static void thrust(Actor* mo, double angle, double move) {
    mo->momx += move * std::cos(angle);
    mo->momy += move * std::sin(angle);
}

static void deathThink(Player& p) {
    movePsprites(p);
    if (p.viewheight > 6) p.viewheight -= 1;
    if (p.viewheight < 6) p.viewheight = 6;
    p.deltaviewheight = 0;
    bool onground = p.mo->z <= p.mo->floorz;
    calcHeight(p, onground);
    if (p.attacker && p.attacker != p.mo && !p.attacker->removed) {
        double ang = std::atan2(p.attacker->y - p.mo->y, p.attacker->x - p.mo->x);
        double delta = angleDiff(ang, p.mo->angle);
        if (std::fabs(delta) < deg2rad(5)) {
            p.mo->angle = ang;
            if (p.damagecount) p.damagecount--;
        } else {
            p.mo->angle += delta > 0 ? deg2rad(5) : -deg2rad(5);
        }
    } else if (p.damagecount) {
        p.damagecount--;
    }
    if (p.cmd.use && !p.useDown) p.state = PST_REBORN;
    p.useDown = p.cmd.use;
}

void playerThink(Player& p) {
    Actor* mo = p.mo;
    if (!mo) return;
    p.prevViewz = p.viewz;
    if (p.messageTics > 0 && --p.messageTics == 0) p.message.clear();
    if (p.painSoundTics > 0) p.painSoundTics--;
    if (p.state == PST_DEAD) {
        deathThink(p);
        return;
    }
    // movement
    bool onground = mo->z <= mo->floorz;
    if (mo->reactiontime) {
        mo->reactiontime--;
    } else {
        mo->angle = normAngle(mo->angle + p.cmd.turn);
        if (onground) {
            double mf = (mo->sector && (mo->sector->special & 0x100)) ? mo->sector->moveFactor : 1.0;  // ice / mud
            if (p.cmd.forward) thrust(mo, mo->angle, p.cmd.forward * 2048.0 / 65536.0 * mf);
            if (p.cmd.side) thrust(mo, mo->angle - PI / 2, p.cmd.side * 2048.0 / 65536.0 * mf);
        }
    }
    calcHeight(p, onground);
    if (mo->sector && mo->sector->special) playerInSpecialSector(p);
    if (p.state != PST_LIVE) return;

    // weapon change
    if (p.cmd.weaponSlot > 0 || p.cmd.weaponCycle) {
        std::vector<int> order;
        for (int i = 0; i < (int)g_defs.weapons.size(); ++i) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [](int a, int b) {
            const WeaponDef* wa = g_defs.weapons[a].get();
            const WeaponDef* wb = g_defs.weapons[b].get();
            return wa->slot != wb->slot ? wa->slot < wb->slot : wa->priority < wb->priority;
        });
        int cur = p.pendingWeapon >= 0 ? p.pendingWeapon : p.readyWeapon;
        int pos = (int)(std::find(order.begin(), order.end(), cur) - order.begin());
        int n = (int)order.size();
        int chosen = -1;
        if (p.cmd.weaponSlot > 0) {
            for (int k = 1; k <= n && n > 0; ++k) {
                int wi = order[(pos + k) % n];
                if (p.weaponOwned[wi] && g_defs.weapons[wi]->slot == p.cmd.weaponSlot) { chosen = wi; break; }
            }
        } else if (n > 0) {
            for (int k = 1; k < n; ++k) {
                int wi = order[((pos + p.cmd.weaponCycle * k) % n + n) % n];
                if (p.weaponOwned[wi] && hasAmmoFor(p, wi)) { chosen = wi; break; }
            }
        }
        if (chosen >= 0 && chosen != p.readyWeapon) p.pendingWeapon = chosen;
    }

    // use
    if (p.cmd.use) {
        if (!p.useDown) {
            useLines(&p);
            p.useDown = true;
        }
    } else {
        p.useDown = false;
    }

    movePsprites(p);
    if (p.damagecount) p.damagecount--;
    if (p.bonuscount) p.bonuscount--;
}

int playerPaletteIndex(const Player& p) {
    int cnt = p.damagecount;
    if (cnt) {
        int pal = (cnt + 7) >> 3;
        if (pal >= 8) pal = 7;
        return 1 + pal;
    }
    if (p.bonuscount) {
        int pal = (p.bonuscount + 7) >> 3;
        if (pal >= 4) pal = 3;
        return 9 + pal;
    }
    return 0;
}
