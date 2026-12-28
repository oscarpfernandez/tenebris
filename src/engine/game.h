// Game flow: levels, the 35 Hz ticker, exits and intermissions.
#pragma once
#include <string>

#include "hud.h"

enum GameState { GS_TITLE, GS_LEVEL, GS_INTERMISSION, GS_VICTORY };

struct Game {
    GameState state = GS_TITLE;
    int skill = 3;  // 1..5
    std::string mapName;
    int leveltime = 0;
    int totalkills = 0, totalitems = 0, totalsecrets = 0;
    bool nomonsters = false;
    int exitPending = 0;  // 1 normal, 2 secret
    int stateTics = 0;
    std::string secretReturn;
    IntermissionInfo inter;
    bool autosave = true;            // write checkpoints automatically
    bool checkpointPending = false;  // save a checkpoint at the end of this tic

    void newGame(int skill, const std::string& map);
    bool loadLevel(const std::string& map, bool resetInventory);
    bool restoreLevel(const std::string& map);  // geometry only, for loading a save
    void exitLevel(bool secret) { if (!exitPending) exitPending = secret ? 2 : 1; }
    void ticker();
    void continueFromIntermission();
    std::string nextMap(bool secret);
    std::string firstMap() const;
    bool hasMap(const std::string& name) const;
};

extern Game g_game;
