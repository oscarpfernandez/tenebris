#include "mapbuild.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "../../src/common/nodebuild.h"

namespace {

long long area2(const std::vector<Pt>& p) {
    long long s = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Pt& a = p[i];
        const Pt& b = p[(i + 1) % p.size()];
        s += (long long)a.x * b.y - (long long)b.x * a.y;
    }
    return s;  // > 0 counter-clockwise (y up)
}

struct Edge {
    Pt a, b;
    int sec;
    EdgeAttr attr;
    bool hasAttr;
    bool used = false;
};

}  // namespace

int MapBuilder::sector(const SectorDef& d) {
    sectors.push_back(d);
    return (int)sectors.size() - 1;
}

void MapBuilder::loop(int sec, std::vector<Pt> pts) {
    if (area2(pts) > 0) std::reverse(pts.begin(), pts.end());  // make clockwise
    loops_.push_back({sec, pts, EdgeAttr(), false});
}

void MapBuilder::hole(int sec, std::vector<Pt> pts, const std::string& tex) {
    if (area2(pts) < 0) std::reverse(pts.begin(), pts.end());  // make counter-clockwise
    EdgeAttr at;
    at.mid = tex;
    loops_.push_back({sec, pts, at, !tex.empty()});
}

void MapBuilder::rect(int sec, int x1, int y1, int x2, int y2) { loop(sec, {{x1, y1}, {x1, y2}, {x2, y2}, {x2, y1}}); }

void MapBuilder::inset(int outer, int inner, int x1, int y1, int x2, int y2) {
    hole(outer, {{x1, y1}, {x1, y2}, {x2, y2}, {x2, y1}});
    rect(inner, x1, y1, x2, y2);
}

void MapBuilder::pillar(int sec, int x1, int y1, int x2, int y2, const std::string& tex) {
    hole(sec, {{x1, y1}, {x1, y2}, {x2, y2}, {x2, y1}}, tex);
}

void MapBuilder::edge(Pt a, Pt b, const EdgeAttr& at) { edgeAttrs_[{a, b}] = at; }

void MapBuilder::between(int a, int b, int special, int tag, int flags, const std::string& upper) {
    rules_.push_back({a, b, special, tag, flags, upper});
}

void MapBuilder::thing(int x, int y, int angle, int type, int flags) { things_.push_back({x, y, angle, type, flags}); }

bool MapBuilder::build(WadWriter& w, const std::string& name, std::string& err) {
    // 1. raw edges
    std::vector<Edge> raw;
    std::set<Pt> points;
    for (const Loop& l : loops_) {
        for (size_t i = 0; i < l.pts.size(); ++i) {
            Pt a = l.pts[i], b = l.pts[(i + 1) % l.pts.size()];
            if (a == b) continue;
            Edge e{a, b, l.sec, l.attr, l.hasAttr};
            auto it = edgeAttrs_.find({a, b});
            if (it != edgeAttrs_.end()) {
                e.attr = it->second;
                e.hasAttr = true;
            }
            raw.push_back(e);
            points.insert(a);
            points.insert(b);
        }
    }
    // 2. split at T-junctions
    std::vector<Edge> edges;
    for (const Edge& e : raw) {
        long long dx = e.b.x - e.a.x, dy = e.b.y - e.a.y;
        long long len2 = dx * dx + dy * dy;
        std::vector<std::pair<double, Pt>> cuts;
        for (const Pt& p : points) {
            if (p == e.a || p == e.b) continue;
            if (p.x < std::min(e.a.x, e.b.x) || p.x > std::max(e.a.x, e.b.x) || p.y < std::min(e.a.y, e.b.y) ||
                p.y > std::max(e.a.y, e.b.y))
                continue;
            long long cross = (long long)(p.x - e.a.x) * dy - (long long)(p.y - e.a.y) * dx;
            if (cross != 0) continue;
            long long dot = (long long)(p.x - e.a.x) * dx + (long long)(p.y - e.a.y) * dy;
            if (dot <= 0 || dot >= len2) continue;
            cuts.push_back({(double)dot / len2, p});
        }
        std::sort(cuts.begin(), cuts.end(), [](auto& x, auto& y) { return x.first < y.first; });
        auto emit = [&](Edge s) {
            auto it = edgeAttrs_.find({s.a, s.b});  // attributes may target a split piece
            if (it != edgeAttrs_.end()) {
                s.attr = it->second;
                s.hasAttr = true;
            }
            edges.push_back(s);
        };
        Pt prev = e.a;
        for (auto& c : cuts) {
            Edge s = e;
            s.a = prev;
            s.b = c.second;
            emit(s);
            prev = c.second;
        }
        Edge s = e;
        s.a = prev;
        emit(s);
    }
    // 3. pair edges into lines
    std::map<std::pair<Pt, Pt>, std::vector<int>> byKey;
    for (int i = 0; i < (int)edges.size(); ++i) byKey[{edges[i].a, edges[i].b}].push_back(i);
    for (auto& kv : byKey)
        if (kv.second.size() > 1)
            fprintf(stderr, "mapbuild %s: overlapping edge (%d,%d)-(%d,%d) in %zu loops\n", name.c_str(), kv.first.first.x,
                    kv.first.first.y, kv.first.second.x, kv.first.second.y, kv.second.size());

    struct LineOut {
        Pt v1, v2;
        int front, back;  // sectors (-1 none)
        EdgeAttr fa, ba;  // attributes of the front / back edge
        bool fhas, bhas;
        int special = 0, tag = 0, flags = 0;
        std::string ruleUpper;
    };
    std::vector<LineOut> lines;
    for (int i = 0; i < (int)edges.size(); ++i) {
        Edge& e = edges[i];
        if (e.used) continue;
        e.used = true;
        int r = -1;
        auto it = byKey.find({e.b, e.a});
        if (it != byKey.end())
            for (int k : it->second)
                if (!edges[k].used) { r = k; break; }
        if (r >= 0) {
            Edge& re = edges[r];
            re.used = true;
            if (re.sec == e.sec) continue;  // internal edge of one sector
            LineOut lo;
            bool reFront = re.hasAttr && re.attr.special && !(e.hasAttr && e.attr.special);
            const Edge& f = reFront ? re : e;
            const Edge& b = reFront ? e : re;
            lo.v1 = f.a;
            lo.v2 = f.b;
            lo.front = f.sec;
            lo.back = b.sec;
            lo.fa = f.attr;
            lo.ba = b.attr;
            lo.fhas = f.hasAttr;
            lo.bhas = b.hasAttr;
            lines.push_back(lo);
        } else {
            LineOut lo;
            lo.v1 = e.a;
            lo.v2 = e.b;
            lo.front = e.sec;
            lo.back = -1;
            lo.fa = e.attr;
            lo.fhas = e.hasAttr;
            lo.bhas = false;
            lines.push_back(lo);
        }
    }
    // 4. specials from edge attributes and rules
    for (LineOut& l : lines) {
        if (l.fhas) {
            l.special = l.fa.special;
            l.tag = l.fa.tag;
            l.flags |= l.fa.flags;
        }
        for (const Rule& ru : rules_) {
            if (l.back < 0) continue;
            bool match = (l.front == ru.a && l.back == ru.b);
            bool rev = (l.front == ru.b && l.back == ru.a);
            if (!match && !rev) continue;
            if (rev) {
                std::swap(l.v1, l.v2);
                std::swap(l.front, l.back);
                std::swap(l.fa, l.ba);
                std::swap(l.fhas, l.bhas);
            }
            l.special = ru.special;
            l.tag = ru.tag;
            l.flags |= ru.flags;
            l.ruleUpper = ru.upper;
        }
    }
    // 5. vertices, sidedefs, linedefs
    std::map<Pt, int> vindex;
    std::vector<nb::Vertex> verts;
    auto vid = [&](Pt p) {
        auto it = vindex.find(p);
        if (it != vindex.end()) return it->second;
        verts.push_back({p.x, p.y});
        vindex[p] = (int)verts.size() - 1;
        return (int)verts.size() - 1;
    };
    ByteWriter sidedefs, linedefs;
    std::vector<nb::Line> nbLines;
    std::vector<int> sideSector;
    int numSides = 0;
    auto addSide = [&](int sec, int other, const EdgeAttr* at, Pt start, Pt end, const std::string& ruleUpper) {
        const SectorDef& s = sectors[sec];
        std::string mid = "-", upper = "-", lower = "-";
        int xoff = 0, yoff = 0;
        bool align = true;
        if (other < 0) {
            mid = s.wallTex;
        } else {
            const SectorDef& o = sectors[other];
            upper = !o.upperTex.empty() ? o.upperTex : s.wallTex;
            lower = !o.lowerTex.empty() ? o.lowerTex : s.wallTex;
            if (!ruleUpper.empty()) upper = ruleUpper;
            if (o.noAlign) align = false;
        }
        if (s.noAlign) align = false;
        if (at) {
            if (!at->mid.empty()) mid = at->mid;
            if (!at->upper.empty()) upper = at->upper;
            if (!at->lower.empty()) lower = at->lower;
            xoff = at->xoff;
            yoff = at->yoff;
            if (!at->align || (!at->mid.empty() && other < 0 && at->mid.compare(0, 2, "SW") == 0)) align = false;
        }
        if (align) {
            double dx = end.x - start.x, dy = end.y - start.y, len = std::sqrt(dx * dx + dy * dy);
            xoff += (int)std::lround((start.x * dx + start.y * dy) / len);
        }
        sidedefs.s16(xoff);
        sidedefs.s16(yoff);
        sidedefs.name8(upper);
        sidedefs.name8(lower);
        sidedefs.name8(mid);
        sidedefs.s16(sec);
        sideSector.push_back(sec);
        return numSides++;
    };
    for (const LineOut& l : lines) {
        int v1 = vid(l.v1), v2 = vid(l.v2);
        int s0 = addSide(l.front, l.back, l.fhas ? &l.fa : nullptr, l.v1, l.v2, l.ruleUpper);
        int s1 = l.back >= 0 ? addSide(l.back, l.front, l.bhas ? &l.ba : nullptr, l.v2, l.v1, l.ruleUpper) : -1;
        int flags = l.flags;
        if (l.back >= 0) flags |= 4;  // ML_TWOSIDED
        else flags |= 1 | sectors[l.front].wallFlags;  // ML_BLOCKING
        linedefs.s16(v1);
        linedefs.s16(v2);
        linedefs.s16(flags);
        linedefs.s16(l.special);
        linedefs.s16(l.tag);
        linedefs.s16(s0);
        linedefs.s16(s1 < 0 ? 0xFFFF : s1);
        nbLines.push_back({v1, v2, {s0, s1}});
    }
    ByteWriter secs;
    for (const SectorDef& s : sectors) {
        secs.s16(s.floor);
        secs.s16(s.ceil);
        secs.name8(s.floorTex);
        secs.name8(s.ceilTex);
        secs.s16(s.light);
        secs.s16(s.special);
        secs.s16(s.tag);
    }
    ByteWriter th;
    for (const Thing& t : things_) {
        th.s16(t.x);
        th.s16(t.y);
        th.s16(t.angle);
        th.s16(t.type);
        th.s16(t.flags);
    }
    // 6. BSP
    nb::Input in;
    in.vertices = verts;
    in.lines = nbLines;
    in.sideSector = sideSector;
    nb::Output out;
    if (!nb::buildNodes(in, out, &err)) return false;
    w.marker(name);
    w.add("THINGS", th.d);
    w.add("LINEDEFS", linedefs.d);
    w.add("SIDEDEFS", sidedefs.d);
    w.add("VERTEXES", nb::vertexesLump(out.vertices));
    w.add("SEGS", nb::segsLump(out.segs));
    w.add("SSECTORS", nb::ssectorsLump(out.subsectors));
    w.add("NODES", nb::nodesLump(out.nodes));
    w.add("SECTORS", secs.d);
    w.add("REJECT", nb::buildReject((int)sectors.size()));
    w.add("BLOCKMAP", nb::buildBlockmap(verts, nbLines));
    printf("mapbuild: %s: %zu sectors, %zu lines, %d sides, %zu segs, %zu subsectors, %zu nodes, %zu things\n",
           name.c_str(), sectors.size(), lines.size(), numSides, out.segs.size(), out.subsectors.size(),
           out.nodes.size(), things_.size());
    return true;
}
