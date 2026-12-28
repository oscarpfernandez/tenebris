// Actors (map objects), their data-driven definitions (THINGDEF) and physics.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "level.h"

struct Player;

enum ActorFlags : uint32_t {
    MF_SOLID = 1u << 0,
    MF_SHOOTABLE = 1u << 1,
    MF_NOGRAVITY = 1u << 2,
    MF_FLOAT = 1u << 3,
    MF_MISSILE = 1u << 4,
    MF_COUNTKILL = 1u << 5,
    MF_COUNTITEM = 1u << 6,
    MF_ISMONSTER = 1u << 7,
    MF_NOBLOOD = 1u << 8,
    MF_SHADOW = 1u << 9,
    MF_SPAWNCEILING = 1u << 10,
    MF_DROPOFF = 1u << 11,
    MF_NORADIUSDMG = 1u << 12,
    MF_NOCLIP = 1u << 13,
    MF_SPECIAL = 1u << 14,  // pickup item
    MF_PICKUP = 1u << 15,   // can pick items up (player)
    MF_CORPSE = 1u << 16,
    MF_DROPPED = 1u << 17,
    MF_JUSTHIT = 1u << 18,
    MF_JUSTATTACKED = 1u << 19,
    MF_INFLOAT = 1u << 20,
    MF_AMBUSH = 1u << 21,
    MF_TELEPORT = 1u << 22,
    MF_CHARGING = 1u << 23,  // in a Charge / Leap
    MF_LEAPING = 1u << 24,
    MF_TRANSLUCENT = 1u << 25,  // drawn 50% see-through
    MF_SEEKER = 1u << 26,       // projectile homes on its tracer
};

enum ActionId {
    A_NONE,
    A_LOOK, A_CHASE, A_FACETARGET, A_SHOOT, A_MELEE, A_MISSILE, A_COMBOATTACK, A_PAIN,
    A_SCREAM, A_XSCREAM, A_FALL, A_EXPLODE, A_PLAYSOUND, A_ACTIVESOUND,
    A_WEAPONREADY, A_RAISE, A_LOWER, A_FIREBULLETS, A_FIREMISSILE, A_REFIRE, A_GUNFLASH,
    A_LIGHT0, A_LIGHT1, A_LIGHT2,
    A_CHARGE, A_LEAP, A_LOB, A_MISSILESPREAD, A_KEEPFIRING,
    A_BLINK, A_SPAWNCHILD, A_SHOCKWAVE,
};

struct State {
    std::string spriteName;
    int sprite = -1;  // index into g_gfx.sprites, -1 = invisible
    int frame = 0;
    bool bright = false;
    int tics = -1;
    ActionId action = A_NONE;
    double args[2] = {0, 0};
    int nargs = 0;
    std::string sarg;
    int next = 0;  // 0 = null state (remove)
};
extern std::vector<State> g_states;  // index 0 is the null state

struct Pickup {
    enum Kind { HEALTH, ARMOR, AMMO, WEAPON, KEY, BACKPACK } kind = HEALTH;
    int amount = 0, max = 0, cls = 0;
    int ammoType = -1;
    std::string name;  // weapon / ammo name
    int weapon = -1;
    int key = -1;
};

struct ActorDef {
    std::string name;
    int doomednum = -1;
    double radius = 20, height = 16;
    int health = 1000;
    double speed = 0;
    int painchance = 0, reactiontime = 8, mass = 100, damage = 0;
    uint32_t flags = 0;
    std::string seesound, attacksound, painsound, deathsound, xdeathsound, activesound;
    std::string pickupsound = "DSITEMUP", pickupmessage;
    int meleeMin = 0, meleeMax = 0;
    double meleeRange = 64;
    int hsMin = 0, hsMax = 0, hsCount = 0;
    double hsSpread = 0;
    std::string missileName, dropName;
    const ActorDef* missileType = nullptr;
    const ActorDef* dropItem = nullptr;
    double missileHeight = 32;
    double seekTurn = 8;  // SEEKER projectiles: max turn per tic (degrees)
    int explodeDamage = 128;
    double explodeRadius = 128;
    std::vector<Pickup> pickups;
    std::map<std::string, int> labels;
    int spawnState = 0, seeState = 0, meleeState = 0, missileState = 0, painState = 0, deathState = 0,
        xdeathState = 0, crushState = 0;
};

struct WeaponDef {
    std::string name;
    int slot = 1, priority = 0;
    int ammoType = -1, ammoUse = 1, ammoGive = 0;
    std::string ammoName;
    int hsMin = 0, hsMax = 0, hsCount = 0;
    double hsSpread = 0;
    std::string missileName;
    const ActorDef* missileType = nullptr;
    int meleeMin = 0, meleeMax = 0;
    double meleeRange = 64;
    std::string attacksound;
    bool noAutofire = false;
    std::map<std::string, int> labels;
    int readyState = 0, selectState = 0, deselectState = 0, fireState = 0, flashState = 0;
};

struct AmmoType {
    std::string name;
    int max = 0;
};

struct PlayerDef {
    int health = 100;
    std::vector<std::string> startWeapons;
    std::vector<std::pair<std::string, int>> startAmmo;
    std::string painsound = "DSPLPAIN", deathsound = "DSPLDETH";
};

class ThingDefs {
public:
    bool parse(const std::string& text, const std::string& source, std::string& err);
    void finalize();  // resolve cross references and sprite names
    const ActorDef* find(const std::string& name) const;
    const ActorDef* byDoomednum(int n) const;
    int weaponNum(const std::string& name) const;
    int ammoNum(const std::string& name) const;

    std::vector<std::unique_ptr<ActorDef>> actors;
    std::vector<std::unique_ptr<WeaponDef>> weapons;
    std::vector<AmmoType> ammo;
    PlayerDef player;
    ActorDef* playerActor = nullptr;    // built-in
    ActorDef* teleportDest = nullptr;   // built-in, doomednum 14
    const ActorDef* puff = nullptr;
    const ActorDef* blood = nullptr;
    const ActorDef* teleportFog = nullptr;

    std::vector<std::pair<int, std::string>> numberMap;  // top-level "doomednum N Actor|none"

private:
    std::map<std::string, ActorDef*> byName_;
    std::map<int, ActorDef*> byNum_;
};
extern ThingDefs g_defs;

struct Actor {
    double x = 0, y = 0, z = 0;
    double prevx = 0, prevy = 0, prevz = 0;
    double momx = 0, momy = 0, momz = 0;
    double angle = 0;
    double radius = 0, height = 0;
    double floorz = 0, ceilingz = 0, dropoffz = 0;
    Sector* sector = nullptr;
    Actor* snext = nullptr;
    Actor* sprev = nullptr;
    const ActorDef* def = nullptr;
    int state = 0;
    int tics = 0;
    uint32_t flags = 0;
    int health = 0;
    Actor* target = nullptr;
    Actor* tracer = nullptr;  // homing target of SEEKER projectiles
    int movedir = 8;
    int movecount = 0, reactiontime = 0, threshold = 0;
    int chargeTics = 0;
    Player* player = nullptr;
    MapThing spawnpoint{};
    bool removed = false;
    int validCount = 0;
    int id = 0;
};

extern std::vector<Actor*> g_actors;

// --- lifetime / state machine ---
Actor* spawnActor(const ActorDef* def, double x, double y, double z);
void removeActor(Actor* a);
void cleanupActors();      // frees removed actors (end of tic)
void clearAllActors();     // level change
bool setActorState(Actor* a, int state);
void runActors();
void linkToSector(Actor* a);
void unlinkFromSector(Actor* a);

// --- movement / collision ---
struct MoveCheck {
    double floorz, ceilingz, dropoffz;
    Line* blockLine;    // line that blocked the move (solid or height)
    Line* ceilingLine;  // line that set the lowest ceiling
    Actor* blockThing;
    std::vector<Line*> specials;
};
extern MoveCheck g_tm;
bool checkPosition(Actor* a, double x, double y, bool pickups);
bool tryMove(Actor* a, double x, double y);
void playerSlideMove(Actor* a, double dx, double dy);
bool teleportMove(Actor* a, double x, double y);
bool heightClip(Actor* a);
void xyMovement(Actor* a);
void zMovement(Actor* a);
void explodeMissile(Actor* a);

// --- combat ---
void damageActor(Actor* target, Actor* inflictor, Actor* source, int damage);
void killActor(Actor* source, Actor* target);
void touchSpecialThing(Actor* special, Actor* toucher);
Actor* spawnMissile(Actor* source, Actor* dest, const ActorDef* type, double angleOffset = 0);
Actor* spawnLobbedMissile(Actor* source, Actor* dest, const ActorDef* type);
void stopCharge(Actor* a);
bool actorFitsAt(Actor* a, double x, double y);   // position test (no move, no pickups)
bool relocateActor(Actor* a, double x, double y); // move without crossing lines (blink); false if blocked
void shockwave(Actor* src, int damage, double radius);
void spawnPlayerMissile(Actor* source, const ActorDef* type);
void spawnPuff(double x, double y, double z);
void spawnBlood(double x, double y, double z, int damage);

// --- traces (trace.cpp) ---
struct AimResult {
    Actor* target;
    double slope;
};
AimResult aimLineAttack(Actor* t1, double angle, double distance);
void lineAttack(Actor* t1, double angle, double distance, double slope, int damage);
bool checkSight(Actor* t1, Actor* t2);
void useLines(Player* p);
void radiusAttack(Actor* spot, Actor* source, int damage, double radius);
void noiseAlert(Actor* target, Actor* emitter);

// --- actions (ai.cpp) ---
void callActorAction(Actor* a, const State& st);
void actorPlaySound(Actor* a, const std::string& lump);

int randRange(int lo, int hi);  // inclusive, gameplay RNG
