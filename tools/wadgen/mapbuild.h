// Polygon-based map builder: sectors are described as closed loops (holes allowed);
// shared edges become two-sided lines automatically (T-junctions are split),
// textures are assigned from sector defaults, and BSP nodes / blockmap / reject
// are built with the common node builder.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "../../src/common/wad.h"

struct Pt {
    int x, y;
    bool operator<(const Pt& o) const { return x != o.x ? x < o.x : y < o.y; }
    bool operator==(const Pt& o) const { return x == o.x && y == o.y; }
};

struct SectorDef {
    int floor = 0, ceil = 128;
    std::string floorTex = "FLOOR1", ceilTex = "CEIL1";
    int light = 160, special = 0, tag = 0;
    std::string wallTex = "METAL1";  // one-sided walls (and fallback)
    std::string upperTex;            // shown on neighbours' upper walls facing this sector (doors!)
    std::string lowerTex;            // shown on neighbours' lower walls facing this sector (steps, ledges)
    int wallFlags = 0;               // line flags for this sector's one-sided walls
    bool noAlign = false;            // textures facing this sector start at the line start (doors)
};

struct EdgeAttr {
    std::string mid, upper, lower;
    int special = 0, tag = 0, flags = 0;
    int xoff = 0, yoff = 0;
    bool align = true;
};

class MapBuilder {
public:
    int sector(const SectorDef& d);
    void loop(int sec, std::vector<Pt> pts);                                // outer boundary
    void hole(int sec, std::vector<Pt> pts, const std::string& tex = "");   // inner boundary
    void rect(int sec, int x1, int y1, int x2, int y2);
    void inset(int outer, int inner, int x1, int y1, int x2, int y2);
    void pillar(int sec, int x1, int y1, int x2, int y2, const std::string& tex);
    void edge(Pt a, Pt b, const EdgeAttr& at);  // attributes for directed loop edge a->b
    void between(int frontSec, int backSec, int special, int tag = 0, int flags = 0, const std::string& upper = "");
    void thing(int x, int y, int angle, int type, int flags = 7);
    bool build(WadWriter& w, const std::string& name, std::string& err);

    std::vector<SectorDef> sectors;

private:
    struct Loop {
        int sec;
        std::vector<Pt> pts;
        EdgeAttr attr;
        bool hasAttr;
    };
    struct Rule {
        int a, b, special, tag, flags;
        std::string upper;
    };
    struct Thing {
        int x, y, angle, type, flags;
    };
    std::vector<Loop> loops_;
    std::map<std::pair<Pt, Pt>, EdgeAttr> edgeAttrs_;
    std::vector<Rule> rules_;
    std::vector<Thing> things_;
};
