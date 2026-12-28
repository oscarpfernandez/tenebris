#include "nodebuild.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <map>

#include "wad.h"

namespace nb {
namespace {

constexpr double EPS = 0.01;
constexpr int NF_SUBSECTOR = 0x8000;

struct BSeg {
    int v1, v2;
    int line;
    int dir;
};

struct Builder {
    const Input& in;
    std::vector<Vertex> verts;
    std::map<std::pair<int, int>, int> vmap;
    std::vector<Seg> segs;
    std::vector<SubSector> subs;
    std::vector<Node> nodes;
    bool failed = false;

    explicit Builder(const Input& i) : in(i), verts(i.vertices) {
        for (int k = 0; k < (int)verts.size(); ++k) vmap.emplace(std::make_pair(verts[k].x, verts[k].y), k);
    }

    int addVertex(int x, int y) {
        auto it = vmap.find({x, y});
        if (it != vmap.end()) return it->second;
        verts.push_back({x, y});
        vmap.emplace(std::make_pair(x, y), (int)verts.size() - 1);
        return (int)verts.size() - 1;
    }

    // signed distance of vertex v from the line through partition p; > 0 = right/front
    double side(const BSeg& p, int v) const {
        const Vertex& a = verts[p.v1];
        const Vertex& b = verts[p.v2];
        double dx = b.x - a.x, dy = b.y - a.y;
        double len = std::sqrt(dx * dx + dy * dy);
        const Vertex& q = verts[v];
        return ((q.x - a.x) * dy - (q.y - a.y) * dx) / len;
    }

    bool sameDirection(const BSeg& p, const BSeg& s) const {
        double pdx = verts[p.v2].x - verts[p.v1].x, pdy = verts[p.v2].y - verts[p.v1].y;
        double sdx = verts[s.v2].x - verts[s.v1].x, sdy = verts[s.v2].y - verts[s.v1].y;
        return pdx * sdx + pdy * sdy > 0;
    }

    // Returns cost, or -1 if p does not divide the set (all segs on the front).
    int evaluate(const BSeg& p, const std::vector<BSeg>& set, int best) const {
        int front = 0, back = 0, splits = 0;
        for (const BSeg& s : set) {
            double a = side(p, s.v1), b = side(p, s.v2);
            if (std::fabs(a) < EPS && std::fabs(b) < EPS) {
                if (sameDirection(p, s)) ++front; else ++back;
            } else if (a > -EPS && b > -EPS) {
                ++front;
            } else if (a < EPS && b < EPS) {
                ++back;
            } else {
                ++splits;
                ++front;
                ++back;
            }
            if (best >= 0 && splits * 8 > best) return INT_MAX;
        }
        if (back == 0 && splits == 0) return -1;
        if (front == 0) return -1;
        return splits * 8 + std::abs(front - back);
    }

    void split(const BSeg& p, const std::vector<BSeg>& set, std::vector<BSeg>& front, std::vector<BSeg>& back) {
        for (const BSeg& s : set) {
            double a = side(p, s.v1), b = side(p, s.v2);
            if (std::fabs(a) < EPS && std::fabs(b) < EPS) {
                (sameDirection(p, s) ? front : back).push_back(s);
            } else if (a > -EPS && b > -EPS) {
                front.push_back(s);
            } else if (a < EPS && b < EPS) {
                back.push_back(s);
            } else {
                double t = a / (a - b);
                const Vertex& v1 = verts[s.v1];
                const Vertex& v2 = verts[s.v2];
                int ix = (int)std::lround(v1.x + t * (v2.x - v1.x));
                int iy = (int)std::lround(v1.y + t * (v2.y - v1.y));
                int nv = addVertex(ix, iy);
                if (nv == s.v1 || nv == s.v2) {
                    bool f = std::fabs(a) > std::fabs(b) ? a > 0 : b > 0;
                    (f ? front : back).push_back(s);
                    continue;
                }
                BSeg s1 = s, s2 = s;
                s1.v2 = nv;
                s2.v1 = nv;
                (a > 0 ? front : back).push_back(s1);
                (b > 0 ? front : back).push_back(s2);
            }
        }
    }

    void bounds(const std::vector<BSeg>& set, int box[4]) const {
        box[BOXTOP] = INT_MIN;
        box[BOXBOTTOM] = INT_MAX;
        box[BOXLEFT] = INT_MAX;
        box[BOXRIGHT] = INT_MIN;
        for (const BSeg& s : set) {
            for (int v : {s.v1, s.v2}) {
                box[BOXTOP] = std::max(box[BOXTOP], verts[v].y);
                box[BOXBOTTOM] = std::min(box[BOXBOTTOM], verts[v].y);
                box[BOXLEFT] = std::min(box[BOXLEFT], verts[v].x);
                box[BOXRIGHT] = std::max(box[BOXRIGHT], verts[v].x);
            }
        }
    }

    int emitSubsector(const std::vector<BSeg>& set) {
        SubSector ss;
        ss.firstSeg = (int)segs.size();
        ss.numSegs = (int)set.size();
        for (const BSeg& s : set) {
            Seg o;
            o.v1 = s.v1;
            o.v2 = s.v2;
            o.line = s.line;
            o.dir = s.dir;
            const Vertex& a = verts[s.v1];
            const Vertex& b = verts[s.v2];
            double ang = std::atan2((double)(b.y - a.y), (double)(b.x - a.x));
            o.angle = (int)std::lround(ang / (2 * M_PI) * 65536.0) & 0xFFFF;
            const Line& l = in.lines[s.line];
            const Vertex& start = verts[s.dir == 0 ? l.v1 : l.v2];
            o.offset = (int)std::lround(std::hypot((double)(a.x - start.x), (double)(a.y - start.y)));
            segs.push_back(o);
        }
        subs.push_back(ss);
        return (int)subs.size() - 1;
    }

    int build(const std::vector<BSeg>& set, int depth) {
        if (set.empty()) {
            failed = true;
            return NF_SUBSECTOR;
        }
        int bestIdx = -1, bestCost = -1;
        // Large sets: only test a spread sample of candidate partitions.
        int stride = set.size() > 400 ? (int)(set.size() / 400) : 1;
        for (size_t i = 0; i < set.size(); i += stride) {
            int c = evaluate(set[i], set, bestCost);
            if (c < 0 || c == INT_MAX) continue;
            if (bestCost < 0 || c < bestCost) {
                bestCost = c;
                bestIdx = (int)i;
            }
        }
        if (bestIdx < 0 && stride > 1) {
            for (size_t i = 0; i < set.size(); ++i) {
                int c = evaluate(set[i], set, bestCost);
                if (c < 0 || c == INT_MAX) continue;
                if (bestCost < 0 || c < bestCost) { bestCost = c; bestIdx = (int)i; }
            }
        }
        if (bestIdx < 0 || depth > 256) return NF_SUBSECTOR | emitSubsector(set);  // convex

        BSeg p = set[bestIdx];
        std::vector<BSeg> front, back;
        split(p, set, front, back);
        if (front.empty() || back.empty()) return NF_SUBSECTOR | emitSubsector(set);

        Node n;
        n.x = verts[p.v1].x;
        n.y = verts[p.v1].y;
        n.dx = verts[p.v2].x - verts[p.v1].x;
        n.dy = verts[p.v2].y - verts[p.v1].y;
        bounds(front, n.bbox[0]);
        bounds(back, n.bbox[1]);
        n.child[0] = build(front, depth + 1);
        n.child[1] = build(back, depth + 1);
        nodes.push_back(n);
        return (int)nodes.size() - 1;
    }
};

}  // namespace

bool buildNodes(const Input& in, Output& out, std::string* err) {
    Builder b(in);
    std::vector<BSeg> all;
    for (int i = 0; i < (int)in.lines.size(); ++i) {
        const Line& l = in.lines[i];
        const Vertex& a = in.vertices[l.v1];
        const Vertex& c = in.vertices[l.v2];
        if (a.x == c.x && a.y == c.y) continue;
        if (l.side[0] >= 0) all.push_back({l.v1, l.v2, i, 0});
        if (l.side[1] >= 0) all.push_back({l.v2, l.v1, i, 1});
    }
    if (all.empty()) {
        if (err) *err = "map has no lines";
        return false;
    }
    b.build(all, 0);
    if (b.failed) {
        if (err) *err = "node builder produced an empty subsector";
        return false;
    }
    out.vertices = b.verts;
    out.segs = b.segs;
    out.subsectors = b.subs;
    out.nodes = b.nodes;
    return true;
}

std::vector<uint8_t> buildBlockmap(const std::vector<Vertex>& verts, const std::vector<Line>& lines) {
    int minx = INT_MAX, miny = INT_MAX, maxx = INT_MIN, maxy = INT_MIN;
    for (const Line& l : lines) {
        for (int v : {l.v1, l.v2}) {
            minx = std::min(minx, verts[v].x);
            maxx = std::max(maxx, verts[v].x);
            miny = std::min(miny, verts[v].y);
            maxy = std::max(maxy, verts[v].y);
        }
    }
    if (lines.empty()) minx = miny = maxx = maxy = 0;
    int ox = minx - 8, oy = miny - 8;
    int cols = (maxx - ox) / 128 + 1;
    int rows = (maxy - oy) / 128 + 1;
    std::vector<std::vector<int>> blocks((size_t)cols * rows);
    for (int i = 0; i < (int)lines.size(); ++i) {
        const Vertex& a = verts[lines[i].v1];
        const Vertex& b = verts[lines[i].v2];
        int bx0 = (std::min(a.x, b.x) - ox) / 128, bx1 = (std::max(a.x, b.x) - ox) / 128;
        int by0 = (std::min(a.y, b.y) - oy) / 128, by1 = (std::max(a.y, b.y) - oy) / 128;
        double dx = b.x - a.x, dy = b.y - a.y;
        for (int by = by0; by <= by1; ++by) {
            for (int bx = bx0; bx <= bx1; ++bx) {
                double x0 = ox + bx * 128, y0 = oy + by * 128, x1 = x0 + 128, y1 = y0 + 128;
                int pos = 0, neg = 0;
                for (int c = 0; c < 4; ++c) {
                    double cx = (c & 1) ? x1 : x0, cy = (c & 2) ? y1 : y0;
                    double s = (cx - a.x) * dy - (cy - a.y) * dx;
                    if (s > 0) ++pos; else if (s < 0) ++neg; else { ++pos; ++neg; }
                }
                if (pos && neg) blocks[(size_t)by * cols + bx].push_back(i);
            }
        }
    }
    ByteWriter w;
    w.s16(ox);
    w.s16(oy);
    w.s16(cols);
    w.s16(rows);
    size_t tableStart = w.size();
    for (size_t i = 0; i < blocks.size(); ++i) w.s16(0);
    std::map<std::vector<int>, int> shared;
    for (size_t i = 0; i < blocks.size(); ++i) {
        auto it = shared.find(blocks[i]);
        int ofs;
        if (it != shared.end()) {
            ofs = it->second;
        } else {
            ofs = (int)(w.size() / 2);
            w.s16(0);
            for (int l : blocks[i]) w.s16(l);
            w.s16(-1);
            shared.emplace(blocks[i], ofs);
        }
        w.d[tableStart + i * 2] = (uint8_t)(ofs & 0xFF);
        w.d[tableStart + i * 2 + 1] = (uint8_t)((ofs >> 8) & 0xFF);
    }
    return w.d;
}

std::vector<uint8_t> buildReject(int numSectors) {
    return std::vector<uint8_t>(((size_t)numSectors * numSectors + 7) / 8, 0);
}

std::vector<uint8_t> vertexesLump(const std::vector<Vertex>& v) {
    ByteWriter w;
    for (auto& x : v) { w.s16(x.x); w.s16(x.y); }
    return w.d;
}

std::vector<uint8_t> segsLump(const std::vector<Seg>& s) {
    ByteWriter w;
    for (auto& x : s) {
        w.s16(x.v1);
        w.s16(x.v2);
        w.s16(x.angle);
        w.s16(x.line);
        w.s16(x.dir);
        w.s16(x.offset);
    }
    return w.d;
}

std::vector<uint8_t> ssectorsLump(const std::vector<SubSector>& s) {
    ByteWriter w;
    for (auto& x : s) { w.s16(x.numSegs); w.s16(x.firstSeg); }
    return w.d;
}

std::vector<uint8_t> nodesLump(const std::vector<Node>& n) {
    ByteWriter w;
    for (auto& x : n) {
        w.s16(x.x);
        w.s16(x.y);
        w.s16(x.dx);
        w.s16(x.dy);
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < 4; ++k) w.s16(x.bbox[c][k]);
        w.s16(x.child[0]);
        w.s16(x.child[1]);
    }
    return w.d;
}

}  // namespace nb
