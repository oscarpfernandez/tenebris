// The player: input commands, movement, view, inventory and weapons.
#pragma once
#include <string>
#include <vector>

struct Actor;
struct Line;

enum { KEY_BLUE, KEY_YELLOW, KEY_RED, NUMKEYS };
enum PlayerState { PST_LIVE, PST_DEAD, PST_REBORN };
enum { PS_WEAPON, PS_FLASH, NUMPSPRITES };

constexpr double WEAPONTOP = 32.0;
constexpr double WEAPONBOTTOM = 128.0;

struct TicCmd {
    double forward = 0;  // thrust units (Doom-style: 25 walk / 50 run)
    double side = 0;
    double turn = 0;  // radians this tic (positive = left)
    bool attack = false;
    bool use = false;
    int weaponSlot = 0;   // 1-9 = select slot
    int weaponCycle = 0;  // -1 / +1
};

struct PSprite {
    int state = 0;
    int tics = 0;
    double sx = 1, sy = WEAPONTOP;
};

struct Player {
    Actor* mo = nullptr;
    PlayerState state = PST_LIVE;
    TicCmd cmd;
    double viewz = 0, prevViewz = 0, viewheight = 41, deltaviewheight = 0, bob = 0;
    int health = 100, armorpoints = 0, armortype = 0;
    std::vector<int> ammo, maxammo;
    std::vector<bool> weaponOwned;
    bool backpack = false;
    int readyWeapon = -1, pendingWeapon = -1;
    bool keys[NUMKEYS] = {};
    bool attackDown = false, useDown = false;
    int refire = 0;
    int damagecount = 0, bonuscount = 0;
    Actor* attacker = nullptr;
    int killcount = 0, itemcount = 0, secretcount = 0;
    PSprite psp[NUMPSPRITES];
    int extralight = 0;
    int fixedcolormap = -1;
    std::string message;
    int messageTics = 0;
    int painSoundTics = 0;
    bool god = false;
};

extern Player g_player;

void playerResetInventory(Player& p);   // fresh start (new game / death)
void playerSpawn(Player& p, double x, double y, double angle);
void playerThink(Player& p);
void playerMessage(Player& p, const std::string& msg);
bool givePickupEffects(Player& p, Actor* special);
void setPsprite(Player& p, int pos, int state);
void bringUpWeapon(Player& p);
void dropWeapon(Player& p);
void callWeaponAction(Player& p, int pos, int state);
int playerPaletteIndex(const Player& p);
