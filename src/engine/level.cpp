#include "level.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

#include "../common/nodebuild.h"
#include "defs.h"
#include "gfx.h"

Level g_level;

static const char* kMapLumps[] = {"THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS",
                                  "SSECTORS", "NODES", "SECTORS", "REJECT", "BLOCKMAP"};

bool isSkyFlat(int pic) { return pic == g_gfx.skyFlat && pic >= 0; }

bool Level::load(const std::string& mapName, std::string& err) {
    *this = Level();
    name = toLumpName(mapName);
    int marker = g_wad.find(name);
    if (marker < 0) {
        err = "map " + name + " not found";
        return false;
    }
    int lumpIdx[10];
    for (int i = 0; i < 10; ++i) {
        lumpIdx[i] = -1;
        for (int k = marker + 1; k < g_wad.count() && k <= marker + 12; ++k) {
            if (g_wad.name(k) == kMapLumps[i]) {
                lumpIdx[i] = k;
                break;
            }
        }
    }
    enum { THINGS, LINEDEFS, SIDEDEFS, VERTEXES, SEGS, SSECTORS, NODES, SECTORS, REJECT, BLOCKMAP };
    for (int need : {THINGS, LINEDEFS, SIDEDEFS, VERTEXES, SECTORS}) {
        if (lumpIdx[need] < 0) {
            err = "map " + name + " is missing " + kMapLumps[need];
            return false;
        }
    }
    auto lumpData = [&](int which, size_t& n, size_t recSize) -> const uint8_t* {
        int l = lumpIdx[which];
        n = l < 0 ? 0 : g_wad.size(l) / recSize;
        return l < 0 ? nullptr : g_wad.data(l);
    };
    size_t n;
    const uint8_t* d;

    d = lumpData(VERTEXES, n, 4);
    vertices.resize(n);
    for (size_t i = 0; i < n; ++i) vertices[i] = {(double)rd16(d + i * 4), (double)rd16(d + i * 4 + 2)};

    std::set<std::string> missing;
    d = lumpData(SECTORS, n, 26);
    sectors.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* s = d + i * 26;
        Sector& sec = sectors[i];
        sec.floorH = rd16(s);
        sec.ceilH = rd16(s + 2);
        std::string fp = readName8(s + 4), cp = readName8(s + 12);
        sec.floorPic = g_gfx.flatNum(fp);
        sec.ceilPic = g_gfx.flatNum(cp);
        if (sec.floorPic < 0) { missing.insert(fp); sec.floorPic = 0; }
        if (sec.ceilPic < 0) { missing.insert(cp); sec.ceilPic = 0; }
        sec.light = rd16(s + 20);
        sec.special = rd16(s + 22);
        sec.tag = rd16(s + 24);
        sec.index = (int)i;
    }

    d = lumpData(SIDEDEFS, n, 30);
    sides.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* s = d + i * 30;
        Side& sd = sides[i];
        sd.xoff = rd16(s);
        sd.yoff = rd16(s + 2);
        int* texs[3] = {&sd.topTex, &sd.bottomTex, &sd.midTex};
        for (int t = 0; t < 3; ++t) {
            std::string tn = readName8(s + 4 + t * 8);
            int num = g_gfx.textureNum(tn);
            if (num < 0) { missing.insert(tn); num = 0; }
            *texs[t] = num;
        }
        int sec = rdu16(s + 28);
        sd.sector = &sectors[sec < (int)sectors.size() ? sec : 0];
    }

    d = lumpData(LINEDEFS, n, 14);
    lines.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* s = d + i * 14;
        Line& l = lines[i];
        int v1 = rdu16(s), v2 = rdu16(s + 2);
        if (v1 >= (int)vertices.size()) v1 = 0;
        if (v2 >= (int)vertices.size()) v2 = 0;
        l.v1 = &vertices[v1];
        l.v2 = &vertices[v2];
        l.flags = rdu16(s + 4);
        l.special = rd16(s + 6);
        l.tag = rd16(s + 8);
        int s0 = rdu16(s + 10), s1 = rdu16(s + 12);
        l.sidenum[0] = (s0 == 0xFFFF || s0 >= (int)sides.size()) ? -1 : s0;
        l.sidenum[1] = (s1 == 0xFFFF || s1 >= (int)sides.size()) ? -1 : s1;
        if (l.sidenum[0] < 0 && l.sidenum[1] >= 0) std::swap(l.sidenum[0], l.sidenum[1]);
        l.dx = l.v2->x - l.v1->x;
        l.dy = l.v2->y - l.v1->y;
        l.bbox[BOXLEFT] = std::min(l.v1->x, l.v2->x);
        l.bbox[BOXRIGHT] = std::max(l.v1->x, l.v2->x);
        l.bbox[BOXBOTTOM] = std::min(l.v1->y, l.v2->y);
        l.bbox[BOXTOP] = std::max(l.v1->y, l.v2->y);
        l.front = l.sidenum[0] >= 0 ? sides[l.sidenum[0]].sector : &sectors[0];
        l.back = l.sidenum[1] >= 0 ? sides[l.sidenum[1]].sector : nullptr;
        if (!l.back) l.flags &= ~ML_TWOSIDED;
        l.index = (int)i;
    }

    d = lumpData(THINGS, n, 10);
    things.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* s = d + i * 10;
        things[i] = {rd16(s), rd16(s + 2), rd16(s + 4), rd16(s + 6), rd16(s + 8)};
    }

    // --- BSP: use the map's nodes, or build them when absent ---
    size_t nsegs = 0, nss = 0, nnodes = 0;
    const uint8_t* segd = lumpData(SEGS, nsegs, 12);
    const uint8_t* ssd = lumpData(SSECTORS, nss, 4);
    const uint8_t* nd = lumpData(NODES, nnodes, 28);
    bool haveNodes = nsegs > 0 && nss > 0 && (nnodes > 0 || nss == 1);
    if (lumpIdx[NODES] >= 0 && g_wad.size(lumpIdx[NODES]) >= 4 && !memcmp(g_wad.data(lumpIdx[NODES]), "XNOD", 4))
        haveNodes = false;
    struct RawSeg { int v1, v2, line, dir, offset; };
    std::vector<RawSeg> rawSegs;
    std::vector<std::pair<int, int>> rawSS;
    std::vector<Node> rawNodes;
    if (haveNodes) {
        for (size_t i = 0; i < nsegs; ++i) {
            const uint8_t* s = segd + i * 12;
            rawSegs.push_back({rdu16(s), rdu16(s + 2), rdu16(s + 6), rd16(s + 8), rd16(s + 10)});
        }
        for (size_t i = 0; i < nss; ++i) rawSS.push_back({rdu16(ssd + i * 4), rdu16(ssd + i * 4 + 2)});
        for (size_t i = 0; i < nnodes; ++i) {
            const uint8_t* s = nd + i * 28;
            Node nn;
            nn.x = rd16(s);
            nn.y = rd16(s + 2);
            nn.dx = rd16(s + 4);
            nn.dy = rd16(s + 6);
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < 4; ++k) nn.bbox[c][k] = rd16(s + 8 + c * 8 + k * 2);
            nn.child[0] = rdu16(s + 24);
            nn.child[1] = rdu16(s + 26);
            rawNodes.push_back(nn);
        }
    } else {
        logMsg("level: %s has no usable nodes, building them\n", name.c_str());
        nb::Input in;
        for (auto& v : vertices) in.vertices.push_back({(int)v.x, (int)v.y});
        for (auto& l : lines)
            in.lines.push_back({(int)(l.v1 - &vertices[0]), (int)(l.v2 - &vertices[0]), {l.sidenum[0], l.sidenum[1]}});
        for (auto& s : sides) in.sideSector.push_back(s.sector->index);
        nb::Output out;
        std::string nerr;
        if (!nb::buildNodes(in, out, &nerr)) {
            err = "node build failed: " + nerr;
            return false;
        }
        // Vertices may have grown: re-point lines after resizing.
        std::vector<int> v1i, v2i;
        for (auto& l : lines) { v1i.push_back((int)(l.v1 - &vertices[0])); v2i.push_back((int)(l.v2 - &vertices[0])); }
        vertices.clear();
        for (auto& v : out.vertices) vertices.push_back({(double)v.x, (double)v.y});
        for (size_t i = 0; i < lines.size(); ++i) { lines[i].v1 = &vertices[v1i[i]]; lines[i].v2 = &vertices[v2i[i]]; }
        for (auto& s : out.segs) rawSegs.push_back({s.v1, s.v2, s.line, s.dir, s.offset});
        for (auto& s : out.subsectors) rawSS.push_back({s.numSegs, s.firstSeg});
        for (auto& nn : out.nodes) {
            Node x;
            x.x = nn.x; x.y = nn.y; x.dx = nn.dx; x.dy = nn.dy;
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < 4; ++k) x.bbox[c][k] = nn.bbox[c][k];
            x.child[0] = nn.child[0];
            x.child[1] = nn.child[1];
            rawNodes.push_back(x);
        }
    }
    segs.resize(rawSegs.size());
    for (size_t i = 0; i < rawSegs.size(); ++i) {
        const RawSeg& r = rawSegs[i];
        Seg& s = segs[i];
        s.v1 = &vertices[r.v1 < (int)vertices.size() ? r.v1 : 0];
        s.v2 = &vertices[r.v2 < (int)vertices.size() ? r.v2 : 0];
        s.line = &lines[r.line < (int)lines.size() ? r.line : 0];
        int dir = r.dir ? 1 : 0;
        int sn = s.line->sidenum[dir];
        if (sn < 0) sn = s.line->sidenum[0];
        s.side = &sides[sn < 0 ? 0 : sn];
        s.front = s.side->sector;
        int bn = s.line->sidenum[dir ^ 1];
        s.back = (bn >= 0 && s.line->back) ? sides[bn].sector : nullptr;
        s.offset = r.offset;
        s.length = std::hypot(s.v2->x - s.v1->x, s.v2->y - s.v1->y);
    }
    subsectors.resize(rawSS.size());
    for (size_t i = 0; i < rawSS.size(); ++i) {
        subsectors[i].numSegs = rawSS[i].first;
        subsectors[i].firstSeg = rawSS[i].second;
        if (subsectors[i].firstSeg >= (int)segs.size()) subsectors[i].numSegs = 0;
        if (subsectors[i].firstSeg + subsectors[i].numSegs > (int)segs.size())
            subsectors[i].numSegs = (int)segs.size() - subsectors[i].firstSeg;
        subsectors[i].sector = subsectors[i].numSegs > 0 ? segs[subsectors[i].firstSeg].front : &sectors[0];
    }
    nodes = rawNodes;

    // --- blockmap ---
    std::vector<uint8_t> bm;
    if (lumpIdx[BLOCKMAP] >= 0 && g_wad.size(lumpIdx[BLOCKMAP]) >= 8) {
        bm = g_wad.read(lumpIdx[BLOCKMAP]);
    } else {
        std::vector<nb::Vertex> vv;
        for (auto& v : vertices) vv.push_back({(int)v.x, (int)v.y});
        std::vector<nb::Line> ll;
        for (auto& l : lines) ll.push_back({(int)(l.v1 - &vertices[0]), (int)(l.v2 - &vertices[0]), {l.sidenum[0], l.sidenum[1]}});
        bm = nb::buildBlockmap(vv, ll);
    }
    bmapOrgX = rd16(bm.data());
    bmapOrgY = rd16(bm.data() + 2);
    bmapW = rd16(bm.data() + 4);
    bmapH = rd16(bm.data() + 6);
    blockLines.assign((size_t)bmapW * bmapH, {});
    size_t words = bm.size() / 2;
    for (int i = 0; i < bmapW * bmapH; ++i) {
        if (4 + (size_t)i >= words) break;
        size_t ofs = rdu16(bm.data() + 8 + i * 2);
        std::vector<int>& list = blockLines[i];
        for (size_t w = ofs; w < words; ++w) {
            int v = rd16(bm.data() + w * 2);
            if (v == -1) break;
            if (v >= 0 && v < (int)lines.size() && std::find(list.begin(), list.end(), v) == list.end())
                list.push_back(v);
        }
    }

    // --- reject ---
    size_t rejNeed = (sectors.size() * sectors.size() + 7) / 8;
    if (lumpIdx[REJECT] >= 0 && g_wad.size(lumpIdx[REJECT]) >= rejNeed) reject = g_wad.read(lumpIdx[REJECT]);

    // --- sector line lists, bounding boxes, sound origins ---
    for (auto& s : sectors) {
        s.bbox[BOXTOP] = s.bbox[BOXRIGHT] = -1e9;
        s.bbox[BOXBOTTOM] = s.bbox[BOXLEFT] = 1e9;
    }
    for (auto& l : lines) {
        for (Sector* s : {l.front, l.back}) {
            if (!s) continue;
            if (std::find(s->lines.begin(), s->lines.end(), &l) == s->lines.end()) s->lines.push_back(&l);
            for (Vertex* v : {l.v1, l.v2}) {
                s->bbox[BOXLEFT] = std::min(s->bbox[BOXLEFT], v->x);
                s->bbox[BOXRIGHT] = std::max(s->bbox[BOXRIGHT], v->x);
                s->bbox[BOXBOTTOM] = std::min(s->bbox[BOXBOTTOM], v->y);
                s->bbox[BOXTOP] = std::max(s->bbox[BOXTOP], v->y);
            }
        }
    }
    for (auto& s : sectors) {
        s.soundX = (s.bbox[BOXLEFT] + s.bbox[BOXRIGHT]) / 2;
        s.soundY = (s.bbox[BOXBOTTOM] + s.bbox[BOXTOP]) / 2;
    }
    for (auto& m : missing)
        if (!m.empty() && m != "-") logMsg("level: unknown texture/flat '%s'\n", m.c_str());
    logMsg("level: %s: %zu vertices, %zu lines, %zu sectors, %zu things, %zu nodes\n", name.c_str(),
           vertices.size(), lines.size(), sectors.size(), things.size(), nodes.size());
    return true;
}

const SubSector* Level::pointInSubsector(double x, double y) const {
    if (nodes.empty()) return &subsectors[0];
    int n = (int)nodes.size() - 1;
    while (!(n & NF_SUBSECTOR)) {
        const Node& nd = nodes[n];
        int side = ((y - nd.y) * nd.dx < nd.dy * (x - nd.x)) ? 0 : 1;
        n = nd.child[side];
    }
    int ss = n & ~NF_SUBSECTOR;
    if (ss >= (int)subsectors.size()) ss = 0;
    return &subsectors[ss];
}

bool Level::rejectBlocks(const Sector* a, const Sector* b) const {
    if (reject.empty()) return false;
    size_t bit = (size_t)a->index * sectors.size() + b->index;
    return (reject[bit >> 3] & (1 << (bit & 7))) != 0;
}

int pointOnLineSide(double x, double y, const Line* l) {
    double left = l->dy * (x - l->v1->x);
    double right = (y - l->v1->y) * l->dx;
    return right < left ? 0 : 1;
}

int pointOnSegSide(double x, double y, const Seg* s) {
    double dx = s->v2->x - s->v1->x, dy = s->v2->y - s->v1->y;
    double left = dy * (x - s->v1->x);
    double right = (y - s->v1->y) * dx;
    return right < left ? 0 : 1;
}

int boxOnLineSide(const double box[4], const Line* l) {
    int p1, p2;
    if (l->dy == 0) {
        p1 = box[BOXTOP] > l->v1->y;
        p2 = box[BOXBOTTOM] > l->v1->y;
        if (l->dx < 0) { p1 ^= 1; p2 ^= 1; }
    } else if (l->dx == 0) {
        p1 = box[BOXRIGHT] < l->v1->x;
        p2 = box[BOXLEFT] < l->v1->x;
        if (l->dy < 0) { p1 ^= 1; p2 ^= 1; }
    } else if ((l->dy > 0) == (l->dx > 0)) {
        p1 = pointOnLineSide(box[BOXLEFT], box[BOXTOP], l);
        p2 = pointOnLineSide(box[BOXRIGHT], box[BOXBOTTOM], l);
    } else {
        p1 = pointOnLineSide(box[BOXRIGHT], box[BOXTOP], l);
        p2 = pointOnLineSide(box[BOXLEFT], box[BOXBOTTOM], l);
    }
    return p1 == p2 ? p1 : -1;
}

Opening lineOpening(const Line* l) {
    Opening o{0, 0, 0, 0};
    if (!l->back) return o;
    const Sector* f = l->front;
    const Sector* b = l->back;
    o.top = std::min(f->ceilH, b->ceilH);
    if (f->floorH > b->floorH) {
        o.bottom = f->floorH;
        o.lowfloor = b->floorH;
    } else {
        o.bottom = b->floorH;
        o.lowfloor = f->floorH;
    }
    o.range = o.top - o.bottom;
    return o;
}

Sector* getNextSector(const Line* l, const Sector* s) {
    if (!l->back) return nullptr;
    return l->front == s ? l->back : l->front;
}
