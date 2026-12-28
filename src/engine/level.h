// Map geometry loaded from the classic WAD map lumps, plus geometric queries.
#pragma once
#include <cmath>
#include <string>
#include <vector>

struct Actor;
struct Thinker;
struct Line;

enum { BOXTOP, BOXBOTTOM, BOXLEFT, BOXRIGHT };

enum LineFlags {
    ML_BLOCKING = 1,
    ML_BLOCKMONSTERS = 2,
    ML_TWOSIDED = 4,
    ML_DONTPEGTOP = 8,
    ML_DONTPEGBOTTOM = 16,
    ML_SECRET = 32,
    ML_SOUNDBLOCK = 64,
    ML_DONTDRAW = 128,
    ML_MAPPED = 256,
};

struct Vertex {
    double x, y;
};

struct Sector {
    double floorH = 0, ceilH = 0;
    int floorPic = 0, ceilPic = 0;
    int light = 0, special = 0, tag = 0;
    std::vector<Line*> lines;
    Actor* thingList = nullptr;
    Thinker* floorData = nullptr;
    Thinker* ceilingData = nullptr;
    Thinker* lightData = nullptr;
    int validCount = 0;
    int renderValid = 0;
    Actor* soundTarget = nullptr;
    int soundTraversed = 0;
    double bbox[4] = {};
    double soundX = 0, soundY = 0;
    int index = 0;
    // Boom/MBF extensions
    double floorXOff = 0, floorYOff = 0, ceilXOff = 0, ceilYOff = 0;  // scrolling flats
    double friction = 0.90625, moveFactor = 1.0;                      // ice / mud (linedef 223)
    Sector* floorLightSec = nullptr;  // linedef 213: floor lit like another sector
    Sector* ceilLightSec = nullptr;   // linedef 261
    Line* skyLine = nullptr;          // MBF 271/272: sky texture taken from this line
    bool skyFlip = false;
};

struct Side {
    double xoff = 0, yoff = 0;
    int topTex = 0, bottomTex = 0, midTex = 0;
    Sector* sector = nullptr;
};

struct Line {
    Vertex* v1 = nullptr;
    Vertex* v2 = nullptr;
    double dx = 0, dy = 0;
    int flags = 0, special = 0, tag = 0;
    int sidenum[2] = {-1, -1};
    Sector* front = nullptr;
    Sector* back = nullptr;
    double bbox[4] = {};
    int validCount = 0;
    int index = 0;
    bool translucent = false;  // Boom 260: mid texture drawn 50% translucent
};

struct Seg {
    Vertex* v1 = nullptr;
    Vertex* v2 = nullptr;
    double offset = 0, length = 0;
    Side* side = nullptr;
    Line* line = nullptr;
    Sector* front = nullptr;
    Sector* back = nullptr;
};

struct SubSector {
    Sector* sector = nullptr;
    int numSegs = 0, firstSeg = 0;
};

struct Node {
    double x, y, dx, dy;
    double bbox[2][4];
    int child[2];
};

struct MapThing {
    int x, y, angle, type, flags;
};

constexpr int NF_SUBSECTOR = 0x8000;

class Level {
public:
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<Sector> sectors;
    std::vector<Side> sides;
    std::vector<Line> lines;
    std::vector<Seg> segs;
    std::vector<SubSector> subsectors;
    std::vector<Node> nodes;
    std::vector<MapThing> things;

    int bmapOrgX = 0, bmapOrgY = 0, bmapW = 0, bmapH = 0;
    std::vector<std::vector<int>> blockLines;
    std::vector<uint8_t> reject;
    int validCount = 1;

    bool load(const std::string& mapName, std::string& err);
    const SubSector* pointInSubsector(double x, double y) const;
    Sector* sectorAt(double x, double y) const { return pointInSubsector(x, y)->sector; }
    bool rejectBlocks(const Sector* a, const Sector* b) const;
    // Calls f(Line*) for each line in blockmap cell (bx,by); stops early if f returns false.
    template <typename F>
    bool blockLines_(int bx, int by, F f) {
        if (bx < 0 || by < 0 || bx >= bmapW || by >= bmapH) return true;
        for (int li : blockLines[(size_t)by * bmapW + bx]) {
            Line* l = &lines[li];
            if (l->validCount == validCount) continue;
            l->validCount = validCount;
            if (!f(l)) return false;
        }
        return true;
    }
    int blockX(double x) const { return (int)std::floor((x - bmapOrgX) / 128.0); }
    int blockY(double y) const { return (int)std::floor((y - bmapOrgY) / 128.0); }
};

extern Level g_level;

// 0 = front (right) side, 1 = back side
int pointOnLineSide(double x, double y, const Line* l);
int pointOnSegSide(double x, double y, const Seg* s);
// 0/1 if the box is entirely on one side, -1 if it crosses the line
int boxOnLineSide(const double box[4], const Line* l);

struct Opening {
    double top, bottom, range, lowfloor;
};
Opening lineOpening(const Line* l);

bool isSkyFlat(int pic);
Sector* getNextSector(const Line* l, const Sector* s);
