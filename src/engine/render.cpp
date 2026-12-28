#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "actor.h"
#include "defs.h"
#include "gfx.h"
#include "level.h"
#include "player.h"

Renderer g_render;

namespace {
constexpr double NEARZ = 1.0;
constexpr int SIL_BOTTOM = 1, SIL_TOP = 2, SIL_BOTH = 3;
constexpr int16_t UNSET_TOP = 0x7FFF;
constexpr float DRAWN = -1e30f;
std::vector<int> s_solidTmpFirst;

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
}  // namespace

void Renderer::init(int width, int height) {
    W = width;
    H = height;
    frame.assign((size_t)W * H, 0);
    centerX = W / 2.0;
    centerY = H / 2.0;
    projX = W / 2.0;                              // 90 degree horizontal field of view
    projY = projX * ((double)H / W) * 1.6;        // classic 320x200 pixel aspect on a 4:3 display
    ceilingClip.resize(W);
    floorClip.resize(W);
    spanStart.resize(H);
    sprClipTop.resize(W);
    sprClipBot.resize(W);
}

void Renderer::renderView(const ViewParams& v) {
    vx = v.x;
    vy = v.y;
    vz = v.z;
    vangle = v.angle;
    vcos = std::cos(vangle);
    vsin = std::sin(vangle);
    extralight = v.extralight;
    fixedcm = v.fixedColormap;
    viewActor = v.viewActor;
    lerp = v.lerp;
    ++frameCount;
    std::fill(ceilingClip.begin(), ceilingClip.end(), (int16_t)-1);
    std::fill(floorClip.begin(), floorClip.end(), (int16_t)H);
    solid.clear();
    solid.push_back({-1000000, -1});
    solid.push_back({W, 1000000});
    numPlanes = 0;
    drawSegs.clear();
    clipPool.clear();
    maskPool.clear();
    zPool.clear();
    vissprites.clear();
    std::fill(frame.begin(), frame.end(), (uint8_t)clearColor);
    if (g_level.subsectors.empty()) return;
    if (g_level.nodes.empty()) renderSubsector(0);
    else renderBSP((int)g_level.nodes.size() - 1);
    drawPlanes();
    drawMasked();
}

// ---------------------------------------------------------------------------
// BSP traversal

void Renderer::renderBSP(int bspnum) {
    while (!(bspnum & NF_SUBSECTOR)) {
        if (bspnum < 0 || bspnum >= (int)g_level.nodes.size()) return;
        const Node& n = g_level.nodes[bspnum];
        int side = ((vy - n.y) * n.dx < n.dy * (vx - n.x)) ? 0 : 1;
        renderBSP(n.child[side]);
        if (!checkBBox(n.bbox[side ^ 1])) return;
        bspnum = n.child[side ^ 1];
    }
    renderSubsector(bspnum & ~NF_SUBSECTOR);
}

bool Renderer::checkBBox(const double* bb) const {
    if (vx >= bb[BOXLEFT] - 2 && vx <= bb[BOXRIGHT] + 2 && vy >= bb[BOXBOTTOM] - 2 && vy <= bb[BOXTOP] + 2) return true;
    double cx = (bb[BOXLEFT] + bb[BOXRIGHT]) / 2, cy = (bb[BOXBOTTOM] + bb[BOXTOP]) / 2;
    double ac = std::atan2(cy - vy, cx - vx);
    const double xs[4] = {bb[BOXLEFT], bb[BOXRIGHT], bb[BOXRIGHT], bb[BOXLEFT]};
    const double ys[4] = {bb[BOXTOP], bb[BOXTOP], bb[BOXBOTTOM], bb[BOXBOTTOM]};
    double dmin = 0, dmax = 0;
    for (int i = 0; i < 4; ++i) {
        double d = angleDiff(std::atan2(ys[i] - vy, xs[i] - vx), ac);
        dmin = std::min(dmin, d);
        dmax = std::max(dmax, d);
    }
    double rel = angleDiff(ac, vangle);
    double amax = rel + dmax, amin = rel + dmin;
    double half = std::atan2(centerX, projX) + 0.02;
    if (amin > half || amax < -half) return false;
    amax = std::min(amax, half);
    amin = std::max(amin, -half);
    double sx1 = centerX - std::tan(amax) * projX, sx2 = centerX - std::tan(amin) * projX;
    int x1 = clampi((int)std::floor(sx1) - 1, 0, W - 1), x2 = clampi((int)std::ceil(sx2) + 1, 0, W - 1);
    for (const Range& r : solid)
        if (r.first <= x1 && r.last >= x2) return false;
    return true;
}

void Renderer::renderSubsector(int num) {
    if (num < 0 || num >= (int)g_level.subsectors.size()) return;
    const SubSector& ss = g_level.subsectors[num];
    Sector* f = ss.sector;
    floorPlane = f->floorH < vz ? findPlane(floorKey(f)) : -1;
    ceilPlane = (f->ceilH > vz || isSkyFlat(f->ceilPic)) ? findPlane(ceilKey(f)) : -1;
    addSprites(f);
    for (int i = 0; i < ss.numSegs; ++i) addLine(&g_level.segs[ss.firstSeg + i]);
}

void Renderer::addLine(const Seg* seg) {
    if (pointOnSegSide(vx, vy, seg) != 0) return;  // back face
    double x1, z1, x2, z2;
    transform(seg->v1->x, seg->v1->y, x1, z1);
    transform(seg->v2->x, seg->v2->y, x2, z2);
    if (z1 < NEARZ && z2 < NEARZ) return;
    double cx1 = x1, cz1 = z1, cx2 = x2, cz2 = z2;
    if (z1 < NEARZ) {
        double t = (NEARZ - z1) / (z2 - z1);
        cx1 = x1 + t * (x2 - x1);
        cz1 = NEARZ;
    } else if (z2 < NEARZ) {
        double t = (NEARZ - z1) / (z2 - z1);
        cx2 = x1 + t * (x2 - x1);
        cz2 = NEARZ;
    }
    double sx1 = centerX + cx1 * projX / cz1, sx2 = centerX + cx2 * projX / cz2;
    if (sx2 <= sx1 || sx1 >= W || sx2 <= 0) return;
    sx1 = std::max(sx1, -1.0);
    sx2 = std::min(sx2, W + 1.0);
    int ix1 = std::max((int)std::ceil(sx1 - 0.5), 0);
    int ix2 = std::min((int)std::ceil(sx2 - 0.5) - 1, W - 1);
    if (ix1 > ix2) return;
    cur.seg = seg;
    cur.ax = x1;
    cur.az = z1;
    cur.bx = x2;
    cur.bz = z2;
    const Sector* f = seg->front;
    const Sector* b = seg->back;
    if (!b || b->ceilH <= f->floorH || b->floorH >= f->ceilH) {
        clipSolid(ix1, ix2);
        return;
    }
    if (b->ceilH == f->ceilH && b->floorH == f->floorH && b->ceilPic == f->ceilPic && b->floorPic == f->floorPic &&
        b->light == f->light && seg->side->midTex == 0 && floorKey(b) == floorKey(f) && ceilKey(b) == ceilKey(f))
        return;
    clipPass(ix1, ix2);
}

void Renderer::clipSolid(int first, int last) {
    int x = first;
    for (size_t i = 0; i < solid.size() && x <= last; ++i) {
        Range r = solid[i];
        if (r.last < x) continue;
        if (r.first > x) storeWallRange(x, std::min(last, r.first - 1));
        x = std::max(x, r.last + 1);
    }
    static std::vector<Range> out;
    out.clear();
    Range nr{first, last};
    bool placed = false;
    for (const Range& r : solid) {
        if (r.last < nr.first - 1) {
            out.push_back(r);
        } else if (r.first > nr.last + 1) {
            if (!placed) {
                out.push_back(nr);
                placed = true;
            }
            out.push_back(r);
        } else {
            nr.first = std::min(nr.first, r.first);
            nr.last = std::max(nr.last, r.last);
        }
    }
    if (!placed) out.push_back(nr);
    solid.swap(out);
}

void Renderer::clipPass(int first, int last) {
    int x = first;
    for (size_t i = 0; i < solid.size() && x <= last; ++i) {
        Range r = solid[i];
        if (r.last < x) continue;
        if (r.first > x) storeWallRange(x, std::min(last, r.first - 1));
        x = std::max(x, r.last + 1);
    }
}

// ---------------------------------------------------------------------------
// Walls

const uint8_t* Renderer::wallColormap(int lightnum, double z) const {
    if (fixedcm >= 0) return g_gfx.colormap(fixedcm);
    int startmap = (15 - lightnum) * 4;
    double j = 2560.0 / std::max(z, 0.01);
    if (j > 47) j = 47;
    return g_gfx.colormap(clampi(startmap - (int)(j / 2), 0, 31));
}

const uint8_t* Renderer::planeColormap(int lightnum, double z) const {
    if (fixedcm >= 0) return g_gfx.colormap(fixedcm);
    int startmap = (15 - lightnum) * 4;
    double zz = (std::floor(z / 16) + 1) * 16;
    return g_gfx.colormap(clampi(startmap - (int)(1280.0 / zz), 0, 31));
}

void Renderer::drawWallColumn(int x, int y1, int y2, int texnum, double u, double texmid, double iscale,
                              const uint8_t* cmap) {
    if (y1 > y2 || texnum <= 0) return;
    const Texture& t = g_gfx.tex(texnum);
    int col = (int)std::floor(u) % t.width;
    if (col < 0) col += t.width;
    const uint8_t* src = &t.pixels[(size_t)col * t.height];
    int h = t.height;
    double v = std::fmod(texmid + (y1 + 0.5 - centerY) * iscale, (double)h);
    if (v < 0) v += h;
    uint32_t frac = (uint32_t)(v * 65536.0), step = (uint32_t)(iscale * 65536.0);
    uint8_t* dst = &frame[(size_t)y1 * W + x];
    int count = y2 - y1 + 1;
    if ((h & (h - 1)) == 0) {
        uint32_t mask = (uint32_t)h - 1;
        while (count--) {
            *dst = cmap[src[(frac >> 16) & mask]];
            dst += W;
            frac += step;
        }
    } else {
        uint32_t hf = (uint32_t)h << 16;
        while (count--) {
            *dst = cmap[src[frac >> 16]];
            dst += W;
            frac += step;
            while (frac >= hf) frac -= hf;
        }
    }
}

void Renderer::storeWallRange(int start, int stop) {
    const Seg* seg = cur.seg;
    const Sector* f = seg->front;
    const Sector* b = seg->back;
    const Side* side = seg->side;
    Line* line = seg->line;
    line->flags |= ML_MAPPED;

    DrawSeg ds{};
    ds.seg = seg;
    ds.x1 = start;
    ds.x2 = stop;
    ds.topClip = ds.botClip = -1;
    ds.maskedCol = -1;
    ds.bsil = 1e30;
    ds.tsil = -1e30;

    double worldtop = f->ceilH - vz, worldbottom = f->floorH - vz, worldhigh = 0, worldlow = 0;
    int midtex = 0, toptex = 0, bottomtex = 0;
    bool masked = false, markfloor, markceiling, topFull = false, botFull = false;
    double midmid = 0, topmid = 0, botmid = 0;

    if (!b) {
        midtex = side->midTex;
        markfloor = markceiling = true;
        double th = midtex ? g_gfx.tex(midtex).height : 0;
        midmid = ((line->flags & ML_DONTPEGBOTTOM) ? f->floorH + th - vz : worldtop) + side->yoff;
        ds.silhouette = SIL_BOTH;
        topFull = botFull = true;
    } else {
        if (f->floorH > b->floorH) { ds.silhouette |= SIL_BOTTOM; ds.bsil = f->floorH; }
        else if (b->floorH > vz) { ds.silhouette |= SIL_BOTTOM; ds.bsil = 1e30; }
        if (f->ceilH < b->ceilH) { ds.silhouette |= SIL_TOP; ds.tsil = f->ceilH; }
        else if (b->ceilH < vz) { ds.silhouette |= SIL_TOP; ds.tsil = -1e30; }
        if (b->ceilH <= f->floorH) { botFull = true; ds.bsil = 1e30; ds.silhouette |= SIL_BOTTOM; }
        if (b->floorH >= f->ceilH) { topFull = true; ds.tsil = -1e30; ds.silhouette |= SIL_TOP; }
        worldhigh = b->ceilH - vz;
        worldlow = b->floorH - vz;
        if (isSkyFlat(f->ceilPic) && isSkyFlat(b->ceilPic)) worldtop = worldhigh;
        markfloor = worldlow != worldbottom || !(floorKey(b) == floorKey(f));
        markceiling = worldhigh != worldtop || !(ceilKey(b) == ceilKey(f));
        if (b->ceilH <= f->floorH || b->floorH >= f->ceilH) markceiling = markfloor = true;
        if (worldhigh < worldtop) {
            toptex = side->topTex;
            double th = toptex ? g_gfx.tex(toptex).height : 0;
            topmid = ((line->flags & ML_DONTPEGTOP) ? worldtop : b->ceilH + th - vz) + side->yoff;
        }
        if (worldlow > worldbottom) {
            bottomtex = side->bottomTex;
            botmid = ((line->flags & ML_DONTPEGBOTTOM) ? worldtop : worldlow) + side->yoff;
        }
        masked = side->midTex != 0;
    }
    if (f->floorH >= vz) markfloor = false;
    if (f->ceilH <= vz && !isSkyFlat(f->ceilPic)) markceiling = false;
    if (floorPlane < 0) markfloor = false;
    if (ceilPlane < 0) markceiling = false;

    int lightnum = (f->light >> 4) + extralight;
    if (seg->v1->y == seg->v2->y) lightnum--;
    else if (seg->v1->x == seg->v2->x) lightnum++;
    lightnum = clampi(lightnum, 0, 15);

    if (markceiling) ceilPlane = checkPlane(ceilPlane, start, stop);
    if (markfloor) floorPlane = checkPlane(floorPlane, start, stop);
    Plane* cp = markceiling ? &planes[ceilPlane] : nullptr;
    Plane* fp = markfloor ? &planes[floorPlane] : nullptr;

    int n = stop - start + 1;
    ds.zcol = (int)zPool.size();
    zPool.resize(zPool.size() + n);
    if (masked) {
        ds.maskedCol = (int)maskPool.size();
        maskPool.resize(maskPool.size() + n);
    }
    double ax = cur.ax, az = cur.az, dxv = cur.bx - cur.ax, dzv = cur.bz - cur.az;
    double segoff = seg->offset + side->xoff, seglen = seg->length;
    double minz = 1e30, maxz = -1e30;

    for (int x = start; x <= stop; ++x) {
        double k = (x + 0.5 - centerX) / projX;
        double den = dxv - k * dzv;
        double t = std::fabs(den) > 1e-12 ? (k * az - ax) / den : 0;
        t = std::clamp(t, 0.0, 1.0);
        double z = std::max(az + t * dzv, 0.5);
        double u = segoff + t * seglen;
        double scale = projY / z, iscale = z / projY;
        zPool[ds.zcol + x - start] = (float)z;
        minz = std::min(minz, z);
        maxz = std::max(maxz, z);

        int yl = (int)std::ceil(centerY - worldtop * scale - 0.5);
        if (yl < ceilingClip[x] + 1) yl = ceilingClip[x] + 1;
        if (cp) {
            int top = ceilingClip[x] + 1, bottom = yl - 1;
            if (bottom >= floorClip[x]) bottom = floorClip[x] - 1;
            if (top <= bottom) {
                cp->top[x + 1] = (int16_t)top;
                cp->bottom[x + 1] = (int16_t)bottom;
            }
        }
        int yh = (int)std::ceil(centerY - worldbottom * scale - 0.5) - 1;
        if (yh >= floorClip[x]) yh = floorClip[x] - 1;
        if (fp) {
            int top = yh + 1, bottom = floorClip[x] - 1;
            if (top <= ceilingClip[x]) top = ceilingClip[x] + 1;
            if (top <= bottom) {
                fp->top[x + 1] = (int16_t)top;
                fp->bottom[x + 1] = (int16_t)bottom;
            }
        }
        const uint8_t* cmap = wallColormap(lightnum, z);
        if (!b) {
            if (midtex && yl <= yh) drawWallColumn(x, yl, yh, midtex, u, midmid, iscale, cmap);
            ceilingClip[x] = (int16_t)H;
            floorClip[x] = -1;
        } else {
            if (toptex) {
                int mid = (int)std::ceil(centerY - worldhigh * scale - 0.5) - 1;
                if (mid >= floorClip[x]) mid = floorClip[x] - 1;
                if (mid >= yl) {
                    drawWallColumn(x, yl, mid, toptex, u, topmid, iscale, cmap);
                    ceilingClip[x] = (int16_t)mid;
                } else {
                    ceilingClip[x] = (int16_t)(yl - 1);
                }
            } else if (markceiling) {
                ceilingClip[x] = (int16_t)(yl - 1);
            }
            if (bottomtex) {
                int mid = (int)std::ceil(centerY - worldlow * scale - 0.5);
                if (mid <= ceilingClip[x]) mid = ceilingClip[x] + 1;
                if (mid <= yh) {
                    drawWallColumn(x, mid, yh, bottomtex, u, botmid, iscale, cmap);
                    floorClip[x] = (int16_t)mid;
                } else {
                    floorClip[x] = (int16_t)(yh + 1);
                }
            } else if (markfloor) {
                floorClip[x] = (int16_t)(yh + 1);
            }
            if (masked) maskPool[ds.maskedCol + x - start] = (float)u;
        }
    }

    if (topFull) {
        ds.topClip = -2;
    } else if ((ds.silhouette & SIL_TOP) || masked) {
        ds.topClip = (int)clipPool.size();
        clipPool.insert(clipPool.end(), ceilingClip.begin() + start, ceilingClip.begin() + stop + 1);
    }
    if (botFull) {
        ds.botClip = -2;
    } else if ((ds.silhouette & SIL_BOTTOM) || masked) {
        ds.botClip = (int)clipPool.size();
        clipPool.insert(clipPool.end(), floorClip.begin() + start, floorClip.begin() + stop + 1);
    }
    if (masked && !(ds.silhouette & SIL_TOP)) { ds.silhouette |= SIL_TOP; ds.tsil = -1e30; }
    if (masked && !(ds.silhouette & SIL_BOTTOM)) { ds.silhouette |= SIL_BOTTOM; ds.bsil = 1e30; }
    ds.minz = minz;
    ds.maxz = maxz;
    drawSegs.push_back(ds);
}

// ---------------------------------------------------------------------------
// Floors and ceilings

Renderer::PlaneKey Renderer::floorKey(const Sector* s) const {
    PlaneKey k;
    k.height = s->floorH;
    k.pic = s->floorPic;
    k.light = s->floorLightSec ? s->floorLightSec->light : s->light;
    k.xoff = s->floorXOff;
    k.yoff = s->floorYOff;
    return k;
}

Renderer::PlaneKey Renderer::ceilKey(const Sector* s) const {
    PlaneKey k;
    k.height = s->ceilH;
    k.pic = s->ceilPic;
    k.light = s->ceilLightSec ? s->ceilLightSec->light : s->light;
    k.xoff = s->ceilXOff;
    k.yoff = s->ceilYOff;
    if (isSkyFlat(s->ceilPic) && s->skyLine) k.skyLine = s->skyLine->index;
    return k;
}

int Renderer::newPlane(const PlaneKey& k) {
    if (numPlanes == (int)planes.size()) {
        planes.emplace_back();
        planes.back().top.resize(W + 2);
        planes.back().bottom.resize(W + 2);
    }
    Plane& p = planes[numPlanes];
    p.key = k;
    p.height = k.height;
    p.pic = k.pic;
    p.light = k.light;
    p.minx = W;
    p.maxx = -1;
    std::fill(p.top.begin(), p.top.end(), UNSET_TOP);
    return numPlanes++;
}

int Renderer::findPlane(PlaneKey k) {
    if (isSkyFlat(k.pic)) {
        k.height = 0;
        k.light = 0;
        k.xoff = k.yoff = 0;
    }
    for (int i = 0; i < numPlanes; ++i)
        if (planes[i].key == k) return i;
    return newPlane(k);
}

int Renderer::checkPlane(int pi, int start, int stop) {
    Plane& p = planes[pi];
    int intrl, intrh, unionl, unionh;
    if (start < p.minx) { intrl = p.minx; unionl = start; }
    else { unionl = p.minx; intrl = start; }
    if (stop > p.maxx) { intrh = p.maxx; unionh = stop; }
    else { unionh = p.maxx; intrh = stop; }
    int x;
    for (x = intrl; x <= intrh; ++x)
        if (p.top[x + 1] != UNSET_TOP) break;
    if (x > intrh) {
        p.minx = unionl;
        p.maxx = unionh;
        return pi;
    }
    PlaneKey k = p.key;
    int np = newPlane(k);
    planes[np].minx = start;
    planes[np].maxx = stop;
    return np;
}

void Renderer::mapPlane(int y, int x1, int x2, const Plane& p, const uint8_t* flat, int lightnum) {
    if (x2 < x1) return;
    double dy = std::fabs(y + 0.5 - centerY);
    if (dy < 0.5) dy = 0.5;
    double dist = std::fabs(p.height - vz) * projY / dy;
    double k1 = (x1 + 0.5 - centerX) / projX;
    double wx = vx + vcos * dist + vsin * dist * k1;
    double wy = vy + vsin * dist - vcos * dist * k1;
    double sx = vsin * dist / projX, sy = -vcos * dist / projX;
    uint32_t xf = (uint32_t)(int64_t)std::llround((wx - p.key.xoff) * 65536.0);
    uint32_t yf = (uint32_t)(int64_t)std::llround((p.key.yoff - wy) * 65536.0);
    uint32_t xs = (uint32_t)(int64_t)std::llround(sx * 65536.0);
    uint32_t ys = (uint32_t)(int64_t)std::llround(-sy * 65536.0);
    const uint8_t* cmap = planeColormap(lightnum, dist);
    uint8_t* dst = &frame[(size_t)y * W + x1];
    for (int x = x1; x <= x2; ++x) {
        *dst++ = cmap[flat[((yf >> 10) & (63 * 64)) + ((xf >> 16) & 63)]];
        xf += xs;
        yf += ys;
    }
}

void Renderer::makeSpans(int x, int t1, int b1, int t2, int b2, const Plane& p, const uint8_t* flat, int lightnum) {
    while (t1 < t2 && t1 <= b1) { mapPlane(t1, spanStart[t1], x - 1, p, flat, lightnum); ++t1; }
    while (b1 > b2 && b1 >= t1) { mapPlane(b1, spanStart[b1], x - 1, p, flat, lightnum); --b1; }
    while (t2 < t1 && t2 <= b2) { spanStart[t2] = x; ++t2; }
    while (b2 > b1 && b2 >= t2) { spanStart[b2] = x; --b2; }
}

void Renderer::drawSky(const Plane& p) {
    int st = g_gfx.skyTexture;
    double skyXoff = 0, skyYoff = 0;
    bool flip = false;
    if (p.key.skyLine >= 0 && p.key.skyLine < (int)g_level.lines.size()) {  // MBF sky transfer
        const Line& l = g_level.lines[p.key.skyLine];
        if (l.sidenum[0] >= 0) {
            const Side& sd = g_level.sides[l.sidenum[0]];
            if (sd.topTex > 0) st = sd.topTex;
            skyXoff = sd.xoff;
            skyYoff = sd.yoff;
        }
        flip = l.special == 272;
    }
    const uint8_t* cmap = g_gfx.colormap(fixedcm >= 0 ? fixedcm : 0);
    if (st <= 0) {
        for (int x = p.minx; x <= p.maxx; ++x)
            for (int y = p.top[x + 1]; y <= p.bottom[x + 1] && y < H; ++y) frame[(size_t)y * W + x] = cmap[0];
        return;
    }
    const Texture& t = g_gfx.tex(st);
    double skyIscale = 200.0 / H;
    for (int x = p.minx; x <= p.maxx; ++x) {
        int t0 = p.top[x + 1], b0 = p.bottom[x + 1];
        if (t0 > b0) continue;
        double ang = vangle + std::atan((centerX - (x + 0.5)) / projX);
        int col = (int)std::floor(ang / TWO_PI * 1024.0 + skyXoff);
        if (flip) col = -col;
        col = ((col % t.width) + t.width) % t.width;
        const uint8_t* src = &t.pixels[(size_t)col * t.height];
        for (int y = t0; y <= b0; ++y) {
            int row = (int)std::floor(100 + skyYoff + (y + 0.5 - centerY) * skyIscale);
            row = ((row % t.height) + t.height) % t.height;
            frame[(size_t)y * W + x] = cmap[src[row]];
        }
    }
}

void Renderer::drawPlanes() {
    for (int i = 0; i < numPlanes; ++i) {
        Plane& p = planes[i];
        if (p.minx > p.maxx) continue;
        if (isSkyFlat(p.pic)) {
            drawSky(p);
            continue;
        }
        const uint8_t* flat = g_gfx.flat(p.pic);
        int lightnum = clampi((p.light >> 4) + extralight, 0, 15);
        p.top[p.minx] = UNSET_TOP;
        p.top[p.maxx + 2] = UNSET_TOP;
        for (int x = p.minx; x <= p.maxx + 1; ++x)
            makeSpans(x, p.top[x], p.bottom[x], p.top[x + 1], p.bottom[x + 1], p, flat, lightnum);
    }
}

// ---------------------------------------------------------------------------
// Sprites and masked textures

void Renderer::addSprites(Sector* sec) {
    if (sec->renderValid == frameCount) return;
    sec->renderValid = frameCount;
    for (Actor* a = sec->thingList; a; a = a->snext) projectSprite(a);
}

void Renderer::projectSprite(const Actor* a) {
    if (a == viewActor || a->removed) return;
    const State& st = g_states[a->state];
    if (st.sprite < 0) return;
    const SpriteDef& sd = g_gfx.sprites[st.sprite];
    if (st.frame >= (int)sd.frames.size() || !sd.frames[st.frame].valid) return;
    const SpriteFrame& fr = sd.frames[st.frame];
    double ax = a->prevx + (a->x - a->prevx) * lerp;
    double ay = a->prevy + (a->y - a->prevy) * lerp;
    double az = a->prevz + (a->z - a->prevz) * lerp;
    double tx, tz;
    transform(ax, ay, tx, tz);
    if (tz < 4) return;
    if (std::fabs(tx) > tz * 2 + 128) return;
    int rot = 0;
    if (fr.rotate) {
        double ang = std::atan2(ay - vy, ax - vx);
        rot = (int)std::floor(normAngle(ang - a->angle + PI + PI / 8) / (PI / 4)) & 7;
    }
    const Patch* p = g_gfx.patch(fr.lump[rot]);
    if (!p) return;
    bool flip = fr.flip[rot];
    double xscale = projX / tz;
    double left = tx - (flip ? (p->width - p->leftOffset) : p->leftOffset);
    double sx1 = centerX + left * xscale, sx2 = centerX + (left + p->width) * xscale;
    if (sx2 <= 0 || sx1 >= W) return;
    int x1 = std::max((int)std::ceil(sx1 - 0.5), 0);
    int x2 = std::min((int)std::ceil(sx2 - 0.5) - 1, W - 1);
    if (x1 > x2) return;
    VisSprite vs;
    vs.x1 = x1;
    vs.x2 = x2;
    vs.depth = tz;
    vs.gx = ax;
    vs.gy = ay;
    vs.gz = az;
    vs.gzt = az + p->topOffset;
    vs.scale = projY / tz;
    vs.texmid = vs.gzt - vz;
    vs.patch = p;
    vs.shadow = (a->flags & MF_SHADOW) != 0;
    vs.translucent = (a->flags & MF_TRANSLUCENT) != 0;
    double u0 = (x1 + 0.5 - sx1) / xscale;
    vs.ustep = 1.0 / xscale;
    if (flip) {
        vs.startu = p->width - u0;
        vs.ustep = -vs.ustep;
    } else {
        vs.startu = u0;
    }
    if (fixedcm >= 0) vs.cmap = g_gfx.colormap(fixedcm);
    else if (st.bright) vs.cmap = g_gfx.colormap(0);
    else vs.cmap = wallColormap(clampi((a->sector->light >> 4) + extralight, 0, 15), tz);
    vissprites.push_back(vs);
}

void Renderer::renderMaskedSegRange(DrawSeg& ds, int x1, int x2) {
    const Seg* seg = ds.seg;
    const Sector* f = seg->front;
    const Sector* b = seg->back;
    if (!b || ds.maskedCol < 0) return;
    int texnum = seg->side->midTex;
    if (texnum <= 0) return;
    const Texture& t = g_gfx.tex(texnum);
    int lightnum = (f->light >> 4) + extralight;
    if (seg->v1->y == seg->v2->y) lightnum--;
    else if (seg->v1->x == seg->v2->x) lightnum++;
    lightnum = clampi(lightnum, 0, 15);
    double texmid = (seg->line->flags & ML_DONTPEGBOTTOM) ? std::max(f->floorH, b->floorH) + t.height - vz
                                                          : std::min(f->ceilH, b->ceilH) - vz;
    texmid += seg->side->yoff;
    for (int x = x1; x <= x2; ++x) {
        float& uref = maskPool[ds.maskedCol + x - ds.x1];
        if (uref == DRAWN) continue;
        double z = zPool[ds.zcol + x - ds.x1];
        double scale = projY / z, iscale = z / projY;
        int ctop = ds.topClip >= 0 ? clipPool[ds.topClip + x - ds.x1] : (ds.topClip == -2 ? H : -1);
        int cbot = ds.botClip >= 0 ? clipPool[ds.botClip + x - ds.x1] : (ds.botClip == -2 ? -1 : H);
        int col = (int)std::floor(uref) % t.width;
        if (col < 0) col += t.width;
        double top = centerY - texmid * scale;
        int y1 = std::max((int)std::ceil(top - 0.5), ctop + 1);
        int y2 = std::min((int)std::ceil(top + t.height * scale - 0.5) - 1, cbot - 1);
        uref = DRAWN;
        if (y1 > y2) continue;
        const uint8_t* cmap = wallColormap(lightnum, z);
        const uint8_t* src = &t.pixels[(size_t)col * t.height];
        const uint8_t* msk = &t.mask[(size_t)col * t.height];
        double v = (y1 + 0.5 - top) * iscale;
        for (int y = y1; y <= y2; ++y, v += iscale) {
            int row = std::min((int)v, t.height - 1);
            if (row < 0 || !msk[row]) continue;
            uint8_t* d = &frame[(size_t)y * W + x];
            *d = seg->line->translucent ? g_gfx.tranmap[((size_t)*d << 8) | cmap[src[row]]] : cmap[src[row]];
        }
    }
}

void Renderer::drawSprite(const VisSprite& spr) {
    for (int x = spr.x1; x <= spr.x2; ++x) sprClipTop[x] = sprClipBot[x] = -2;
    for (int i = (int)drawSegs.size() - 1; i >= 0; --i) {
        DrawSeg& ds = drawSegs[i];
        if (ds.x1 > spr.x2 || ds.x2 < spr.x1 || (!ds.silhouette && ds.maskedCol < 0)) continue;
        int r1 = std::max(ds.x1, spr.x1), r2 = std::min(ds.x2, spr.x2);
        if (ds.minz > spr.depth || (ds.maxz > spr.depth && pointOnSegSide(spr.gx, spr.gy, ds.seg) == 0)) {
            if (ds.maskedCol >= 0) renderMaskedSegRange(ds, r1, r2);
            continue;
        }
        int sil = ds.silhouette;
        if (spr.gz >= ds.bsil) sil &= ~SIL_BOTTOM;
        if (spr.gzt <= ds.tsil) sil &= ~SIL_TOP;
        if (sil & SIL_BOTTOM) {
            for (int x = r1; x <= r2; ++x)
                if (sprClipBot[x] == -2)
                    sprClipBot[x] = ds.botClip == -2 ? -1 : ds.botClip >= 0 ? clipPool[ds.botClip + x - ds.x1] : H;
        }
        if (sil & SIL_TOP) {
            for (int x = r1; x <= r2; ++x)
                if (sprClipTop[x] == -2)
                    sprClipTop[x] = ds.topClip == -2 ? H : ds.topClip >= 0 ? clipPool[ds.topClip + x - ds.x1] : -1;
        }
    }
    const Patch* p = spr.patch;
    double top = centerY - spr.texmid * spr.scale;
    double iscale = 1.0 / spr.scale;
    double u = spr.startu;
    const uint8_t* fuzzmap = g_gfx.colormap(6);
    for (int x = spr.x1; x <= spr.x2; ++x, u += spr.ustep) {
        int ct = sprClipTop[x] == -2 ? -1 : sprClipTop[x];
        int cb = sprClipBot[x] == -2 ? H : sprClipBot[x];
        int col = std::clamp((int)std::floor(u), 0, p->width - 1);
        int y1 = std::max((int)std::ceil(top - 0.5), ct + 1);
        int y2 = std::min((int)std::ceil(top + p->height * spr.scale - 0.5) - 1, cb - 1);
        if (y1 > y2) continue;
        const uint8_t* src = &p->pixels[(size_t)col * p->height];
        const uint8_t* msk = &p->mask[(size_t)col * p->height];
        double v = (y1 + 0.5 - top) * iscale;
        for (int y = y1; y <= y2; ++y, v += iscale) {
            int row = std::min((int)v, p->height - 1);
            if (row < 0 || !msk[row]) continue;
            uint8_t* d = &frame[(size_t)y * W + x];
            if (spr.shadow) {
                int yy = std::clamp(y + (((x * 7 + y * 13 + frameCount * 5) % 3) - 1) * 2, 0, H - 1);
                *d = fuzzmap[frame[(size_t)yy * W + x]];
            } else if (spr.translucent) {
                *d = g_gfx.tranmap[((size_t)*d << 8) | spr.cmap[src[row]]];
            } else {
                *d = spr.cmap[src[row]];
            }
        }
    }
}

void Renderer::drawMasked() {
    std::sort(vissprites.begin(), vissprites.end(),
              [](const VisSprite& a, const VisSprite& b) { return a.depth > b.depth; });
    for (const VisSprite& s : vissprites) drawSprite(s);
    for (int i = (int)drawSegs.size() - 1; i >= 0; --i)
        if (drawSegs[i].maskedCol >= 0) renderMaskedSegRange(drawSegs[i], drawSegs[i].x1, drawSegs[i].x2);
}

void Renderer::drawPlayerSprites(const Player& p) {
    if (!p.mo || !p.mo->sector) return;
    int ln = clampi((p.mo->sector->light >> 4) + extralight, 0, 15);
    const uint8_t* cmap = wallColormap(ln, 1.0);
    for (int i = 0; i < NUMPSPRITES; ++i) {
        const PSprite& ps = p.psp[i];
        if (!ps.state) continue;
        const State& st = g_states[ps.state];
        if (st.sprite < 0) continue;
        const SpriteDef& sd = g_gfx.sprites[st.sprite];
        if (st.frame >= (int)sd.frames.size() || !sd.frames[st.frame].valid) continue;
        const Patch* pt = g_gfx.patch(sd.frames[st.frame].lump[0]);
        if (!pt) continue;
        const uint8_t* cm = st.bright ? g_gfx.colormap(fixedcm >= 0 ? fixedcm : 0) : cmap;
        drawPatchVirtual(pt, ps.sx - pt->leftOffset, ps.sy - pt->topOffset, cm, false);
    }
}

// ---------------------------------------------------------------------------
// 2D helpers

void Renderer::drawPatchVirtual(const Patch* p, double x, double y, const uint8_t* cmap, bool useOffsets) {
    if (!p) return;
    if (useOffsets) {
        x -= p->leftOffset;
        y -= p->topOffset;
    }
    double sx = W / 320.0, sy = H / 200.0;
    int X1 = std::max(0, (int)std::ceil(x * sx - 0.5)), X2 = std::min(W - 1, (int)std::ceil((x + p->width) * sx - 0.5) - 1);
    int Y1 = std::max(0, (int)std::ceil(y * sy - 0.5)), Y2 = std::min(H - 1, (int)std::ceil((y + p->height) * sy - 0.5) - 1);
    for (int X = X1; X <= X2; ++X) {
        int col = std::clamp((int)((X + 0.5) / sx - x), 0, p->width - 1);
        const uint8_t* src = &p->pixels[(size_t)col * p->height];
        const uint8_t* msk = &p->mask[(size_t)col * p->height];
        for (int Y = Y1; Y <= Y2; ++Y) {
            int row = std::clamp((int)((Y + 0.5) / sy - y), 0, p->height - 1);
            if (!msk[row]) continue;
            frame[(size_t)Y * W + X] = cmap ? cmap[src[row]] : src[row];
        }
    }
}

void Renderer::fillRect(int x, int y, int w, int h, uint8_t color) {
    int x1 = std::max(0, x), y1 = std::max(0, y), x2 = std::min(W, x + w), y2 = std::min(H, y + h);
    for (int yy = y1; yy < y2; ++yy) memset(&frame[(size_t)yy * W + x1], color, std::max(0, x2 - x1));
}

void Renderer::darken(int amount) {
    const uint8_t* cm = g_gfx.colormap(amount);
    for (auto& px : frame) px = cm[px];
}
