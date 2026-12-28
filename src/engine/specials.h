// Map specials: linedef triggers (walk/use/shoot), moving sectors, lights,
// switches, teleporters, exits and damaging floors. Uses the standard WAD
// linedef / sector special numbering so existing maps behave as designed.
#pragma once
#include <memory>
#include <vector>

#include "level.h"

struct Actor;
struct Player;

struct Thinker {
    virtual ~Thinker() = default;
    virtual void tick() = 0;
    bool removed = false;
};

void addThinker(Thinker* t);  // takes ownership
void runThinkers();
void clearThinkers();

void crossSpecialLine(Line* l, int side, Actor* a);
bool useSpecialLine(Actor* a, Line* l, int side);
void shootSpecialLine(Actor* a, Line* l);
void playerInSpecialSector(Player& p);
void spawnSpecials();        // at level start (static setup + effect thinkers)
void setupStaticSpecials();  // Boom/MBF data effects only (also after loading a save)
int countSecrets();
