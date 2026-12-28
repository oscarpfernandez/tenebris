// Original demo levels for Tenebris, built from sector polygons.
//
// MAP01 "Relay Station": arrival bay, service corridor, main hall with a dais,
//   pump room with a switch-operated weapons closet, an open-air courtyard with
//   toxic pools and a lift to the comms building (blue keycard), a blue-locked
//   control room and the exit. One secret closet behind the arrival bay wall.
// MAP02 "Lower Vaults": descending stairs, a lava hall with a bridge, a
//   crusher passage, a teleporter into the sealed vault guarded by the Warden,
//   and a red-locked exit.
#include <cstdio>

#include "gen.h"
#include "mapbuild.h"

namespace {

enum { ML_SECRET = 32, ML_DONTPEGBOTTOM = 16, ML_DONTPEGTOP = 8 };
enum {
    T_PLAYER1 = 1, T_TELEDEST = 14,
    T_TROOPER = 3001, T_HUSK = 3002, T_DRONE = 3003, T_WARDEN = 3004,
    T_GUNNER = 3005, T_CHARGER = 3006, T_LEAPER = 3007, T_SWARMER = 3008, T_SPITTER = 3009, T_MORTAR = 3010,
    T_WRETCH = 3011, T_HOLLOWMAN = 3012, T_MARIONETTE = 3013, T_BROODMOTHER = 3014, T_BROOD = 3015,
    T_SHROUD = 3016, T_ABOMINATION = 3017,
    T_SCATTERGUN = 2001, T_PULSERIFLE = 2002,
    T_CLIP = 2007, T_BULLETBOX = 2048, T_SHELLS = 2008, T_SHELLBOX = 2049, T_CELLS = 2047, T_BIGCELLS = 17,
    T_VIAL = 2014, T_SMALLMED = 2011, T_MEDKIT = 2012, T_OVERCHARGE = 2013,
    T_SHARD = 2015, T_LIGHTARMOR = 2018, T_HEAVYARMOR = 2019, T_BACKPACK = 8,
    T_BLUECARD = 5, T_YELLOWCARD = 6, T_REDCARD = 13,
    T_LAMP = 2028, T_CANISTER = 2035, T_COLUMN = 48, T_PILLAR = 30, T_HANGLIGHT = 34,
};
constexpr int AMBUSH = 7 | 8;
constexpr int HARD = 4;            // only on the harder skills
constexpr int MEDHARD = 2 | 4;

SectorDef S(int floor, int ceil, const char* ftex, const char* ctex, int light, const char* wall) {
    SectorDef d;
    d.floor = floor;
    d.ceil = ceil;
    d.floorTex = ftex;
    d.ceilTex = ctex;
    d.light = light;
    d.wallTex = wall;
    return d;
}

// A door sector occupying a rect between two sectors. specialA / specialB are the
// line specials used from sector a / sector b.
int door(MapBuilder& m, int x1, int y1, int x2, int y2, int a, int b, const char* tex, int specialA = 1,
         int specialB = 1, int floor = 0, int light = 160) {
    SectorDef d = S(floor, floor, "FLOOR1", "CEIL2", light, "DOORTRAK");
    d.upperTex = tex;
    d.wallFlags = ML_DONTPEGBOTTOM;
    d.noAlign = true;
    int s = m.sector(d);
    m.rect(s, x1, y1, x2, y2);
    if (a >= 0) m.between(a, s, specialA);
    if (b >= 0) m.between(b, s, specialB);
    return s;
}

void map01(WadWriter& w) {
    MapBuilder m;
    // --- A: arrival bay ---
    int A = m.sector(S(0, 136, "FLOOR1", "CEIL1", 176, "METAL1"));
    m.rect(A, 0, 0, 384, 320);
    SectorDef al = S(0, 144, "FLOOR1", "LIGHT1", 216, "METAL1");
    int Alight = m.sector(al);
    m.inset(A, Alight, 128, 96, 256, 224);
    // secret closet behind the west wall
    SectorDef sd = S(0, 96, "FLOOR3", "CEIL2", 112, "METAL2");
    sd.special = 9;
    int Secret = m.sector(sd);
    m.rect(Secret, -144, 96, -16, 224);
    int SDoor = door(m, -16, 128, 0, 192, A, Secret, "METAL1");
    m.between(A, SDoor, 1, 0, ML_SECRET, "METAL1");

    // --- B: service corridor ---
    int B = m.sector(S(0, 112, "FLOOR3", "CEIL2", 144, "METAL2"));
    m.rect(B, 128, 336, 256, 784);
    int Balc = m.sector(S(0, 96, "FLOOR1", "LIGHT2", 200, "LITE1"));
    m.rect(Balc, 256, 512, 320, 608);
    EdgeAttr grate;
    grate.mid = "GRATE1";
    grate.flags = 1;  // impassable
    grate.align = false;
    m.edge({256, 608}, {256, 512}, grate);
    door(m, 160, 320, 224, 336, A, B, "DOOR1");

    // --- C: main hall ---
    SectorDef cd = S(0, 224, "FLOOR2", "CEIL1", 160, "BRICK2");
    cd.lowerTex = "STEP1";
    int C = m.sector(cd);
    m.rect(C, -128, 800, 512, 1296);
    door(m, 160, 784, 224, 800, B, C, "DOOR1");
    for (int px : {32, 288})
        for (int py : {928, 1136}) m.pillar(C, px, py, px + 64, py + 64, "METAL1");
    SectorDef s1 = S(16, 224, "STEPF1", "CEIL1", 176, "BRICK2");
    s1.lowerTex = "STEP1";
    int Step1 = m.sector(s1);
    SectorDef s2 = S(32, 208, "FLOOR1", "LIGHT1", 208, "BRICK2");
    s2.lowerTex = "STEP1";
    s2.upperTex = "METAL2";
    int Step2 = m.sector(s2);
    m.hole(C, {{112, 1000}, {112, 1096}, {272, 1096}, {272, 1000}});
    m.loop(Step1, {{112, 1000}, {112, 1096}, {272, 1096}, {272, 1000}});
    m.inset(Step1, Step2, 144, 1024, 240, 1072);

    // --- E: pump room (west) with switch-operated closet ---
    SectorDef ed = S(0, 160, "FLOOR3", "CEIL2", 136, "PIPE1");
    ed.special = 1;  // flickering lights
    int E = m.sector(ed);
    m.rect(E, -528, 896, -144, 1232);
    door(m, -144, 1008, -128, 1072, E, C, "DOOR1");
    int Alcove = m.sector(S(0, 128, "FLOOR3", "CEIL2", 160, "METAL1"));
    m.rect(Alcove, -368, 1232, -304, 1248);
    EdgeAttr sw;
    sw.mid = "SW1METAL";
    sw.special = 103;  // S1 open door (stay)
    sw.tag = 4;
    m.edge({-368, 1248}, {-304, 1248}, sw);
    int K = m.sector(S(0, 112, "FLOOR1", "LIGHT2", 176, "METAL2"));
    m.rect(K, -432, 752, -304, 880);
    SectorDef kd = S(0, 0, "FLOOR1", "CEIL2", 160, "DOORTRAK");
    kd.upperTex = "DOOR1";
    kd.wallFlags = ML_DONTPEGBOTTOM;
    kd.noAlign = true;
    kd.tag = 4;
    int KDoor = m.sector(kd);
    m.rect(KDoor, -400, 880, -336, 896);

    // --- D: courtyard (open sky) ---
    SectorDef dd = S(0, 344, "DIRT1", "F_SKY1", 208, "STONE1");
    dd.lowerTex = "STONE2";
    int D = m.sector(dd);
    m.loop(D, {{528, 704}, {528, 976}, {544, 976}, {544, 1104}, {528, 1104}, {528, 1296}, {1168, 1296}, {1168, 704}});
    SectorDef frame = S(0, 128, "FLOOR1", "CEIL2", 192, "METAL2");
    frame.upperTex = "METAL2";
    int DFrame = m.sector(frame);
    m.rect(DFrame, 528, 976, 544, 1104);
    door(m, 512, 976, 528, 1104, C, DFrame, "DOOR2");
    SectorDef pool = S(-24, 344, "SLIME1", "F_SKY1", 208, "STONE2");
    pool.special = 7;  // 5% damage
    int PoolW = m.sector(pool), PoolE = m.sector(pool);
    m.inset(D, PoolW, 704, 880, 816, 1120);
    m.inset(D, PoolE, 880, 880, 992, 1120);
    // north ledge with a lift
    SectorDef ld = S(128, 344, "ROCK1", "F_SKY1", 208, "STONE1");
    ld.lowerTex = "STONE1";
    int L = m.sector(ld);
    m.loop(L, {{528, 1296}, {528, 1424}, {784, 1424}, {784, 1408}, {912, 1408}, {912, 1424}, {1168, 1424}, {1168, 1296},
               {1104, 1296}, {1104, 1360}, {976, 1360}, {976, 1296}});
    SectorDef lframe = S(128, 256, "ROCK1", "CEIL2", 192, "METAL2");
    lframe.upperTex = "METAL2";
    int LFrame = m.sector(lframe);
    m.rect(LFrame, 784, 1408, 912, 1424);
    SectorDef lift = S(128, 344, "PLATF1", "F_SKY1", 208, "PLAT1");
    lift.lowerTex = "PLAT1";
    lift.tag = 3;
    int Lift = m.sector(lift);
    m.rect(Lift, 976, 1296, 1104, 1360);
    m.between(D, Lift, 62, 3);  // SR lift (use from the courtyard)
    m.between(L, Lift, 88, 3);  // WR lift (walk onto it from the ledge)

    // --- F: comms building (blue keycard) ---
    SectorDef fd = S(128, 272, "FLOOR1", "CEIL1", 160, "TECH2");
    int F = m.sector(fd);
    m.rect(F, 656, 1440, 1040, 1760);
    door(m, 784, 1424, 912, 1440, LFrame, F, "DOOR2", 1, 1, 128);
    SectorDef ped = S(136, 256, "STEPF1", "LIGHT1", 224, "TECH2");
    ped.lowerTex = "HAZARD1";
    int Ped = m.sector(ped);
    m.inset(F, Ped, 816, 1632, 880, 1696);
    EdgeAttr comp;
    comp.mid = "TECH1";
    m.edge({720, 1760}, {848, 1760}, comp);

    // --- G: control room (behind the blue door) ---
    int G = m.sector(S(0, 192, "FLOOR2", "CEIL1", 176, "TECH1"));
    m.rect(G, 16, 1312, 368, 1632);
    door(m, 160, 1296, 224, 1312, C, G, "DOORBLU", 26, 1);
    EdgeAttr scr;
    scr.mid = "SCREEN1";
    scr.align = false;

    // --- H: exit room ---
    int H = m.sector(S(0, 128, "EXITF", "LIGHT1", 224, "METAL1"));
    m.rect(H, 112, 1648, 272, 1776);
    door(m, 160, 1632, 224, 1648, G, H, "DOOR1");
    SectorDef ex = S(0, 112, "EXITF", "LIGHT1", 224, "METAL1");
    ex.upperTex = "EXITSIGN";
    ex.noAlign = true;
    int ExitAlc = m.sector(ex);
    m.rect(ExitAlc, 160, 1776, 224, 1792);
    EdgeAttr exsw;
    exsw.mid = "SW1TECH";
    exsw.special = 11;  // S1 exit
    m.edge({160, 1792}, {224, 1792}, exsw);
    (void)scr;
    (void)Alight;
    (void)Balc;
    (void)PoolW;
    (void)PoolE;
    (void)Ped;

    // --- things ---
    m.thing(192, 48, 90, T_PLAYER1);
    m.thing(96, 280, 0, T_VIAL);
    m.thing(288, 280, 0, T_VIAL);
    m.thing(330, 60, 0, T_CLIP);
    for (auto p : {std::pair<int, int>{28, 28}, {356, 28}, {28, 292}, {356, 292}}) m.thing(p.first, p.second, 0, T_LAMP);
    m.thing(-80, 160, 0, T_OVERCHARGE);
    m.thing(-120, 120, 0, T_SHELLBOX);
    // corridor
    m.thing(288, 560, 0, T_LAMP);
    m.thing(150, 560, 0, T_CLIP);
    m.thing(192, 640, 0, T_SMALLMED);
    m.thing(192, 740, 270, T_TROOPER);
    // hall
    m.thing(192, 1048, 270, T_SCATTERGUN);
    m.thing(0, 1220, 270, T_TROOPER);
    m.thing(400, 1220, 270, T_TROOPER);
    m.thing(420, 880, 180, T_TROOPER, MEDHARD);
    m.thing(-64, 1240, 0, T_HUSK, AMBUSH);
    m.thing(-64, 850, 0, T_SHELLS);
    m.thing(450, 850, 0, T_SHELLS);
    m.thing(460, 1250, 0, T_CANISTER);
    m.thing(440, 1130, 180, T_CHARGER);
    m.thing(-100, 830, 0, T_COLUMN);
    m.thing(484, 830, 0, T_COLUMN);
    m.thing(-100, 1266, 0, T_COLUMN);
    m.thing(484, 1266, 0, T_COLUMN);
    m.thing(64, 1040, 0, T_HANGLIGHT);
    m.thing(320, 1040, 0, T_HANGLIGHT);
    // pump room + closet
    m.thing(-420, 1120, 0, T_SPITTER);
    m.thing(-240, 1000, 180, T_TROOPER, MEDHARD);
    m.thing(-480, 1190, 0, T_BULLETBOX);
    m.thing(-200, 940, 0, T_MEDKIT);
    m.thing(-500, 920, 0, T_CANISTER);
    m.thing(-368, 820, 90, T_PULSERIFLE);
    m.thing(-410, 780, 0, T_CELLS);
    m.thing(-326, 780, 0, T_CELLS);
    // courtyard
    m.thing(760, 1240, 270, T_DRONE);
    m.thing(1080, 880, 180, T_DRONE);
    m.thing(1100, 760, 90, T_TROOPER);
    m.thing(900, 760, 90, T_LEAPER);
    m.thing(1040, 1220, 270, T_LEAPER, MEDHARD);
    m.thing(760, 1000, 0, T_LIGHTARMOR);
    m.thing(600, 760, 0, T_CANISTER);
    m.thing(1130, 1240, 0, T_CANISTER);
    m.thing(1010, 760, 0, T_CLIP);
    m.thing(600, 1240, 0, T_SHELLS);
    // ledge
    m.thing(650, 1380, 270, T_TROOPER);
    m.thing(860, 1328, 270, T_MORTAR);
    m.thing(1120, 1400, 270, T_TROOPER, MEDHARD);
    m.thing(560, 1400, 0, T_SHELLBOX);
    m.thing(1140, 1330, 0, T_MEDKIT);
    // comms building
    m.thing(720, 1700, 270, T_HUSK);
    m.thing(700, 1620, 270, T_SWARMER);
    m.thing(740, 1640, 270, T_SWARMER);
    m.thing(980, 1640, 270, T_SWARMER, MEDHARD);
    m.thing(980, 1500, 180, T_TROOPER);
    m.thing(700, 1480, 0, T_TROOPER, MEDHARD);
    m.thing(848, 1560, 270, T_DRONE, MEDHARD);
    m.thing(848, 1664, 0, T_BLUECARD);
    m.thing(1000, 1720, 0, T_CELLS);
    m.thing(690, 1720, 0, T_SMALLMED);
    m.thing(980, 1720, 0, T_BACKPACK);
    m.thing(680, 1460, 0, T_LAMP);
    m.thing(1016, 1460, 0, T_LAMP);
    // control room
    m.thing(60, 1590, 270, T_TROOPER);
    m.thing(320, 1590, 270, T_TROOPER);
    m.thing(192, 1450, 90, T_TROOPER, MEDHARD);
    m.thing(192, 1580, 270, T_GUNNER);
    m.thing(300, 1350, 90, T_HUSK, AMBUSH);
    m.thing(100, 1460, 0, T_DRONE, HARD);
    m.thing(340, 1340, 0, T_MEDKIT);
    m.thing(40, 1340, 0, T_SHELLS);
    m.thing(40, 1600, 0, T_COLUMN);
    m.thing(344, 1600, 0, T_COLUMN);

    std::string err;
    if (!m.build(w, "MAP01", err)) fprintf(stderr, "MAP01: %s\n", err.c_str());
}

void map02(WadWriter& w) {
    MapBuilder m;
    // --- A: shaft landing ---
    SectorDef ad = S(0, 128, "FLOOR1", "CEIL1", 160, "METAL2");
    ad.lowerTex = "STEP1";
    int A = m.sector(ad);
    m.rect(A, 0, 0, 320, 256);
    // stairs down to the lava hall (6 steps of 16)
    int StairDoor = door(m, 96, 256, 224, 272, A, -1, "DOOR2");
    int y = 272;
    for (int i = 0; i < 6; ++i) {
        SectorDef st = S(-16 * (i + 1), 128 - 16 * i, "STEPF1", "CEIL2", 152 - i * 4, "STONE2");
        st.lowerTex = "STEP1";
        int s = m.sector(st);
        m.rect(s, 96, y, 224, y + 32);
        if (i == 0) m.between(s, StairDoor, 1);
        y += 32;
    }

    // --- B: lava hall (y 464..912) ---
    SectorDef bd = S(-96, 96, "ROCK1", "CEIL2", 152, "BRICK1");
    bd.special = 17;  // fire flicker
    bd.lowerTex = "STONE2";
    int B = m.sector(bd);
    m.rect(B, -64, 464, 384, 624);
    m.rect(B, 128, 624, 192, 752);  // bridge
    m.rect(B, -64, 752, 384, 912);
    SectorDef lava = S(-120, 96, "LAVA1", "CEIL2", 208, "STONE2");
    lava.special = 16;  // 20% damage
    int LavaW = m.sector(lava), LavaE = m.sector(lava);
    m.rect(LavaW, -64, 624, 128, 752);
    m.rect(LavaE, 192, 624, 384, 752);
    m.pillar(B, 0, 800, 48, 848, "SUPPORT1");
    m.pillar(B, 272, 800, 320, 848, "SUPPORT1");
    (void)LavaW;
    (void)LavaE;

    // --- C: crusher passage (east of the lava hall) ---
    int Cw = m.sector(S(-96, 32, "FLOOR3", "CEIL2", 136, "METAL2"));
    m.rect(Cw, 400, 784, 480, 880);
    door(m, 384, 800, 400, 864, B, Cw, "DOOR1", 1, 1, -96);
    SectorDef cr = S(-96, 32, "FLOOR3", "CEIL2", 120, "METAL2");
    cr.tag = 7;
    cr.lowerTex = "HAZARD1";
    cr.upperTex = "HAZARD1";
    int Crush = m.sector(cr);
    m.rect(Crush, 480, 784, 608, 880);
    m.between(Cw, Crush, 73, 7);  // WR start crusher
    int Ce = m.sector(S(-96, 32, "FLOOR3", "CEIL2", 136, "METAL2"));
    m.rect(Ce, 608, 784, 688, 880);

    // --- D: teleporter chamber ---
    int D = m.sector(S(-96, 128, "FLOOR2", "CEIL1", 168, "TECH2"));
    m.rect(D, 688, 704, 960, 976);
    SectorDef pad = S(-88, 128, "TELEPAD", "LIGHT2", 255, "TECH2");
    pad.lowerTex = "PLAT1";
    int Pad = m.sector(pad);
    m.inset(D, Pad, 792, 808, 856, 872);
    m.between(D, Pad, 97, 9);  // WR teleport
    // ammo nook
    int Dn = m.sector(S(-96, 96, "FLOOR1", "LIGHT1", 200, "METAL1"));
    m.rect(Dn, 960, 800, 1024, 880);

    // --- E: sealed vault (only reachable by teleport) ---
    SectorDef ed = S(0, 224, "FLOOR2", "CEIL1", 176, "TECH1");
    ed.lowerTex = "STEP1";
    int E = m.sector(ed);
    m.rect(E, -128, 1104, 576, 1616);
    SectorDef arrive = S(0, 224, "TELEPAD", "LIGHT1", 224, "TECH1");
    arrive.tag = 9;
    int Arrive = m.sector(arrive);
    m.inset(E, Arrive, 192, 1136, 256, 1200);
    SectorDef raised = S(24, 200, "FLOOR1", "LIGHT1", 200, "TECH1");
    raised.lowerTex = "HAZARD1";
    int Dais = m.sector(raised);
    m.inset(E, Dais, 128, 1408, 320, 1536);
    for (int px : {-32, 448})
        for (int py : {1232, 1440}) m.pillar(E, px, py, px + 64, py + 64, "SUPPORT1");
    // --- F: exit (red keycard) ---
    int F = m.sector(S(0, 128, "EXITF", "LIGHT1", 224, "METAL1"));
    m.rect(F, 160, 1632, 288, 1760);
    door(m, 192, 1616, 256, 1632, E, F, "DOORRED", 28, 1);
    SectorDef ex = S(0, 112, "EXITF", "LIGHT1", 224, "METAL1");
    ex.upperTex = "EXITSIGN";
    ex.noAlign = true;
    int ExitAlc = m.sector(ex);
    m.rect(ExitAlc, 192, 1760, 256, 1776);
    EdgeAttr exsw;
    exsw.mid = "SW1TECH";
    exsw.special = 11;
    m.edge({192, 1776}, {256, 1776}, exsw);

    // --- secret: lava hall west wall hides a cache ---
    SectorDef sec = S(-96, 32, "FLOOR3", "CEIL2", 112, "METAL2");
    sec.special = 9;
    int Sec = m.sector(sec);
    m.rect(Sec, -208, 816, -80, 880);
    int SDoor = door(m, -80, 816, -64, 880, B, Sec, "BRICK1", 1, 1, -96);
    m.between(B, SDoor, 1, 0, ML_SECRET, "BRICK1");

    // --- things ---
    m.thing(160, 40, 90, T_PLAYER1);
    m.thing(160, 200, 90, T_SCATTERGUN);
    m.thing(40, 220, 0, T_SHELLS);
    m.thing(280, 220, 0, T_CLIP);
    m.thing(40, 40, 0, T_LAMP);
    m.thing(280, 40, 0, T_LAMP);
    // lava hall
    m.thing(0, 540, 90, T_TROOPER);
    m.thing(320, 540, 90, T_TROOPER, MEDHARD);
    m.thing(160, 860, 270, T_HUSK);
    m.thing(120, 890, 270, T_SWARMER);
    m.thing(200, 890, 270, T_SWARMER);
    m.thing(330, 880, 270, T_SPITTER);
    m.thing(40, 880, 270, T_TROOPER);
    m.thing(300, 880, 270, T_DRONE, MEDHARD);
    m.thing(160, 690, 0, T_SHARD);
    m.thing(160, 660, 0, T_SHARD);
    m.thing(160, 720, 0, T_SHARD);
    m.thing(350, 500, 0, T_CANISTER);
    m.thing(-30, 500, 0, T_MEDKIT);
    // crusher passage
    m.thing(440, 832, 0, T_HEAVYARMOR, 1);  // easy skill helper
    m.thing(648, 832, 0, T_CELLS);
    m.thing(660, 850, 180, T_LEAPER);
    // teleporter chamber
    m.thing(740, 760, 90, T_TROOPER);
    m.thing(900, 920, 180, T_GUNNER);
    m.thing(760, 920, 270, T_CHARGER, MEDHARD);
    m.thing(900, 760, 180, T_DRONE);
    m.thing(992, 840, 180, T_BIGCELLS);
    m.thing(992, 820, 180, T_PULSERIFLE);
    m.thing(720, 940, 0, T_MEDKIT);
    m.thing(720, 730, 0, T_LAMP);
    m.thing(930, 730, 0, T_LAMP);
    // vault + boss
    m.thing(224, 1168, 90, T_TELEDEST);
    m.thing(224, 1472, 270, T_WARDEN);
    m.thing(224, 1500, 0, T_REDCARD);
    m.thing(-64, 1560, 0, T_MORTAR);
    m.thing(512, 1440, 180, T_LEAPER, MEDHARD);
    m.thing(512, 1560, 0, T_TROOPER, MEDHARD);
    m.thing(-64, 1160, 0, T_MEDKIT);
    m.thing(512, 1160, 0, T_SHELLBOX);
    m.thing(512, 1340, 0, T_CELLS);
    m.thing(-64, 1340, 0, T_BULLETBOX);
    m.thing(0, 1160, 0, T_COLUMN);
    m.thing(448, 1160, 0, T_COLUMN);
    // secret cache
    m.thing(-144, 848, 0, T_OVERCHARGE);
    m.thing(-190, 830, 0, T_SHELLBOX);

    std::string err;
    if (!m.build(w, "MAP02", err)) fprintf(stderr, "MAP02: %s\n", err.c_str());
}


// Boom generalized linedef values used by MAP03 (see src/engine/specials.cpp).
constexpr int GEN_DOOR_D1_FAST_STAY = 0x3C00 | (1 << 5) | (2 << 3) | 6;                  // D1 open-stay, fast
constexpr int GEN_DOOR_DR_SLOW_4S = 0x3C00 | (1 << 8) | (1 << 7) | (1 << 3) | 7;          // DR open-wait(4s)-close, monsters
constexpr int GEN_LOCKED_BLUE_D1 = 0x3800 | (2 << 6) | (1 << 5) | (1 << 3) | 6;          // D1 blue-card open-stay
constexpr int GEN_FLOOR_S1_HNF_CHG = 0x6000 | (1 << 10) | (0 << 7) | (1 << 6) | (1 << 3) | 2;  // S1 up to HnF, change tex, zero special
constexpr int GEN_STAIRS_W1_UP16 = 0x3000 | (1 << 8) | (2 << 6) | (1 << 3) | 0;          // W1 build up, step 16
constexpr int GEN_LIFT_SR_3S = 0x3400 | (0 << 8) | (1 << 6) | (1 << 3) | 3;              // SR lift to LnF, 3 s
constexpr int GEN_LIFT_WR_3S = 0x3400 | (0 << 8) | (1 << 6) | (1 << 3) | 1;              // WR lift to LnF, 3 s
constexpr int GEN_CRUSHER_WR_SILENT_FAST = 0x2F80 | (1 << 6) | (2 << 3) | 1;             // WR silent fast crusher
enum { SEC_DMG5 = 0x20, SEC_DMG10 = 0x40, SEC_SECRET = 0x80, SEC_FRICTION = 0x100, SEC_PUSH = 0x200 };

void map03(WadWriter& w) {
    MapBuilder m;
    auto special = [](int sp, int tag = 0, int flags = 0) {
        EdgeAttr e;
        e.special = sp;
        e.tag = tag;
        e.flags = flags;
        return e;
    };
    // --- A: admissions ---
    SectorDef ad = S(0, 128, "WARDF1", "WARDC1", 144, "WARDTILE");
    ad.special = 1;  // flickering lights
    int A = m.sector(ad);
    m.rect(A, 0, 0, 384, 320);
    // --- B: the corridor that loops once (Boom silent teleport) ---
    SectorDef bd = S(0, 112, "FLESHF1", "WARDC1", 112, "VEINS1");
    SectorDef b1 = bd;
    b1.tag = 10;
    int B1 = m.sector(b1), B2a = m.sector(bd), B2b = m.sector(bd);
    m.rect(B1, 128, 336, 256, 480);
    m.rect(B2a, 128, 480, 256, 800);
    m.rect(B2b, 128, 800, 256, 912);
    m.between(B2a, B2b, 207, 10);  // W1 silent teleport back to the corridor start
    door(m, 160, 320, 224, 336, A, B1, "DOORFLSH", GEN_DOOR_D1_FAST_STAY, GEN_DOOR_D1_FAST_STAY, 0, 128);
    // --- C: ward hall ---
    int C = m.sector(S(0, 192, "WARDF1", "WARDC1", 128, "WARDTILE"));
    m.rect(C, -192, 912, 576, 1424);
    m.pillar(C, 32, 1104, 96, 1168, "FLESH1");
    m.pillar(C, 288, 1104, 352, 1168, "FLESH1");
    EdgeAttr ooze;  // Boom 255: the flesh wall scrolls by its own offsets (oozes downward)
    ooze.mid = "FLESH1";
    ooze.special = 255;
    ooze.yoff = 1;
    ooze.align = false;
    m.edge({128, 912}, {-64, 912}, ooze);
    // secret closet behind the hall's south wall (Boom secret bit)
    SectorDef sec = S(0, 96, "CRYPTF1", "FLESHF2", 104, "BONEWALL");
    sec.special = SEC_SECRET;
    int Secret = m.sector(sec);
    m.rect(Secret, -160, 768, -32, 896);
    int SDoor = door(m, -128, 896, -64, 912, C, Secret, "WARDTILE", 1, 1, 0, 120);
    m.between(C, SDoor, 1, 0, ML_SECRET, "WARDTILE");
    // --- D: observation lab, seen through translucent glass (Boom 260) ---
    int D = m.sector(S(0, 128, "WARDF1", "WARDC1", 176, "WARDTILE"));
    m.rect(D, -512, 1008, -208, 1328);
    door(m, -208, 1040, -192, 1104, D, C, "DOORFLSH", 1, 1, 0, 150);
    SectorDef sill = S(40, 136, "WARDF1", "WARDC1", 150, "WARDTILE");
    sill.lowerTex = "WARDTILE";
    sill.upperTex = "WARDTILE";
    int Sill = m.sector(sill);
    m.rect(Sill, -208, 1136, -192, 1264);
    EdgeAttr glass = special(260, 0, 1);
    glass.mid = "GLASS1";
    glass.align = false;
    m.edge({-192, 1136}, {-192, 1264}, glass);  // hall side
    m.edge({-208, 1264}, {-208, 1136}, glass);  // lab side
    int Alc = m.sector(S(0, 96, "WARDF1", "WARDC1", 176, "WARDTILE"));
    m.rect(Alc, -528, 1136, -512, 1200);
    EdgeAttr eye = special(GEN_FLOOR_S1_HNF_CHG, 20);  // raises the bridge out of the blood
    eye.mid = "SW1FLESH";
    m.edge({-528, 1136}, {-528, 1200}, eye);
    // --- G: cold storage (Boom friction 223, conveyor 253, generalized lift) ---
    // Ceilings are 192 so the 96-high shelf is a ledge the player can drop off (needs 56 headroom).
    SectorDef gd = S(0, 192, "ICE1", "WARDC1", 160, "WARDTILE");
    gd.special = SEC_FRICTION;
    gd.tag = 40;
    int G = m.sector(gd);
    m.loop(G, {{592, 912}, {592, 1360}, {880, 1360}, {880, 1296}, {1040, 1296}, {1040, 912}});
    door(m, 576, 1104, 592, 1168, C, G, "DOORFLSH", 1, 1, 0, 150);
    m.pillar(G, 760, 1040, 940, 1070, "WARDTILE");
    m.edge({760, 1040}, {940, 1040}, special(223, 40));  // line length 180 -> slick ice
    SectorDef belt = S(0, 192, "CONVEY1", "WARDC1", 176, "WARDTILE");
    belt.tag = 41;
    belt.lowerTex = "CONVWALL";
    int Belt = m.sector(belt);
    m.inset(G, Belt, 640, 1120, 704, 1312);
    m.pillar(G, 944, 1120, 976, 1184, "CONVWALL");
    m.edge({976, 1120}, {976, 1184}, special(253, 41));  // conveyor runs north at 2 units/tic
    SectorDef shelf = S(96, 192, "WARDF1", "WARDC1", 200, "WARDTILE");
    shelf.lowerTex = "PLAT1";
    int Shelf = m.sector(shelf);
    m.rect(Shelf, 944, 1296, 1040, 1360);
    SectorDef lg = S(96, 192, "PLATF1", "WARDC1", 200, "PLAT1");
    lg.lowerTex = "PLAT1";
    lg.tag = 42;
    int LiftG = m.sector(lg);
    m.rect(LiftG, 880, 1296, 944, 1360);
    m.between(G, LiftG, GEN_LIFT_SR_3S, 42);
    // --- E: the blood pit (Boom damage bits, generalized floor + stairs) ---
    door(m, 128, 1424, 256, 1440, C, -1, "DOORBLU", GEN_LOCKED_BLUE_D1, 0, 0, 128);
    SectorDef pit = S(-64, 256, "BLOOD1", "FLESHF2", 150, "VEINS1");
    pit.special = SEC_DMG5;
    pit.lowerTex = "VEINS1";
    int PitW = m.sector(pit), PitE1 = m.sector(pit), PitE2 = m.sector(pit);
    m.loop(PitW, {{-64, 1440}, {-64, 1664}, {0, 1664}, {0, 1760}, {128, 1760}, {128, 1440}});
    // Bone steps out of the west pit, so it can always be left (also once the bridge is up).
    for (int i = 0; i < 3; ++i) {
        SectorDef ws = S(-48 + 16 * i, 256, "CRYPTF1", "FLESHF2", 150, "VEINS1");
        ws.lowerTex = "BONEWALL";
        m.rect(m.sector(ws), -64, 1664 + 32 * i, 0, 1696 + 32 * i);
    }
    m.rect(PitE1, 256, 1440, 448, 1600);
    m.rect(PitE2, 256, 1600, 448, 1632);
    m.between(PitE1, PitE2, GEN_STAIRS_W1_UP16, 21);
    SectorDef br = pit;
    br.tag = 20;
    br.lowerTex = "BONEWALL";
    int Bridge = m.sector(br);
    m.rect(Bridge, 128, 1440, 256, 1760);
    int prevStep = PitE2;
    for (int i = 0; i < 4; ++i) {
        SectorDef st = S(-64, 256, "BLOOD1", "FLESHF2", 150, "VEINS1");
        st.lowerTex = "BONEWALL";
        if (i == 0) st.tag = 21;
        int sId = m.sector(st);
        m.rect(sId, 256, 1632 + 32 * i, 448, 1664 + 32 * i);
        m.between(prevStep, sId, 0);  // orient lines so the stair chain runs north
        m.between(Bridge, sId, 0);
        prevStep = sId;
    }
    SectorDef land = S(0, 256, "CRYPTF1", "FLESHF2", 136, "CRYPT1");
    land.lowerTex = "CRYPT1";
    int N = m.sector(land);
    m.rect(N, -64, 1760, 448, 1824);
    // --- F: crypt (Boom light transfer 213) ---
    int F = m.sector(S(0, 176, "CRYPTF1", "FLESHF2", 96, "CRYPT1"));
    m.rect(F, -64, 1840, 448, 2224);
    door(m, 128, 1824, 256, 1840, N, F, "DOORFLSH", GEN_DOOR_DR_SLOW_4S, GEN_DOOR_DR_SLOW_4S, 0, 104);
    SectorDef fung = S(0, 176, "GLOWF1", "FLESHF2", 96, "CRYPT1");
    fung.tag = 30;
    int Fungus = m.sector(fung);
    m.inset(F, Fungus, 64, 1968, 320, 2096);
    int Niche = m.sector(S(0, 112, "CRYPTF1", "FLESHF2", 240, "CRYPT1"));
    m.rect(Niche, 160, 2224, 224, 2240);
    EdgeAttr lit = special(213, 30);  // fungus floor takes the niche's bright light
    lit.mid = "CRYPT1";
    m.edge({160, 2240}, {224, 2240}, lit);
    // --- H: wind-swept bridge under a red sky (Boom 224 wind, MBF 271 sky transfer) ---
    SectorDef hp = S(0, 192, "CRYPTF1", "F_SKY1", 176, "STONE1");
    hp.tag = 50;
    hp.lowerTex = "STONE1";
    int HW = m.sector(hp), HE = m.sector(hp);
    m.rect(HW, 464, 1840, 560, 2224);
    m.rect(HE, 880, 1840, 976, 2224);
    door(m, 448, 1984, 464, 2080, F, HW, "DOORFLSH", 1, 1, 0, 140);
    SectorDef chasm = S(-128, 192, "BLOOD1", "F_SKY1", 176, "STONE1");
    chasm.tag = 50;
    chasm.special = SEC_DMG10;
    int ChS = m.sector(chasm), ChN = m.sector(chasm);
    m.loop(ChS, {{560, 1840}, {560, 2000}, {880, 2000}, {880, 1904}, {816, 1904}, {816, 1840}});
    m.loop(ChN, {{560, 2048}, {560, 2224}, {816, 2224}, {816, 2160}, {880, 2160}, {880, 2048}});
    SectorDef hb = S(0, 192, "WARDF1", "F_SKY1", 176, "STONE1");
    hb.tag = 50;
    hb.special = SEC_PUSH;
    hb.lowerTex = "BONEWALL";
    int HB = m.sector(hb);
    m.rect(HB, 560, 2000, 880, 2048);
    SectorDef lf = S(0, 112, "PLATF1", "WARDC1", 176, "CAGE1");
    lf.tag = 52;
    lf.lowerTex = "PLAT1";
    lf.upperTex = "STONE1";
    int LiftH = m.sector(lf);
    m.rect(LiftH, 816, 1840, 880, 1904);
    m.between(ChS, LiftH, GEN_LIFT_SR_3S, 52);
    m.between(HE, LiftH, GEN_LIFT_WR_3S, 52);
    // The north half of the chasm gets its own lift: falling off either side of the bridge is survivable.
    lf.tag = 53;
    int LiftN = m.sector(lf);
    m.rect(LiftN, 816, 2160, 880, 2224);
    m.between(ChN, LiftN, GEN_LIFT_SR_3S, 53);
    m.between(HE, LiftN, GEN_LIFT_WR_3S, 53);
    m.pillar(HW, 496, 2160, 528, 2208, "BONEWALL");
    m.edge({496, 2208}, {496, 2160}, special(224, 50));  // wind blowing south, off the bridge
    EdgeAttr skyt = special(271, 50);
    skyt.upper = "SKYRED";
    skyt.mid = "STONE1";
    m.edge({464, 2224}, {560, 2224}, skyt);
    // --- crusher passage (generalized silent crusher) ---
    int CPDoor = door(m, 976, 1984, 992, 2080, HE, -1, "DOORFLSH", 1, 0, 0, 140);
    SectorDef cp = S(0, 96, "CRYPTF1", "FLESHF2", 112, "BONEWALL");
    int CP1 = m.sector(cp);
    cp.tag = 60;
    cp.upperTex = "BONEWALL";
    int CP2 = m.sector(cp);
    m.rect(CP1, 992, 1984, 1024, 2080);
    m.rect(CP2, 1024, 2000, 1120, 2064);
    m.between(CP1, CPDoor, 1);  // open the door from the passage side too
    m.between(CP1, CP2, GEN_CRUSHER_WR_SILENT_FAST, 60);
    // --- I: ritual chamber (boss; shoot the eye to exit: Boom 197) ---
    SectorDef id = S(0, 256, "FLESHF1", "FLESHF2", 160, "FLESH1");
    id.special = 8;  // glowing light
    int I = m.sector(id);
    m.rect(I, 1136, 1840, 1648, 2352);
    door(m, 1120, 2000, 1136, 2064, CP2, I, "DOORFLSH", 1, 1, 0, 140);
    SectorDef rc = S(8, 256, "RUNEF1", "FLESHF2", 224, "FLESH1");
    rc.lowerTex = "FLESH2";
    int Rune = m.sector(rc);
    m.inset(I, Rune, 1328, 2032, 1456, 2160);
    m.pillar(I, 1360, 2272, 1424, 2336, "BONEWALL");
    EdgeAttr exitEye = special(197);
    exitEye.mid = "SW1FLESH";
    exitEye.align = false;
    m.edge({1360, 2272}, {1424, 2272}, exitEye);
    (void)Secret; (void)Sill; (void)Alc; (void)Belt; (void)Shelf; (void)PitW; (void)Fungus; (void)Niche;
    (void)ChN; (void)HB; (void)Rune; (void)B1; (void)B2b;

    // --- things ---
    m.thing(192, 40, 90, T_PLAYER1);
    m.thing(60, 280, 0, T_SHELLS);
    m.thing(330, 280, 0, T_VIAL);
    m.thing(330, 250, 0, T_VIAL);
    m.thing(40, 40, 0, T_LAMP);
    m.thing(344, 40, 0, T_LAMP);
    m.thing(192, 420, 90, T_TELEDEST);
    m.thing(192, 360, 270, T_HOLLOWMAN, AMBUSH);   // waiting where the corridor loops back
    m.thing(192, 700, 270, T_WRETCH);
    // ward hall
    m.thing(-100, 1300, 270, T_WRETCH);
    m.thing(480, 1300, 270, T_WRETCH);
    m.thing(192, 1340, 270, T_MARIONETTE);
    m.thing(450, 1000, 180, T_WRETCH, MEDHARD);
    m.thing(-150, 960, 0, T_MEDKIT);
    m.thing(520, 960, 0, T_SHELLS);
    m.thing(192, 1250, 0, T_SCATTERGUN);
    m.thing(-96, 832, 0, T_OVERCHARGE);   // secret
    m.thing(-128, 800, 0, T_SHELLBOX);
    // lab
    m.thing(-440, 1280, 0, T_BLUECARD);
    m.thing(-300, 1080, 90, T_SPITTER);
    m.thing(-460, 1060, 0, T_SPITTER, MEDHARD);
    m.thing(-360, 1300, 270, T_MARIONETTE, HARD);
    m.thing(-480, 1300, 0, T_MEDKIT);
    // cold storage
    m.thing(672, 1150, 90, T_LIGHTARMOR);
    for (auto p : {std::pair<int, int>{820, 960}, {900, 980}, {980, 1000}, {840, 1200}}) m.thing(p.first, p.second, 180, T_BROOD);
    m.thing(1000, 1100, 180, T_LEAPER);
    m.thing(992, 1330, 270, T_PULSERIFLE);
    m.thing(1020, 1310, 0, T_CELLS);
    m.thing(960, 1310, 0, T_CELLS);
    // blood pit and landing
    m.thing(30, 1600, 0, T_WRETCH);
    m.thing(350, 1500, 180, T_WRETCH);
    m.thing(192, 1600, 270, T_SHROUD);
    m.thing(0, 1790, 270, T_MARIONETTE);
    m.thing(400, 1790, 270, T_SHROUD, MEDHARD);
    m.thing(-40, 1790, 0, T_MEDKIT);
    // crypt
    m.thing(192, 2160, 270, T_BROODMOTHER);
    m.thing(100, 2000, 270, T_BROOD);
    m.thing(280, 2000, 270, T_BROOD);
    m.thing(20, 2180, 270, T_SHROUD);
    m.thing(400, 1900, 180, T_HOLLOWMAN, MEDHARD);
    m.thing(-30, 1880, 0, T_CELLS);
    m.thing(420, 2200, 0, T_SHELLBOX);
    // wind bridge
    m.thing(700, 1900, 90, T_SWARMER);
    m.thing(760, 2150, 270, T_SWARMER);
    m.thing(820, 2160, 270, T_SWARMER, MEDHARD);
    m.thing(928, 2150, 180, T_MORTAR);
    m.thing(500, 1880, 0, T_MEDKIT);
    m.thing(930, 1880, 0, T_HEAVYARMOR);
    // ritual chamber
    m.thing(1392, 2230, 270, T_ABOMINATION);
    m.thing(1200, 2300, 270, T_HOLLOWMAN);
    m.thing(1580, 2300, 270, T_HOLLOWMAN, MEDHARD);
    m.thing(1250, 1900, 90, T_MARIONETTE);
    m.thing(1540, 1900, 90, T_WRETCH);
    m.thing(1500, 2000, 90, T_WRETCH, MEDHARD);
    m.thing(1170, 1880, 0, T_BIGCELLS);
    m.thing(1610, 1880, 0, T_SHELLBOX);
    m.thing(1170, 2320, 0, T_MEDKIT);
    m.thing(1610, 2320, 0, T_MEDKIT);

    std::string err;
    if (!m.build(w, "MAP03", err)) fprintf(stderr, "MAP03: %s\n", err.c_str());
}

}  // namespace

void genMaps(WadWriter& w) {
    map01(w);
    map02(w);
    map03(w);
}
