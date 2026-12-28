// Tenebris engine entry point: SDL window, main loop, input and menus.
//
//   tenebris [-iwad file.wad] [-file pwad...] [-warp MAP01] [-skill 1-5]
//            [-width 640 -height 400] [-fullscreen] [-nosound] [-nomusic]
//            [-nomonsters] [-god]
//   Headless testing:
//            -shot out.png [-tics N] [-cmds "f35 r10 u1 w70"] [-shotat 10,50] [-pos x y angle] [-exec "god; give all"]
//            -bench          (renders 300 frames and prints the frame rate)
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "../common/png.h"
#include "actor.h"
#include "console.h"
#include "defs.h"
#include "game.h"
#include "gfx.h"
#include "hud.h"
#include "player.h"
#include "render.h"
#include "savegame.h"
#include "sound.h"

namespace {

struct Options {
    std::string iwad;
    std::vector<std::string> files;
    std::string warp;
    int skill = 3;
    int width = 640, height = 400;
    bool fullscreen = false, nosound = false, nomusic = false, god = false, nomonsters = false;
    std::string shot, cmds;
    int tics = 1;
    std::vector<int> shotAt;
    bool bench = false;
    bool trace = false;
    double quitAfter = 0;
    bool homCheck = false;
    bool noRoster = false;
    std::string execCmds;
    bool showConsole = false;
    bool titleShot = false, automapShot = false;
    std::string saveDir;
    bool noCheckpoints = false, headlessAutosave = false;
    std::vector<std::pair<int, std::string>> execAt;
    bool stateHash = false;
    struct Tp { int tic; double x, y, a; };
    std::vector<Tp> tps;
    bool havePos = false;
    double posx = 0, posy = 0, posa = 0;
} opt;

const char* kSkillNames[] = {"", "STROLL", "SKIRMISH", "ASSAULT", "ONSLAUGHT", "RELENTLESS"};

// ---------------------------------------------------------------------------
// Scripted input for headless runs: tokens like f35 (forward 35 tics), b, l/r (turn),
// a/d (strafe), u (use), x (fire), w (wait), k<slot>, q<deg>/e<deg> (instant turn).
struct Step {
    char kind;
    int n;
};
std::vector<Step> parseScript(const std::string& s) {
    std::vector<Step> out;
    std::string tok;
    std::istringstream in(s);
    while (in >> tok) {
        for (auto& c : tok)
            if (c == ',') c = ' ';
        std::istringstream t2(tok);
        std::string t;
        while (t2 >> t) {
            if (t.empty()) continue;
            Step st{t[0], t.size() > 1 ? atoi(t.c_str() + 1) : 1};
            if (st.n < 1 && st.kind != 'q' && st.kind != 'e') st.n = 1;
            out.push_back(st);
        }
    }
    return out;
}

TicCmd scriptCmd(const std::vector<Step>& steps, int tic) {
    TicCmd c;
    int t = 0;
    for (const Step& s : steps) {
        int len = (s.kind == 'q' || s.kind == 'e' || s.kind == 'k') ? 1 : s.n;
        if (tic < t + len) {
            switch (s.kind) {
                case 'f': c.forward = 50; break;
                case 'b': c.forward = -50; break;
                case 'l': c.turn = 1280 / 65536.0 * TWO_PI; break;
                case 'r': c.turn = -1280 / 65536.0 * TWO_PI; break;
                case 'a': c.side = -40; break;
                case 'd': c.side = 40; break;
                case 'u': c.use = true; break;
                case 'x': c.attack = true; break;
                case 'k': c.weaponSlot = s.n; break;
                case 'q': c.turn = deg2rad(s.n); break;
                case 'e': c.turn = -deg2rad(s.n); break;
                default: break;
            }
            return c;
        }
        t += len;
    }
    return c;
}

int scriptLength(const std::vector<Step>& steps) {
    int t = 0;
    for (const Step& s : steps) t += (s.kind == 'q' || s.kind == 'e' || s.kind == 'k') ? 1 : s.n;
    return t;
}

// ---------------------------------------------------------------------------

bool loadResources() {
    std::string err;
    std::vector<std::string> wads;
    if (!opt.iwad.empty()) {
        wads.push_back(opt.iwad);
    } else {
        for (const char* cand : {"tenebris.wad", "../tenebris.wad"}) {
            FILE* f = fopen(cand, "rb");
            if (f) {
                fclose(f);
                wads.push_back(cand);
                break;
            }
        }
        if (wads.empty()) {
            logMsg("error: no IWAD found; use -iwad <file> (build the demo with `make`)\n");
            return false;
        }
    }
    for (auto& f : opt.files) wads.push_back(f);
    for (auto& w : wads) {
        if (!g_wad.addFile(w, err)) {
            logMsg("error: %s\n", err.c_str());
            return false;
        }
        logMsg("wad: loaded %s (%s)\n", w.c_str(), g_wad.isIWAD(g_wad.fileCount() - 1) ? "IWAD" : "PWAD");
    }
    // WADs without actor definitions get the original Tenebris roster add-on, when available.
    if (g_wad.find("THINGDEF") < 0 && !opt.noRoster) {
        for (const char* cand : {"tenebris-roster.wad", "../tenebris-roster.wad"}) {
            FILE* f = fopen(cand, "rb");
            if (!f) continue;
            fclose(f);
            if (g_wad.addFile(cand, err)) logMsg("wad: no THINGDEF found, loaded the Tenebris roster add-on %s\n", cand);
            break;
        }
    }
    if (!g_gfx.init(err)) {
        logMsg("error: %s\n", err.c_str());
        return false;
    }
    int defs = 0;
    for (int l = 0; l < g_wad.count(); ++l) {
        if (g_wad.name(l) != "THINGDEF") continue;
        if (!g_defs.parse(g_wad.readText(l), "THINGDEF(" + g_wad.filePath(g_wad.info(l).file) + ")", err)) {
            logMsg("error: %s\n", err.c_str());
            return false;
        }
        ++defs;
    }
    if (!defs) logMsg("warning: no THINGDEF lump: things other than player starts will not appear\n");
    g_defs.finalize();
    logMsg("thingdef: %zu actors, %zu weapons, %zu ammo types\n", g_defs.actors.size(), g_defs.weapons.size(),
           g_defs.ammo.size());
    hudInit();
    return true;
}

void applyDebugOptions() {
    g_game.nomonsters = opt.nomonsters;
    g_player.god = opt.god;
    if (!opt.saveDir.empty()) savegame::setDirectory(opt.saveDir);
    g_game.autosave = !opt.noCheckpoints;
}

void placePlayerIfRequested() {
    if (!opt.havePos || !g_player.mo) return;
    Actor* mo = g_player.mo;
    teleportMove(mo, opt.posx, opt.posy);
    mo->z = mo->floorz;
    mo->prevz = mo->z;
    mo->angle = deg2rad(opt.posa);
    g_player.viewz = g_player.prevViewz = mo->z + VIEWHEIGHT;
}

double s_prevAngle = 0;

// Draws the current game state into the renderer's framebuffer.
void renderFrame(double frac, double pendingTurn, bool automap, double amScale, Menu* menu) {
    switch (g_game.state) {
        case GS_LEVEL: {
            Player& p = g_player;
            Actor* mo = p.mo;
            if (!mo) break;
            double ang = s_prevAngle + angleDiff(mo->angle, s_prevAngle) * frac + pendingTurn;
            double x = mo->prevx + (mo->x - mo->prevx) * frac;
            double y = mo->prevy + (mo->y - mo->prevy) * frac;
            double z = p.prevViewz + (p.viewz - p.prevViewz) * frac;
            if (automap) {
                drawAutomap(p, x, y, ang, amScale);
            } else {
                ViewParams v;
                v.x = x;
                v.y = y;
                v.z = z;
                v.angle = ang;
                v.extralight = p.extralight;
                v.fixedColormap = p.fixedcolormap;
                v.viewActor = mo;
                v.lerp = frac;
                g_render.renderView(v);
                g_render.drawPlayerSprites(p);
            }
            drawHUD(p);
            if (p.state == PST_DEAD) {
                static int checked = -1000;
                static bool haveSave = false;
                if (g_game.stateTics - checked > TICRATE || g_game.stateTics < checked) {
                    checked = g_game.stateTics;
                    haveSave = !savegame::newestSlot({"auto", "quick", "1", "2", "3", "4", "5", "6"}).empty();
                }
                int u = std::max(1, g_render.height() / 200);
                drawTextCentered(g_render.height() / 3, "PRESS USE TO RESTART", hudColor(240, 80, 60), 2 * u);
                if (haveSave) drawTextCentered(g_render.height() / 3 + 20 * u, "F9: LOAD LAST SAVE", hudColor(240, 200, 120), 2 * u);
            }
            break;
        }
        case GS_TITLE: drawTitleScreen(g_game.stateTics); break;
        case GS_INTERMISSION: drawIntermission(g_game.inter, g_game.stateTics); break;
        case GS_VICTORY: drawVictory(g_game.stateTics); break;
    }
    if (menu) drawMenu(*menu);
}

void frameToRGB(std::vector<uint8_t>& rgb, int palIndex) {
    const uint8_t* pal = g_gfx.palettes[std::clamp(palIndex, 0, 13)];
    const uint8_t* fb = g_render.pixels();
    size_t n = (size_t)g_render.width() * g_render.height();
    rgb.resize(n * 3);
    for (size_t i = 0; i < n; ++i) memcpy(&rgb[i * 3], &pal[fb[i] * 3], 3);
}

bool saveScreenshot(const std::string& path) {
    std::vector<uint8_t> rgb;
    frameToRGB(rgb, g_game.state == GS_LEVEL ? playerPaletteIndex(g_player) : 0);
    bool ok = writePNG(path, g_render.width(), g_render.height(), rgb.data());
    logMsg("%s %s\n", ok ? "saved" : "FAILED to save", path.c_str());
    return ok;
}

// Fingerprint of the simulation state (actors, sectors, player, RNG) for determinism tests.
uint64_t stateHash() {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    for (const Actor* a : g_actors) {
        if (a->removed) continue;
        mix(a->def->name.data(), a->def->name.size());
        mix(&a->x, 8); mix(&a->y, 8); mix(&a->z, 8); mix(&a->momx, 8); mix(&a->momy, 8); mix(&a->angle, 8);
        mix(&a->health, 4); mix(&a->state, 4); mix(&a->tics, 4); mix(&a->flags, 4);
    }
    for (const Sector& sc : g_level.sectors) { mix(&sc.floorH, 8); mix(&sc.ceilH, 8); mix(&sc.light, 4); }
    const Player& p = g_player;
    mix(&p.health, 4); mix(&p.armorpoints, 4); mix(&p.readyWeapon, 4); mix(&p.killcount, 4);
    for (int v : p.ammo) mix(&v, 4);
    uint32_t r = P_GetRandomState();
    mix(&r, 4);
    return h;
}

void printStatus() {
    if (!g_player.mo) return;
    Actor* mo = g_player.mo;
    logMsg("status: tic %d pos (%.1f, %.1f, %.1f) angle %.1f health %d armor %d kills %d/%d items %d/%d secrets %d/%d\n",
           g_game.leveltime, mo->x, mo->y, mo->z, normAngle(mo->angle) * 180 / PI, g_player.health,
           g_player.armorpoints, g_player.killcount, g_game.totalkills, g_player.itemcount, g_game.totalitems,
           g_player.secretcount, g_game.totalsecrets);
}

int runHeadless() {
    g_render.init(opt.width, opt.height);
    applyDebugOptions();
    g_game.autosave = opt.headlessAutosave;  // tests only write checkpoints when asked to
    if (opt.titleShot) {
        g_game.state = GS_TITLE;
        g_game.stateTics = 0;
        renderFrame(1.0, 0, false, 0, nullptr);
        return saveScreenshot(opt.shot) ? 0 : 1;
    }
    g_game.newGame(opt.skill, opt.warp);
    if (g_game.state != GS_LEVEL) return 1;
    placePlayerIfRequested();
    if (!opt.execCmds.empty()) {
        console::execute(opt.execCmds);
        for (auto& l : console::lines()) logMsg("console: %s\n", l.c_str());
        g_player.message.clear();  // results go to the log in headless runs
        g_player.messageTics = 0;
        if (g_game.state != GS_LEVEL) return 1;
    }
    if (opt.bench) {
        auto t0 = std::chrono::steady_clock::now();
        int frames = 300;
        for (int i = 0; i < frames; ++i) {
            g_player.mo->angle += TWO_PI / frames;
            s_prevAngle = g_player.mo->angle;
            renderFrame(1.0, 0, false, 0, nullptr);
        }
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        logMsg("bench: %d frames at %dx%d in %.2fs = %.1f fps\n", frames, opt.width, opt.height, secs, frames / secs);
        return 0;
    }
    std::vector<Step> steps = parseScript(opt.cmds);
    int total = std::max(opt.tics, scriptLength(steps));
    std::string base = opt.shot;
    if (base.size() > 4 && base.substr(base.size() - 4) == ".png") base = base.substr(0, base.size() - 4);
    for (int tic = 0; tic < total; ++tic) {
        if (g_game.state == GS_INTERMISSION && g_game.stateTics > TICRATE) {
            logMsg("intermission: %s kills %d/%d items %d/%d secrets %d/%d -> next '%s'\n", g_game.inter.map.c_str(),
                   g_game.inter.kills, g_game.inter.totalKills, g_game.inter.items, g_game.inter.totalItems,
                   g_game.inter.secrets, g_game.inter.totalSecrets, g_game.inter.next.c_str());
            g_game.continueFromIntermission();
        }
        if (g_game.state != GS_LEVEL && g_game.state != GS_INTERMISSION) break;
        if (g_game.state == GS_INTERMISSION) { g_game.ticker(); continue; }
        s_prevAngle = g_player.mo ? g_player.mo->angle : 0;
        for (const auto& ex : opt.execAt) {
            if (ex.first != tic) continue;
            console::execute(ex.second);
            for (auto& l : console::lines()) logMsg("console[%d]: %s\n", tic, l.c_str());
            console::execute("clear");
            g_player.message.clear();
            if (g_player.mo) s_prevAngle = g_player.mo->angle;
        }
        if (g_game.state != GS_LEVEL) break;
        for (const auto& t : opt.tps) {
            if (t.tic != tic || !g_player.mo) continue;
            teleportMove(g_player.mo, t.x, t.y);
            g_player.mo->z = g_player.mo->floorz;
            g_player.mo->prevz = g_player.mo->z;
            g_player.mo->angle = deg2rad(t.a);
            g_player.mo->momx = g_player.mo->momy = 0;
        }
        g_player.cmd = scriptCmd(steps, tic);
        g_game.ticker();
        if (opt.trace && g_player.mo)
            logMsg("tic %4d pos %8.2f %8.2f %6.2f mom %7.3f %7.3f %7.3f floor %6.1f ceil %6.1f\n", tic + 1,
                   g_player.mo->x, g_player.mo->y, g_player.mo->z, g_player.mo->momx, g_player.mo->momy,
                   g_player.mo->momz, g_player.mo->floorz, g_player.mo->ceilingz);
        if (std::find(opt.shotAt.begin(), opt.shotAt.end(), tic + 1) != opt.shotAt.end()) {
            if (g_player.mo) s_prevAngle = g_player.mo->angle;
            renderFrame(1.0, 0, false, 0, nullptr);
            char name[512];
            snprintf(name, sizeof name, "%s_%04d.png", base.c_str(), tic + 1);
            saveScreenshot(name);
            printStatus();
        }
    }
    if (opt.homCheck && g_player.mo) {
        // Render 8 directions twice with different clear colours; differing pixels were never drawn.
        int worst = 0;
        double base = g_player.mo->angle;
        for (int d = 0; d < 8; ++d) {
            ViewParams v;
            v.x = g_player.mo->x;
            v.y = g_player.mo->y;
            v.z = g_player.viewz;
            v.angle = base + d * PI / 4;
            v.viewActor = g_player.mo;
            g_render.clearColor = 0;
            g_render.renderView(v);
            std::vector<uint8_t> a(g_render.pixels(), g_render.pixels() + (size_t)g_render.width() * g_render.height());
            g_render.clearColor = 255;
            g_render.renderView(v);
            int diff = 0;
            for (size_t i = 0; i < a.size(); ++i) diff += a[i] != g_render.pixels()[i];
            worst = std::max(worst, diff);
        }
        g_render.clearColor = 0;
        logMsg("homcheck: %s worst undrawn pixels %d\n", g_game.mapName.c_str(), worst);
    }
    if (g_player.mo) s_prevAngle = g_player.mo->angle;
    if (opt.stateHash) logMsg("statehash: %016llx leveltime %d\n", (unsigned long long)stateHash(), g_game.leveltime);
    if (opt.showConsole) console::open();
    double amFit = 0.25 * opt.width / 640.0;
    if (opt.automapShot && !g_level.vertices.empty()) {  // fit the whole map
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (auto& v : g_level.vertices) {
            x0 = std::min(x0, v.x); x1 = std::max(x1, v.x);
            y0 = std::min(y0, v.y); y1 = std::max(y1, v.y);
        }
        amFit = 0.92 * std::min(opt.width / std::max(1.0, x1 - x0), opt.height / std::max(1.0, y1 - y0));
    }
    renderFrame(1.0, 0, opt.automapShot, amFit, nullptr);
    if (opt.showConsole) drawConsole(console::lines(), "give all", 0);
    printStatus();
    logMsg("state: %d map %s message '%s'\n", (int)g_game.state, g_game.mapName.c_str(), g_player.message.c_str());
    return saveScreenshot(opt.shot) ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Interactive mode

struct InputState {
    bool mouseFire = false, mouseUse = false;
    double pendingTurn = 0;
    int pendingSlot = 0, pendingCycle = 0;
    int turnHeld = 0;
    bool alwaysRun = true;
    double mouseSens = 5;
} in;

TicCmd buildTicCmd() {
    TicCmd c;
    const Uint8* k = SDL_GetKeyboardState(nullptr);
    bool shift = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT];
    bool run = in.alwaysRun != shift;
    double fwd = run ? 50 : 25, side = run ? 40 : 24;
    if (k[SDL_SCANCODE_W] || k[SDL_SCANCODE_UP]) c.forward += fwd;
    if (k[SDL_SCANCODE_S] || k[SDL_SCANCODE_DOWN]) c.forward -= fwd;
    if (k[SDL_SCANCODE_D]) c.side += side;
    if (k[SDL_SCANCODE_A]) c.side -= side;
    bool strafeMod = k[SDL_SCANCODE_LALT] || k[SDL_SCANCODE_RALT];
    bool left = k[SDL_SCANCODE_LEFT], right = k[SDL_SCANCODE_RIGHT];
    if (strafeMod) {
        if (left) c.side -= side;
        if (right) c.side += side;
    } else if (left || right) {
        ++in.turnHeld;
        double speed = (in.turnHeld < 6 ? 320 : run ? 1280 : 640) / 65536.0 * TWO_PI;
        if (left) c.turn += speed;
        if (right) c.turn -= speed;
    } else {
        in.turnHeld = 0;
    }
    c.turn += in.pendingTurn;
    in.pendingTurn = 0;
    c.attack = k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_RCTRL] || in.mouseFire;
    c.use = k[SDL_SCANCODE_SPACE] || k[SDL_SCANCODE_E] || in.mouseUse;
    c.weaponSlot = in.pendingSlot;
    c.weaponCycle = in.pendingCycle;
    in.pendingSlot = in.pendingCycle = 0;
    return c;
}

int runInteractive() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        logMsg("error: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    int winW = 1280, winH = 960;
    Uint32 wflags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (opt.fullscreen) wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    SDL_Window* win = SDL_CreateWindow("Tenebris", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH, wflags);
    if (!win) {
        logMsg("error: SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, opt.width, opt.height);
    g_render.init(opt.width, opt.height);
    SDL_StopTextInput();  // only enabled while the console is open
    g_sound.init(!opt.nosound, !opt.nomusic);
    applyDebugOptions();
    g_sound.playMusic("D_INTRO");

    bool running = true, menuOpen = false, automap = false, paused = false;
    double accum = 0;
    double amScale = 0.25 * opt.width / 640.0;
    Menu menu;
    menu.title = "TENEBRIS";
    auto startGame = [&]() {
        g_game.newGame(g_game.skill, opt.warp);
        placePlayerIfRequested();
        menuOpen = false;
        if (g_player.mo) s_prevAngle = g_player.mo->angle;
    };
    menu.items.push_back({[&]() { return std::string(g_game.state == GS_LEVEL ? "RESUME" : "NEW GAME"); },
                          [&](int dir) {
                              if (dir) return;
                              if (g_game.state == GS_LEVEL) menuOpen = false;
                              else startGame();
                          }});
    menu.items.push_back({[&]() { return std::string("RESTART LEVEL"); },
                          [&](int dir) {
                              if (dir || g_game.state != GS_LEVEL) return;
                              g_game.loadLevel(g_game.mapName, true);
                              menuOpen = false;
                              if (g_player.mo) s_prevAngle = g_player.mo->angle;
                          }});
    Menu saveMenu, loadMenu;
    Menu* active = &menu;
    std::string namingSlot;  // save slot whose name is being typed ("" = not naming)
    std::string nameBuf;
    auto stopNaming = [&]() {
        namingSlot.clear();
        SDL_StopTextInput();
    };
    auto canSave = [&]() { return g_game.state == GS_LEVEL && g_player.mo && g_player.state == PST_LIVE; };
    auto afterLoad = [&]() {
        if (g_player.mo) s_prevAngle = g_player.mo->angle;
        accum = 0;
    };
    menu.items.push_back({[&]() { return std::string("SAVE GAME"); },
                          [&](int dir) {
                              if (dir) return;
                              if (!canSave()) { menu.status = "You can only save while playing"; return; }
                              saveMenu.selected = 0;
                              saveMenu.status.clear();
                              active = &saveMenu;
                          }});
    menu.items.push_back({[&]() { return std::string("LOAD GAME"); },
                          [&](int dir) {
                              if (dir) return;
                              loadMenu.selected = 0;
                              loadMenu.status.clear();
                              active = &loadMenu;
                          }});
    saveMenu.title = "SAVE GAME";
    for (int i = 1; i <= savegame::NUM_SLOTS; ++i) {
        std::string slot = std::to_string(i);
        saveMenu.items.push_back({[&, slot]() {
                                      if (namingSlot != slot) return savegame::label(slot);
                                      std::string shown = nameBuf.size() > 17 ? nameBuf.substr(nameBuf.size() - 17) : nameBuf;
                                      return "SLOT " + slot + "  " + shown + ((SDL_GetTicks() / 300) % 2 ? "_" : " ");
                                  },
                                  [&, slot](int dir) {
                                      if (dir) return;
                                      // Start typing a name, prefilled with the slot's name or a default.
                                      savegame::Info inf = savegame::info(slot);
                                      nameBuf = (inf.exists && inf.compatible) ? inf.description : savegame::autoDescription();
                                      namingSlot = slot;
                                      saveMenu.status = "TYPE A NAME, ENTER TO SAVE, ESC TO CANCEL";
                                      SDL_StartTextInput();
                                  }});
    }
    loadMenu.title = "LOAD GAME";
    std::vector<std::string> loadSlots = {"auto", "quick"};
    for (int i = 1; i <= savegame::NUM_SLOTS; ++i) loadSlots.push_back(std::to_string(i));
    for (const std::string& slot : loadSlots) {
        loadMenu.items.push_back({[slot]() { return savegame::label(slot); },
                                  [&, slot](int dir) {
                                      if (dir) return;
                                      std::string err;
                                      if (savegame::load(slot, err)) {
                                          playerMessage(g_player, "Loaded " + savegame::label(slot));
                                          menuOpen = false;
                                          active = &menu;
                                          afterLoad();
                                      } else {
                                          loadMenu.status = err;
                                      }
                                  }});
    }
    menu.items.push_back({[&]() { return std::string("SKILL: ") + kSkillNames[g_game.skill]; },
                          [&](int dir) { g_game.skill = (g_game.skill - 1 + (dir ? dir : 1) + 5) % 5 + 1; }});
    menu.items.push_back({[&]() { return "SOUND: " + std::to_string(g_sound.sfxVolume()); },
                          [&](int dir) { g_sound.setSfxVolume(g_sound.sfxVolume() + (dir ? dir : 1)); }});
    menu.items.push_back({[&]() { return "MUSIC: " + std::to_string(g_sound.musicVolume()); },
                          [&](int dir) { g_sound.setMusicVolume(g_sound.musicVolume() + (dir ? dir : 1)); }});
    menu.items.push_back({[&]() { return "MOUSE: " + std::to_string((int)in.mouseSens); },
                          [&](int dir) { in.mouseSens = std::clamp(in.mouseSens + (dir ? dir : 1), 1.0, 20.0); }});
    menu.items.push_back({[&]() { return std::string("ALWAYS RUN: ") + (in.alwaysRun ? "ON" : "OFF"); },
                          [&](int) { in.alwaysRun = !in.alwaysRun; }});
    menu.items.push_back({[&]() { return std::string("QUIT"); }, [&](int dir) { if (!dir) running = false; }});

    if (!opt.warp.empty()) startGame();

    std::vector<uint32_t> pal32(14 * 256);
    for (int p = 0; p < 14; ++p)
        for (int i = 0; i < 256; ++i) {
            const uint8_t* c = &g_gfx.palettes[p][i * 3];
            pal32[p * 256 + i] = 0xFF000000u | (c[0] << 16) | (c[1] << 8) | c[2];
        }
    std::vector<uint32_t> argb((size_t)opt.width * opt.height);

    const double ticSecs = 1.0 / TICRATE;
    Uint64 last = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();
    int shotNum = 0;

    Uint64 startTime = SDL_GetPerformanceCounter();
    int frames = 0;
    while (running) {
        Uint64 now = SDL_GetPerformanceCounter();
        ++frames;
        if (opt.quitAfter > 0 && (now - startTime) / (double)SDL_GetPerformanceFrequency() > opt.quitAfter) {
            logMsg("quitafter: %d frames, state %d, map %s\n", frames, (int)g_game.state, g_game.mapName.c_str());
            break;
        }
        accum += std::min(0.25, (now - last) / freq);
        last = now;

        bool consoleOpen = console::isOpen();
        bool inLevel = g_game.state == GS_LEVEL && !menuOpen && !paused && !consoleOpen;
        SDL_SetRelativeMouseMode(inLevel ? SDL_TRUE : SDL_FALSE);

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if (e.type == SDL_TEXTINPUT && console::isOpen()) {
                console::insertText(e.text.text);
                continue;
            }
            if (e.type == SDL_TEXTINPUT && !namingSlot.empty()) {
                for (const char* c = e.text.text; *c; ++c)
                    if ((unsigned char)*c >= 32 && (unsigned char)*c < 127 && nameBuf.size() < 24) nameBuf += *c;
                continue;
            }
            if (e.type == SDL_KEYDOWN) {
                SDL_Scancode sc = e.key.keysym.scancode;
                bool consoleKey = sc == SDL_SCANCODE_TAB || sc == SDL_SCANCODE_GRAVE;
                if (console::isOpen()) {
                    if (sc == SDL_SCANCODE_ESCAPE || (consoleKey && !e.key.repeat)) {
                        console::close();
                        SDL_StopTextInput();
                    } else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) {
                        console::submit();
                        if (g_player.mo) s_prevAngle = g_player.mo->angle;
                        if (g_game.state == GS_LEVEL) menuOpen = false;
                    } else if (sc == SDL_SCANCODE_BACKSPACE) {
                        console::backspace();
                    } else if (sc == SDL_SCANCODE_UP) {
                        console::historyPrev();
                    } else if (sc == SDL_SCANCODE_DOWN) {
                        console::historyNext();
                    }
                    continue;
                }
                if (!menuOpen && !e.key.repeat && sc == SDL_SCANCODE_F5) {
                    std::string err;
                    if (savegame::save("quick", "", err)) playerMessage(g_player, "Quicksaved");
                    else if (g_game.state == GS_LEVEL) playerMessage(g_player, err);
                    continue;
                }
                if (!menuOpen && !e.key.repeat && sc == SDL_SCANCODE_F9) {
                    std::string slot = savegame::newestSlot({"quick", "auto", "1", "2", "3", "4", "5", "6"});
                    std::string err;
                    if (slot.empty()) {
                        if (g_game.state == GS_LEVEL) playerMessage(g_player, "No saves to load");
                    } else if (savegame::load(slot, err)) {
                        playerMessage(g_player, "Loaded " + savegame::label(slot));
                        afterLoad();
                    } else if (g_game.state == GS_LEVEL) {
                        playerMessage(g_player, err);
                    }
                    continue;
                }
                if (consoleKey && !e.key.repeat && !menuOpen) {
                    console::open();
                    SDL_StartTextInput();
                    in.mouseFire = in.mouseUse = false;
                    continue;
                }
                if (menuOpen && !namingSlot.empty()) {  // typing a save name
                    if (sc == SDL_SCANCODE_BACKSPACE) {
                        if (!nameBuf.empty()) nameBuf.pop_back();
                    } else if (sc == SDL_SCANCODE_ESCAPE) {
                        stopNaming();
                        saveMenu.status.clear();
                    } else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) {
                        std::string err, slot = namingSlot;
                        stopNaming();
                        size_t a = nameBuf.find_first_not_of(' '), b = nameBuf.find_last_not_of(' ');
                        std::string name = a == std::string::npos ? "" : nameBuf.substr(a, b - a + 1);
                        if (savegame::save(slot, name, err)) {
                            playerMessage(g_player, "Saved \"" + (name.empty() ? savegame::autoDescription() : name) + "\"");
                            menuOpen = false;
                            active = &menu;
                            saveMenu.status.clear();
                        } else {
                            saveMenu.status = err;
                        }
                    }
                    continue;
                }
                if (menuOpen) {
                    Menu& m = *active;
                    int n = (int)m.items.size();
                    if (sc != SDL_SCANCODE_RETURN && sc != SDL_SCANCODE_KP_ENTER && sc != SDL_SCANCODE_SPACE) m.status.clear();
                    if (sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_W) m.selected = (m.selected + n - 1) % n;
                    else if (sc == SDL_SCANCODE_DOWN || sc == SDL_SCANCODE_S) m.selected = (m.selected + 1) % n;
                    else if (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_A) m.items[m.selected].activate(-1);
                    else if (sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_D) m.items[m.selected].activate(1);
                    else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_SPACE || sc == SDL_SCANCODE_KP_ENTER)
                        m.items[m.selected].activate(0);
                    else if (sc == SDL_SCANCODE_ESCAPE) {
                        if (active != &menu) active = &menu;
                        else menuOpen = false;
                    }
                    g_sound.startSound(nullptr, "DSSWTCHN");
                    continue;
                }
                if (e.key.repeat) continue;
                bool confirm = sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_SPACE || sc == SDL_SCANCODE_KP_ENTER;
                switch (g_game.state) {
                    case GS_TITLE:
                        if (confirm) startGame();
                        else if (sc == SDL_SCANCODE_ESCAPE) { menuOpen = true; active = &menu; menu.selected = 0; menu.status.clear(); }
                        break;
                    case GS_LEVEL:
                        if (sc == SDL_SCANCODE_ESCAPE) { menuOpen = true; active = &menu; menu.selected = 0; menu.status.clear(); }
                        else if (sc == SDL_SCANCODE_M) automap = !automap;
                        else if (sc == SDL_SCANCODE_PAUSE || sc == SDL_SCANCODE_P) paused = !paused;
                        else if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) in.pendingSlot = sc - SDL_SCANCODE_1 + 1;
                        else if (sc == SDL_SCANCODE_EQUALS || sc == SDL_SCANCODE_KP_PLUS) amScale *= 1.25;
                        else if (sc == SDL_SCANCODE_MINUS || sc == SDL_SCANCODE_KP_MINUS) amScale /= 1.25;
                        else if (sc == SDL_SCANCODE_F12) {
                            char name[64];
                            snprintf(name, sizeof name, "tenebris_shot%03d.png", shotNum++);
                            saveScreenshot(name);
                        }
                        break;
                    case GS_INTERMISSION:
                        if ((confirm || sc == SDL_SCANCODE_E) && g_game.stateTics > TICRATE) {
                            g_game.continueFromIntermission();
                            if (g_player.mo) s_prevAngle = g_player.mo->angle;
                        }
                        break;
                    case GS_VICTORY:
                        if (confirm && g_game.stateTics > TICRATE) {
                            g_game.state = GS_TITLE;
                            g_game.stateTics = 0;
                            g_sound.playMusic("D_INTRO");
                        }
                        break;
                }
            } else if (e.type == SDL_MOUSEMOTION && inLevel) {
                in.pendingTurn -= e.motion.xrel * 0.0005 * in.mouseSens;
            } else if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
                bool down = e.type == SDL_MOUSEBUTTONDOWN;
                if (e.button.button == SDL_BUTTON_LEFT) in.mouseFire = down && inLevel;
                if (e.button.button == SDL_BUTTON_RIGHT) in.mouseUse = down && inLevel;
            } else if (e.type == SDL_MOUSEWHEEL && inLevel) {
                if (automap) amScale *= e.wheel.y > 0 ? 1.25 : 0.8;
                else if (e.wheel.y) in.pendingCycle = e.wheel.y > 0 ? 1 : -1;
            }
        }

        while (accum >= ticSecs) {
            accum -= ticSecs;
            if (g_game.state == GS_LEVEL) {
                if (menuOpen || paused || console::isOpen()) continue;
                if (g_player.mo) s_prevAngle = g_player.mo->angle;
                g_player.cmd = buildTicCmd();
            }
            g_game.ticker();
            if (g_game.state == GS_LEVEL && g_player.mo && g_game.leveltime <= 1) s_prevAngle = g_player.mo->angle;
        }

        bool frozen = menuOpen || paused || console::isOpen();
        double frac = (g_game.state == GS_LEVEL && !frozen) ? accum / ticSecs : 1.0;
        renderFrame(frac, frozen ? 0 : in.pendingTurn, automap, amScale, menuOpen ? active : nullptr);
        if (console::isOpen()) drawConsole(console::lines(), console::input(), (int)(SDL_GetTicks() / 29));
        if (paused && !menuOpen) drawTextCentered(g_render.height() / 2 - 20, "PAUSED", hudColor(240, 220, 160), 3 * std::max(1, g_render.height() / 200));

        int palIndex = (g_game.state == GS_LEVEL) ? playerPaletteIndex(g_player) : 0;
        const uint32_t* pal = &pal32[palIndex * 256];
        const uint8_t* fb = g_render.pixels();
        for (size_t i = 0; i < argb.size(); ++i) argb[i] = pal[fb[i]];
        SDL_UpdateTexture(tex, nullptr, argb.data(), opt.width * 4);
        int ow, oh;
        SDL_GetRendererOutputSize(ren, &ow, &oh);
        SDL_Rect dst;
        if (ow * 3 > oh * 4) {
            dst.h = oh;
            dst.w = oh * 4 / 3;
        } else {
            dst.w = ow;
            dst.h = ow * 3 / 4;
        }
        dst.x = (ow - dst.w) / 2;
        dst.y = (oh - dst.h) / 2;
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, nullptr, &dst);
        SDL_RenderPresent(ren);
    }
    g_sound.shutdown();
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

bool parseArgs(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "-iwad") opt.iwad = next();
        else if (a == "-file") {
            while (i + 1 < argc && argv[i + 1][0] != '-') opt.files.push_back(argv[++i]);
        } else if (a == "-warp") {
            std::string w = next();
            if (w.size() <= 2 && !w.empty() && isdigit((unsigned char)w[0])) {
                char buf[16];
                if (i + 1 < argc && isdigit((unsigned char)argv[i + 1][0]) && strlen(argv[i + 1]) == 1)
                    snprintf(buf, sizeof buf, "E%dM%d", atoi(w.c_str()), atoi(argv[++i]));  // -warp 1 3 = E1M3
                else
                    snprintf(buf, sizeof buf, "MAP%02d", atoi(w.c_str()));
                w = buf;
            }
            for (auto& c : w) c = (char)toupper((unsigned char)c);
            opt.warp = w;
        } else if (a == "-skill") opt.skill = atoi(next().c_str());
        else if (a == "-width") opt.width = atoi(next().c_str());
        else if (a == "-height") opt.height = atoi(next().c_str());
        else if (a == "-fullscreen") opt.fullscreen = true;
        else if (a == "-nosound") opt.nosound = true;
        else if (a == "-nomusic") opt.nomusic = true;
        else if (a == "-nomonsters") opt.nomonsters = true;
        else if (a == "-god") opt.god = true;
        else if (a == "-shot") opt.shot = next();
        else if (a == "-tics") opt.tics = atoi(next().c_str());
        else if (a == "-cmds") opt.cmds = next();
        else if (a == "-bench") opt.bench = true;
        else if (a == "-trace") opt.trace = true;
        else if (a == "-quitafter") opt.quitAfter = atof(next().c_str());
        else if (a == "-homcheck") opt.homCheck = true;
        else if (a == "-noroster") opt.noRoster = true;
        else if (a == "-exec") opt.execCmds = next();
        else if (a == "-showconsole") opt.showConsole = true;
        else if (a == "-titleshot") opt.titleShot = true;
        else if (a == "-automap") opt.automapShot = true;
        else if (a == "-savedir") opt.saveDir = next();
        else if (a == "-nocheckpoints") opt.noCheckpoints = true;
        else if (a == "-autosave") opt.headlessAutosave = true;
        else if (a == "-statehash") opt.stateHash = true;
        else if (a == "-execat") {
            std::string v = next();
            size_t c = v.find(':');
            if (c != std::string::npos) opt.execAt.push_back({atoi(v.c_str()), v.substr(c + 1)});
        }
        else if (a == "-tp") {
            std::string v = next();
            for (auto& c : v) if (c == ',') c = ' ';
            std::istringstream ss(v);
            Options::Tp t{};
            ss >> t.tic >> t.x >> t.y >> t.a;
            opt.tps.push_back(t);
        }
        else if (a == "-shotat") {
            std::string s = next();
            for (auto& c : s) if (c == ',') c = ' ';
            std::istringstream ss(s);
            int t;
            while (ss >> t) opt.shotAt.push_back(t);
        } else if (a == "-pos") {
            opt.posx = atof(next().c_str());
            opt.posy = atof(next().c_str());
            opt.posa = atof(next().c_str());
            opt.havePos = true;
        } else if (a == "-h" || a == "-help" || a == "--help") {
            printf("usage: tenebris [-iwad f.wad] [-file pwad...] [-warp MAP01] [-skill 1-5] [-width W -height H]\n"
                   "                [-fullscreen] [-nosound] [-nomusic] [-nomonsters] [-god]\n"
                   "       headless: -shot out.png [-tics N] [-cmds \"f35 r10 u1 w70 x10\"] [-shotat 10,50] "
                   "[-pos x y angle] | -bench\n");
            return false;
        } else {
            logMsg("warning: unknown option %s\n", a.c_str());
        }
    }
    opt.width = std::clamp(opt.width, 320, 3840);
    opt.height = std::clamp(opt.height, 200, 2160);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (!parseArgs(argc, argv)) return 0;
    if (!loadResources()) return 1;
    if (!opt.shot.empty() || opt.bench) return runHeadless();
    return runInteractive();
}
