// Sprites for the demo WAD: monsters, items, decorations, projectiles,
// effects and first-person weapons.
//
// Monsters, items and weapons are built from analytic primitives (ellipsoids,
// capsules, cylinders, boxes) and ray-cast from 8 angles with a fixed light
// coming from the viewer's side, then quantised onto palette ramps with a dark
// outline. Effects (fire, smoke, energy) are painted in 2D.
#include <algorithm>
#include <cmath>
#include <functional>

#include "art.h"
#include "gen.h"

using namespace art;

namespace {

const float PI = 3.14159265f;
inline float deg(float d) { return d * PI / 180.f; }

// ---------------------------------------------------------------------------
// Math
// ---------------------------------------------------------------------------
struct V3 {
    float x = 0, y = 0, z = 0;
    V3() {}
    V3(float a, float b, float c) : x(a), y(b), z(c) {}
};
inline V3 operator+(V3 a, V3 b) { return V3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline V3 operator-(V3 a, V3 b) { return V3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline V3 operator*(V3 a, float s) { return V3(a.x * s, a.y * s, a.z * s); }
inline V3 operator-(V3 a) { return V3(-a.x, -a.y, -a.z); }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a) {
    float l = len(a);
    return l > 1e-9f ? a * (1 / l) : V3(0, 0, 1);
}

struct M3 {
    V3 c[3];  // columns
    V3 operator*(V3 v) const { return c[0] * v.x + c[1] * v.y + c[2] * v.z; }
    M3 operator*(const M3& o) const {
        M3 r;
        for (int i = 0; i < 3; ++i) r.c[i] = (*this) * o.c[i];
        return r;
    }
};
M3 ident() {
    M3 m;
    m.c[0] = V3(1, 0, 0); m.c[1] = V3(0, 1, 0); m.c[2] = V3(0, 0, 1);
    return m;
}
M3 rotX(float a) {
    M3 m = ident();
    m.c[1] = V3(0, std::cos(a), std::sin(a));
    m.c[2] = V3(0, -std::sin(a), std::cos(a));
    return m;
}
M3 rotY(float a) {  // positive a tips +x downward
    M3 m = ident();
    m.c[0] = V3(std::cos(a), 0, -std::sin(a));
    m.c[2] = V3(std::sin(a), 0, std::cos(a));
    return m;
}
M3 rotZ(float a) {
    M3 m = ident();
    m.c[0] = V3(std::cos(a), std::sin(a), 0);
    m.c[1] = V3(-std::sin(a), std::cos(a), 0);
    return m;
}

struct Xf {
    M3 m = ident();
    V3 t;
    V3 p(V3 v) const { return m * v + t; }
    V3 d(V3 v) const { return m * v; }
};
Xf compose(const Xf& a, const Xf& b) { return Xf{a.m * b.m, a.m * b.t + a.t}; }  // b then a
Xf rotAbout(V3 pivot, const M3& r) { return Xf{r, pivot - r * pivot}; }
Xf translate(V3 t) { return Xf{ident(), t}; }

// IK: joint between a and c with segment lengths l1,l2, bending toward `bend`.
V3 ikJoint(V3 a, V3 c, float l1, float l2, V3 bend) {
    V3 d = c - a;
    float dist = len(d);
    if (dist < 1e-3f) return a + norm(bend) * l1;
    V3 dn = d * (1 / dist);
    if (dist > l1 + l2 - 0.05f) dist = l1 + l2 - 0.05f;
    float x = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist);
    float y2 = l1 * l1 - x * x;
    float y = y2 > 0 ? std::sqrt(y2) : 0;
    V3 b = bend - dn * dot(bend, dn);
    if (len(b) < 1e-4f) b = V3(1, 0, 0);
    return a + dn * x + norm(b) * y;
}

// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------
struct Mat {
    int ramp;
    float bias, emit, spec;
};
enum PT { ELL, CAP, BOX, CYL };
struct Prim {
    PT t;
    int mat;
    V3 c, ax[3];
    float r[3] = {1, 1, 1};
    V3 a, b;
    float rad = 1;
};

struct Model {
    std::vector<Prim> prims;
    std::vector<Mat> mats;
    std::vector<Xf> stack{Xf()};

    int mat(int ramp, float bias = 0, float emit = 0, float spec = 0) {
        mats.push_back({ramp, bias, emit, spec});
        return (int)mats.size() - 1;
    }
    void push(const Xf& x) { stack.push_back(compose(stack.back(), x)); }
    void pop() { stack.pop_back(); }
    const Xf& top() const { return stack.back(); }

    void ell(V3 c, V3 r, int m, const M3& rot = ident()) {
        Prim p;
        p.t = ELL; p.mat = m;
        p.c = top().p(c);
        M3 R = top().m * rot;
        for (int i = 0; i < 3; ++i) p.ax[i] = norm(R.c[i]);
        p.r[0] = r.x; p.r[1] = r.y; p.r[2] = r.z;
        prims.push_back(p);
    }
    void sph(V3 c, float r, int m) { ell(c, V3(r, r, r), m); }
    void box(V3 c, V3 h, int m, const M3& rot = ident()) {
        Prim p;
        p.t = BOX; p.mat = m;
        p.c = top().p(c);
        M3 R = top().m * rot;
        for (int i = 0; i < 3; ++i) p.ax[i] = norm(R.c[i]);
        p.r[0] = h.x; p.r[1] = h.y; p.r[2] = h.z;
        prims.push_back(p);
    }
    void cap(V3 a, V3 b, float r, int m) {
        Prim p;
        p.t = CAP; p.mat = m;
        p.a = top().p(a); p.b = top().p(b); p.rad = r;
        prims.push_back(p);
    }
    void cyl(V3 a, V3 b, float r, int m) {
        Prim p;
        p.t = CYL; p.mat = m;
        p.a = top().p(a); p.b = top().p(b); p.rad = r;
        prims.push_back(p);
    }
    // Transform every existing primitive.
    void apply(const Xf& x) {
        for (Prim& p : prims) {
            p.c = x.p(p.c);
            for (int i = 0; i < 3; ++i) p.ax[i] = norm(x.d(p.ax[i]));
            p.a = x.p(p.a);
            p.b = x.p(p.b);
        }
    }
    float minZ() const {
        float mz = 1e30f;
        for (const Prim& p : prims) {
            float z;
            if (p.t == ELL) {
                float s = 0;
                for (int i = 0; i < 3; ++i) s += (p.r[i] * p.ax[i].z) * (p.r[i] * p.ax[i].z);
                z = p.c.z - std::sqrt(s);
            } else if (p.t == BOX) {
                float s = 0;
                for (int i = 0; i < 3; ++i) s += std::fabs(p.r[i] * p.ax[i].z);
                z = p.c.z - s;
            } else {
                z = std::min(p.a.z, p.b.z) - p.rad;
            }
            mz = std::min(mz, z);
        }
        return mz;
    }
};

void boundSphere(const Prim& p, V3& c, float& r) {
    if (p.t == ELL || p.t == BOX) {
        c = p.c;
        r = p.t == ELL ? std::max(p.r[0], std::max(p.r[1], p.r[2]))
                       : std::sqrt(p.r[0] * p.r[0] + p.r[1] * p.r[1] + p.r[2] * p.r[2]);
    } else {
        c = (p.a + p.b) * 0.5f;
        float h = len(p.b - p.a) * 0.5f;
        r = p.t == CAP ? h + p.rad : std::sqrt(h * h + p.rad * p.rad);
    }
}

// ---------------------------------------------------------------------------
// Ray intersection
// ---------------------------------------------------------------------------
bool hitPrim(const Prim& p, V3 o, V3 d, float& t, V3& n) {
    const float EPS = 1e-4f;
    if (p.t == ELL) {
        V3 oc = o - p.c;
        V3 lo(dot(oc, p.ax[0]) / p.r[0], dot(oc, p.ax[1]) / p.r[1], dot(oc, p.ax[2]) / p.r[2]);
        V3 ld(dot(d, p.ax[0]) / p.r[0], dot(d, p.ax[1]) / p.r[1], dot(d, p.ax[2]) / p.r[2]);
        float a = dot(ld, ld), b = dot(lo, ld), c = dot(lo, lo) - 1;
        float disc = b * b - a * c;
        if (disc < 0) return false;
        t = (-b - std::sqrt(disc)) / a;
        if (t < EPS) return false;
        V3 lp = lo + ld * t;
        n = norm(p.ax[0] * (lp.x / p.r[0]) + p.ax[1] * (lp.y / p.r[1]) + p.ax[2] * (lp.z / p.r[2]));
        return true;
    }
    if (p.t == BOX) {
        float tn = -1e30f, tf = 1e30f;
        int axis = 0;
        float sgn = 1;
        for (int i = 0; i < 3; ++i) {
            float oo = dot(o - p.c, p.ax[i]), dd = dot(d, p.ax[i]);
            if (std::fabs(dd) < 1e-8f) {
                if (std::fabs(oo) > p.r[i]) return false;
                continue;
            }
            float t1 = (-p.r[i] - oo) / dd, t2 = (p.r[i] - oo) / dd;
            float s = dd > 0 ? -1.f : 1.f;
            if (t1 > t2) std::swap(t1, t2);
            if (t1 > tn) { tn = t1; axis = i; sgn = s; }
            if (t2 < tf) tf = t2;
            if (tn > tf) return false;
        }
        if (tn < EPS) return false;
        t = tn;
        n = p.ax[axis] * sgn;
        return true;
    }
    if (p.t == CAP) {
        V3 ba = p.b - p.a, oa = o - p.a;
        float baba = dot(ba, ba), bard = dot(ba, d), baoa = dot(ba, oa), rdoa = dot(d, oa), oaoa = dot(oa, oa);
        float A = baba - bard * bard;
        float best = 1e30f;
        if (A > 1e-7f) {
            float B = baba * rdoa - baoa * bard, C = baba * oaoa - baoa * baoa - p.rad * p.rad * baba;
            float h = B * B - A * C;
            if (h >= 0) {
                float tt = (-B - std::sqrt(h)) / A;
                float y = baoa + tt * bard;
                if (y > 0 && y < baba && tt > EPS) best = tt;
            }
        }
        if (best == 1e30f) {
            for (V3 e : {p.a, p.b}) {
                V3 oc = o - e;
                float b = dot(d, oc), c = dot(oc, oc) - p.rad * p.rad, h = b * b - c;
                if (h > 0) {
                    float tt = -b - std::sqrt(h);
                    if (tt > EPS && tt < best) best = tt;
                }
            }
        }
        if (best == 1e30f) return false;
        t = best;
        V3 pa = o + d * t - p.a;
        float hh = baba > 0 ? clampf(dot(pa, ba) / baba, 0, 1) : 0;
        n = norm(pa - ba * hh);
        return true;
    }
    // capped cylinder
    V3 ba = p.b - p.a, oc = o - p.a;
    float baba = dot(ba, ba), bard = dot(ba, d), baoc = dot(ba, oc);
    float k2 = baba - bard * bard, k1 = baba * dot(oc, d) - baoc * bard;
    float k0 = baba * dot(oc, oc) - baoc * baoc - p.rad * p.rad * baba;
    float best = 1e30f;
    V3 bn;
    if (k2 > 1e-7f) {
        float h = k1 * k1 - k2 * k0;
        if (h < 0) return false;
        h = std::sqrt(h);
        float tt = (-k1 - h) / k2;
        float y = baoc + tt * bard;
        if (y > 0 && y < baba && tt > EPS) {
            best = tt;
            bn = (oc + d * tt - ba * (y / baba)) * (1 / p.rad);
        }
    }
    if (best == 1e30f && std::fabs(bard) > 1e-8f) {
        // caps
        for (int cap = 0; cap < 2; ++cap) {
            float tt = ((cap ? baba : 0) - baoc) / bard;
            if (tt <= EPS || tt >= best) continue;
            V3 q = oc + d * tt - ba * (cap ? 1.f : 0.f);
            if (dot(q, q) <= p.rad * p.rad) {
                best = tt;
                bn = norm(ba) * (cap ? 1.f : -1.f);
            }
        }
    }
    if (best == 1e30f) return false;
    t = best;
    n = norm(bn);
    return true;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
struct Cam {
    V3 pos, fwd, right, up;
    bool persp = false;
    float focal = 160;   // perspective
    float scale = 1;     // ortho pixels per unit
    float vAspect = 1;   // perspective: vertical pixel stretch
    V3 light = V3(-0.45f, -0.75f, 0.55f);
    float edge = 2.5f;   // depth discontinuity threshold for inner outlines
};

Cam orthoCam(float pitchDeg = 0) {
    Cam c;
    float p = deg(pitchDeg);
    c.fwd = V3(0, std::cos(p), -std::sin(p));
    c.up = V3(0, std::sin(p), std::cos(p));
    c.right = V3(1, 0, 0);
    c.pos = c.fwd * -1000.f;
    c.light = norm(V3(-0.45f, -0.75f, 0.55f));
    return c;
}

// Projects a point to canvas pixel coordinates.
void project(const Cam& cam, V3 p, float ox, float oy, float& px, float& py) {
    V3 q = p - cam.pos;
    if (cam.persp) {
        float z = dot(q, cam.fwd);
        px = ox + dot(q, cam.right) * cam.focal / z;
        py = oy - dot(q, cam.up) * cam.focal / z / cam.vAspect;
    } else {
        px = ox + dot(q, cam.right) * cam.scale;
        py = oy - dot(q, cam.up) * cam.scale;
    }
}

Image render(const Model& m, const Cam& cam, int W, int H, float ox, float oy) {
    std::vector<float> depth((size_t)W * H, 1e30f);
    std::vector<int> pid((size_t)W * H, -1);
    std::vector<V3> nrm((size_t)W * H);
    for (size_t i = 0; i < m.prims.size(); ++i) {
        const Prim& p = m.prims[i];
        int x0 = 0, x1 = W - 1, y0 = 0, y1 = H - 1;
        if (!cam.persp) {
            V3 bc;
            float br;
            boundSphere(p, bc, br);
            float px, py;
            project(cam, bc, ox, oy, px, py);
            float rr = br * cam.scale + 1;
            x0 = std::max(0, (int)(px - rr)); x1 = std::min(W - 1, (int)(px + rr));
            y0 = std::max(0, (int)(py - rr)); y1 = std::min(H - 1, (int)(py + rr));
        }
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                float u = x + 0.5f - ox, v = oy - (y + 0.5f);
                V3 o, d;
                if (cam.persp) {
                    o = cam.pos;
                    d = norm(cam.fwd * cam.focal + cam.right * u + cam.up * (v * cam.vAspect));
                } else {
                    o = cam.pos + cam.right * (u / cam.scale) + cam.up * (v / cam.scale);
                    d = cam.fwd;
                }
                float t;
                V3 n;
                if (hitPrim(p, o, d, t, n)) {
                    size_t k = (size_t)y * W + x;
                    if (t < depth[k]) {
                        depth[k] = t;
                        pid[k] = (int)i;
                        nrm[k] = dot(n, d) > 0 ? -n : n;
                    }
                }
            }
    }
    Image img(W, H);
    std::vector<int> shade((size_t)W * H, 0);
    V3 L = norm(cam.light);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            size_t k = (size_t)y * W + x;
            if (pid[k] < 0) continue;
            const Mat& mt = m.mats[m.prims[pid[k]].mat];
            V3 n = nrm[k];
            float u = x + 0.5f - ox, v = oy - (y + 0.5f);
            V3 d = cam.persp ? norm(cam.fwd * cam.focal + cam.right * u + cam.up * (v * cam.vAspect)) : cam.fwd;
            float diff = std::max(0.f, dot(n, L));
            float b = 0.2f + 0.8f * diff;
            V3 h = norm(L - d);
            float spec = mt.spec * std::pow(std::max(0.f, dot(n, h)), 24.f);
            float s = (1 - b) * 12.5f * (1 - mt.emit) + mt.bias - spec * (mt.emit > 0 ? 2.f : 6.f);
            shade[k] = (int)std::lround(clampf(s, 0, 14));
        }
    // outlines
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            size_t k = (size_t)y * W + x;
            if (pid[k] < 0) continue;
            const Mat& mt = m.mats[m.prims[pid[k]].mat];
            int s = shade[k];
            bool outer = false, inner = false;
            const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
            for (int i = 0; i < 4; ++i) {
                int nx = x + dx[i], ny = y + dy[i];
                if (nx < 0 || ny < 0 || nx >= W || ny >= H) { outer = true; continue; }
                size_t kk = (size_t)ny * W + nx;
                if (pid[kk] < 0) outer = true;
                else if (depth[kk] < depth[k] - cam.edge) inner = true;
            }
            if (mt.emit < 0.5f) {
                if (outer) s = std::min(15, std::max(s, 10) + 3);
                else if (inner) s = std::min(14, s + 3);
            }
            img.px[k] = (int16_t)rampIndex(mt.ramp, s);
        }
    return img;
}

// ---------------------------------------------------------------------------
// Sprite output
// ---------------------------------------------------------------------------
struct SprOut {
    std::string name;
    Image img;
    int lo, to;
};
std::vector<SprOut> g_spr;

void addSprite(const std::string& name, const Image& canvas, int ox, int oy, int sink) {
    int x0, y0, x1, y1;
    if (!canvas.bounds(x0, y0, x1, y1)) { x0 = y0 = 0; x1 = y1 = 0; }
    g_spr.push_back({name, canvas.crop(x0, y0, x1, y1), ox - x0, oy - y0 - sink});
}

// Weapon sprite drawn in the 320x200 virtual screen (see THINGDEF.md).
void addPSprite(const std::string& name, const Image& canvas) {
    int x0, y0, x1, y1;
    if (!canvas.bounds(x0, y0, x1, y1)) { x0 = y0 = 0; x1 = y1 = 0; }
    g_spr.push_back({name, canvas.crop(x0, y0, x1, y1), 1 - x0, 32 - y0});
}

// ---------------------------------------------------------------------------
// Poses
// ---------------------------------------------------------------------------
struct Pose {
    int walk = -1;      // 0..3, -1 standing
    int attack = 0;     // 0 none, 1.. stage
    bool flash = false;
    bool pain = false;
    float kneel = 0;    // 0..1
    float slump = 0;    // forward bend (deg)
    float bob = 0;
    int var = 0;        // model-specific variant (wing frame, damage state...)
};

const float kStep[4] = {1, 0, -1, 0};

void legPair(Model& m, const Pose& p, float hipZ, float hipY, float footY, float stride, float lift, float l1,
             float l2, float ankleZ, float rThigh, float rShin, int matThigh, int matShin,
             const std::function<void(V3 ankle, float side)>& foot) {
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        float f = s > 0 ? fL : -fL;
        float l = 0;
        if (p.walk == 3 && s > 0) l = 1;
        if (p.walk == 1 && s < 0) l = 1;
        V3 hip(0, s * hipY, hipZ);
        V3 ankle(f * stride + l * 2 - p.kneel * stride * 0.6f, s * footY, ankleZ + l * lift);
        V3 knee = ikJoint(hip, ankle, l1, l2, V3(1, 0, 0));
        m.cap(hip, knee, rThigh, matThigh);
        m.cap(knee, ankle, rShin, matShin);
        foot(ankle, s);
        (void)knee;
    }
}

// ---------------------------------------------------------------------------
// Trooper: armoured soldier with a rifle (hitscan)
// ---------------------------------------------------------------------------
void buildTrooper(Model& m, const Pose& p) {
    int armor = m.mat(OLIVE, 1.5f, 0, 0.35f);
    int armorD = m.mat(OLIVE, 4.0f, 0, 0.2f);
    int suit = m.mat(GRAY, 7.5f);
    int boot = m.mat(GRAY, 9.5f, 0, 0.3f);
    int visor = m.mat(TEAL, 1.5f, 0.6f, 1.0f);
    int gun = m.mat(STEEL, 3.5f, 0, 0.8f);
    int glove = m.mat(GRAY, 9.0f);
    int accent = m.mat(RUST, 2.5f, 0, 0.3f);
    int flash = m.mat(HOT, 2, 1.0f);

    float hipZ = 27 - p.kneel * 12;
    legPair(m, p, hipZ, 5.5f, 6, 8, 5, 13, 13, 4, 3.6f, 3.2f, suit, suit, [&](V3 a, float) {
        m.box(a + V3(1.8f, 0, -1.4f), V3(4.8f, 2.9f, 2.6f), boot);
    });
    // knee pads (re-solve to place them)
    {
        float fL = p.walk >= 0 ? kStep[p.walk] : 0;
        for (int si = 0; si < 2; ++si) {
            float s = si == 0 ? 1.f : -1.f, f = s > 0 ? fL : -fL, l = 0;
            if ((p.walk == 3 && s > 0) || (p.walk == 1 && s < 0)) l = 1;
            V3 hip(0, s * 5.5f, hipZ), ankle(f * 8 + l * 2 - p.kneel * 4.8f, s * 6, 4 + l * 5);
            V3 knee = ikJoint(hip, ankle, 13, 13, V3(1, 0, 0));
            m.sph(knee + V3(1.6f, 0, 0.4f), 2.7f, armor);
        }
    }
    float lean = (p.pain ? -18.f : 0.f) + p.slump;
    m.push(rotAbout(V3(0, 0, hipZ + 3), rotY(deg(lean))));
    m.ell(V3(0, 0, hipZ + 1.5f), V3(5, 8, 3.8f), suit);
    m.box(V3(0.5f, 0, hipZ + 4), V3(5.6f, 8.3f, 1.2f), accent);
    m.ell(V3(0.5f, 0, hipZ + 8), V3(5.2f, 7.2f, 4.6f), suit);
    m.ell(V3(0.5f, 0, hipZ + 15), V3(7.5f, 10.5f, 7.8f), armor);
    m.box(V3(5.2f, 0, hipZ + 15.5f), V3(2, 7, 5.5f), armor, rotY(deg(-8)));
    m.box(V3(-7, 0, hipZ + 15), V3(3, 6, 6.5f), armorD);
    for (float s : {1.f, -1.f}) m.ell(V3(0.5f, s * 10.5f, hipZ + 20), V3(4.6f, 3.8f, 3.2f), armor);
    m.cyl(V3(0, 0, hipZ + 21), V3(0.5f, 0, hipZ + 24), 2.6f, suit);
    m.push(rotAbout(V3(0.5f, 0, hipZ + 23), rotY(deg(p.pain ? -14.f : 0.f))));
    m.ell(V3(1, 0, hipZ + 27), V3(5.6f, 5.2f, 5.4f), armor);
    m.box(V3(5.2f, 0, hipZ + 27), V3(1.1f, 3.9f, 1.5f), visor);
    m.ell(V3(3.5f, 0, hipZ + 23.8f), V3(3, 4, 1.8f), armorD);
    m.box(V3(0.5f, 0, hipZ + 32.2f), V3(3.5f, 1, 0.8f), accent);
    m.pop();

    // rifle
    bool aim = p.attack > 0;
    float bob = p.walk >= 0 ? ((p.walk & 1) ? 0.8f : -0.4f) : 0;
    Xf g;
    if (aim) g = Xf{ident(), V3(9, -3.5f, hipZ + 15.5f)};
    else if (p.pain) g = Xf{rotY(deg(-35)), V3(6, -4, hipZ + 13)};
    else g = Xf{rotY(deg(14)), V3(8, -3.5f, hipZ + 11 + bob)};
    m.push(g);
    m.box(V3(3, 0, 1.2f), V3(9.5f, 2.0f, 2.4f), gun);
    m.box(V3(-6.5f, 0, 0.3f), V3(3.5f, 1.6f, 2.2f), gun);
    m.cyl(V3(12, 0, 2), V3(21, 0, 2), 1.3f, gun);
    m.box(V3(3.5f, 0, -2.6f), V3(1.7f, 1.3f, 2.6f), gun);
    m.box(V3(3, 0, 3.6f), V3(2, 0.6f, 0.5f), gun);
    m.box(V3(6, 1.6f, 1.5f), V3(1.5f, 0.12f, 0.35f), visor);
    if (p.flash) {
        m.ell(V3(23.5f, 0, 2), V3(4.5f, 3.2f, 3.2f), flash);
        m.ell(V3(21.5f, 0, 2), V3(1.5f, 5.5f, 1.2f), flash);
    }
    m.pop();
    V3 handR = g.p(V3(-0.5f, 0, -1.5f)), handL = g.p(V3(9, 0, -0.8f));
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(0.5f, s * 10, hipZ + 18.5f);
        V3 hand = s > 0 ? handL : handR;
        V3 el = ikJoint(sh, hand, 8.5f, 8.5f, V3(-0.3f, s * 1.0f, -0.6f));
        m.cap(sh, el, 3.2f, armorD);
        m.cap(el, hand, 2.8f, suit);
        m.sph(el, 2.3f, armor);
        m.sph(hand, 2.3f, glove);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Husk: hulking mutant brute (melee)
// ---------------------------------------------------------------------------
void buildHusk(Model& m, const Pose& p) {
    int skin = m.mat(OLIVE, 2.5f, 0, 0.15f);
    int skinD = m.mat(OLIVE, 5.0f);
    int bone = m.mat(BONE, 1.5f, 0, 0.3f);
    int plate = m.mat(RUST, 3.0f, 0, 0.45f);
    int mouth = m.mat(RED, 7.0f);
    int eye = m.mat(YELLOW, 1.5f, 0.9f);

    float hipZ = 25 - p.kneel * 13;
    legPair(m, p, hipZ, 8.5f, 10, 10, 6, 12.5f, 12.5f, 4.5f, 5.8f, 4.6f, skin, skin, [&](V3 a, float s) {
        m.ell(a + V3(3, 0, -2), V3(6.5f, 4.2f, 3), skinD);
        for (int i = -1; i <= 1; ++i) m.cap(a + V3(7, i * 2.2f, -2.5f), a + V3(10, i * 2.6f, -3.5f), 0.9f, bone);
        (void)s;
    });
    float hunch = 22;
    if (p.attack == 1) hunch = 5;
    if (p.attack == 2) hunch = 26;
    if (p.attack == 3) hunch = 34;
    if (p.pain) hunch = 2;
    hunch += p.slump;
    m.push(rotAbout(V3(0, 0, hipZ + 2), rotY(deg(hunch))));
    m.ell(V3(0, 0, hipZ + 2), V3(7, 11, 6), skinD);
    m.ell(V3(2, 0, hipZ + 9), V3(8.5f, 10.5f, 8), skin);
    m.ell(V3(2.5f, 0, hipZ + 20), V3(11, 14.5f, 10.5f), skin);
    m.ell(V3(-5, 0, hipZ + 23), V3(8, 11.5f, 8.5f), skin);
    for (float s : {1.f, -1.f}) m.ell(V3(8, s * 5.5f, hipZ + 20), V3(4, 6, 5), skin);
    for (int i = 0; i < 5; ++i)
        m.cap(V3(-11.5f + i * 0.3f, 0, hipZ + 13 + i * 4), V3(-17.5f + i * 0.6f, 0, hipZ + 16 + i * 4.5f), 1.3f, bone);
    for (float s : {1.f, -1.f}) {
        m.ell(V3(0, s * 15, hipZ + 28), V3(6.5f, 5.5f, 3), plate, rotX(deg(s * 20)));
        m.cap(V3(-1, s * 16, hipZ + 30), V3(-3, s * 19, hipZ + 35), 1.1f, bone);
    }
    // head
    float mouthOpen = (p.attack >= 2 || p.pain) ? 1.f : 0.f;
    m.push(rotAbout(V3(10, 0, hipZ + 24), rotY(deg(p.pain ? -18.f : (p.attack == 1 ? -12.f : 0.f)))));
    m.ell(V3(13, 0, hipZ + 25), V3(6, 6, 5.5f), skin);
    m.ell(V3(17.5f, 0, hipZ + 27), V3(2.5f, 6, 2), skinD);
    m.ell(V3(16.5f, 0, hipZ + 20.5f - mouthOpen * 1.5f), V3(4.5f, 5.2f, 2.6f), skin);
    m.box(V3(19, 0, hipZ + 22.2f - mouthOpen * 0.6f), V3(1.2f, 3.6f, 1.0f + mouthOpen * 0.8f), mouth);
    for (int i = -2; i <= 2; ++i) {
        m.box(V3(19.9f, i * 1.3f, hipZ + 23.2f), V3(0.5f, 0.4f, 0.7f), bone);
        m.box(V3(19.6f, i * 1.3f + 0.6f, hipZ + 21.2f - mouthOpen * 1.4f), V3(0.5f, 0.4f, 0.6f), bone);
    }
    for (float s : {1.f, -1.f}) {
        m.sph(V3(18.8f, s * 2.5f, hipZ + 25.6f), 1.3f, eye);
        m.cap(V3(14, s * 4, hipZ + 29.5f), V3(12, s * 7.5f, hipZ + 33.5f), 1.2f, bone);
    }
    m.pop();
    // arms (in torso frame)
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(1, s * 15.5f, hipZ + 24);
        float swing = s > 0 ? -fL : fL;
        V3 hand(8 + swing * 7, s * 18, hipZ + 2);
        if (p.attack == 1) hand = V3(2, s * 17, hipZ + 44);
        if (p.attack == 2) hand = V3(23, s * 12, hipZ + 30);
        if (p.attack == 3) hand = V3(24, -s * 3, hipZ + 12);
        if (p.pain) hand = V3(-1, s * 22, hipZ + 14);
        V3 el = ikJoint(sh, hand, 11, 11, V3(-1, s * 0.8f, -0.2f));
        m.cap(sh, el, 4.6f, skin);
        m.cap(el, hand, 4.2f, skin);
        m.sph(sh, 6.2f, skin);
        m.sph(hand, 4.3f, skinD);
        V3 dir = norm(norm(hand - el) + V3(0, 0, -0.4f));
        V3 side = norm(cross(dir, V3(0, 0, 1)));
        for (int c = -1; c <= 1; ++c) {
            V3 b0 = hand + side * (c * 1.9f) + dir * 2.5f;
            m.cap(b0, b0 + dir * 6.5f + V3(0, 0, -1.5f), 0.85f, bone);
        }
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Drone: floating machine (plasma bolts)
// ---------------------------------------------------------------------------
void buildDrone(Model& m, const Pose& p) {
    int shell = m.mat(STEEL, 2.0f, 0, 0.8f);
    int ring = m.mat(RUST, 3.0f, 0, 0.5f);
    int dark = m.mat(GRAY, 10.0f, 0, 0.3f);
    int eye = m.mat(RED, p.attack ? 1.5f : 3.0f, p.attack ? 1.0f : 0.7f, 1.0f);
    int pupil = m.mat(YELLOW, p.attack ? 0.5f : 2.0f, 1.0f);
    int glow = m.mat(TEAL, 2, 0.9f);
    int tip = m.mat(PURPLE, 1.5f, 1.0f);
    int light = m.mat(RED, 2, 1.0f);
    float zc = 26 + p.bob;
    if (p.pain) m.push(rotAbout(V3(0, 0, zc), rotX(deg(22)) * rotY(deg(-12))));
    m.sph(V3(0, 0, zc), 13.5f, shell);
    m.ell(V3(-1, 0, zc + 5), V3(11, 11, 9), shell);
    m.ell(V3(0, 0, zc - 1.5f), V3(17.5f, 17.5f, 3.2f), ring);
    for (int i = 0; i < 8; ++i) {
        float a = i * PI / 4 + PI / 8;
        m.sph(V3(17.4f * std::cos(a), 17.4f * std::sin(a), zc - 1.5f), 1.3f, dark);
    }
    m.ell(V3(10.5f, 0, zc + 1), V3(4.5f, 8.2f, 8.2f), dark);
    m.ell(V3(13.2f, 0, zc + 1), V3(2, 6.5f, 6.5f), eye);
    m.sph(V3(14.6f, 0, zc + 1), p.pain ? 1.5f : 2.6f, pupil);
    for (float s : {1.f, -1.f}) {
        m.box(V3(-1, s * 15.5f, zc - 4), V3(4, 2.8f, 3), shell);
        m.cyl(V3(-3, s * 18.5f, zc - 4.5f), V3(12, s * 18.5f, zc - 4.5f), 2.6f, dark);
        m.cyl(V3(10, s * 18.5f, zc - 4.5f), V3(12.5f, s * 18.5f, zc - 4.5f), 3.1f, ring);
        if (p.attack) m.sph(V3(12.8f, s * 18.5f, zc - 4.5f), 2.2f, tip);
        if (p.flash) m.ell(V3(16.5f, s * 18.5f, zc - 4.5f), V3(4.5f, 3, 3), tip);
    }
    m.cyl(V3(-5, 4, zc + 11), V3(-7, 5, zc + 19), 0.7f, dark);
    m.sph(V3(-7.2f, 5.1f, zc + 20), 1.4f, light);
    m.cyl(V3(0, 0, zc - 11.5f), V3(0, 0, zc - 16), 5, dark);
    m.ell(V3(0, 0, zc - 16.8f), V3(3.8f, 3.8f, 1.6f), glow);
    if (p.pain) m.pop();
}

void buildDroneWreck(Model& m) {
    int shell = m.mat(STEEL, 4.0f, 0, 0.6f);
    int ring = m.mat(RUST, 5.0f, 0, 0.4f);
    int dark = m.mat(GRAY, 11.0f);
    int ember = m.mat(HOT, 3, 0.5f);
    m.ell(V3(-4, -3, 5), V3(11, 12, 6), shell, rotX(deg(15)));
    m.ell(V3(8, 7, 4), V3(8, 9, 4.5f), shell, rotY(deg(-20)));
    m.ell(V3(0, 0, 2), V3(17, 17, 2.2f), ring, rotX(deg(6)));
    m.cyl(V3(-14, 10, 2.5f), V3(-2, 18, 2.5f), 2.4f, dark);
    m.cyl(V3(10, -14, 2.2f), V3(20, -6, 2.2f), 2.4f, dark);
    m.sph(V3(2, 1, 8), 2.5f, ember);
}

// ---------------------------------------------------------------------------
// Warden: armoured giant with a cannon arm and a claw arm
// ---------------------------------------------------------------------------
void buildWarden(Model& m, const Pose& p) {
    int armor = m.mat(RUST, 2.5f, 0, 0.55f);
    int armorD = m.mat(RUST, 5.5f, 0, 0.3f);
    int body = m.mat(GRAY, 9.0f, 0, 0.1f);
    int glow = m.mat(HOT, p.pain ? 6.f : 4.f, 0.95f);
    int horn = m.mat(BONE, 2.5f, 0, 0.3f);
    int cannon = m.mat(STEEL, 4.0f, 0, 0.7f);
    int claw = m.mat(BONE, 1.0f, 0, 0.4f);
    int flash = m.mat(HOT, 2, 1.0f);

    float hipZ = 46 - p.kneel * 22;
    legPair(m, p, hipZ, 12.5f, 13.5f, 13, 7, 22, 22, 6, 7.5f, 6.5f, body, armorD, [&](V3 a, float) {
        m.box(a + V3(4, 0, -3), V3(9.5f, 5.5f, 3.2f), armor);
        for (int i = -1; i <= 1; ++i) m.cap(a + V3(12.5f, i * 3.2f, -3.5f), a + V3(16, i * 3.6f, -5.2f), 1.4f, claw);
    });
    {
        float fL = p.walk >= 0 ? kStep[p.walk] : 0;
        for (int si = 0; si < 2; ++si) {
            float s = si == 0 ? 1.f : -1.f, f = s > 0 ? fL : -fL, l = 0;
            if ((p.walk == 3 && s > 0) || (p.walk == 1 && s < 0)) l = 1;
            V3 hip(0, s * 12.5f, hipZ), ankle(f * 13 + l * 2 - p.kneel * 7.8f, s * 13.5f, 6 + l * 7);
            V3 knee = ikJoint(hip, ankle, 22, 22, V3(1, 0, 0));
            m.sph(knee + V3(2.5f, 0, 0.5f), 6.6f, armor);
            m.ell(V3(0, s * 13, hipZ - 3), V3(8, 6, 7), armor);
        }
    }
    float lean = (p.pain ? -14.f : 0.f) + (p.attack ? 4.f : 0.f) + p.slump;
    m.push(rotAbout(V3(0, 0, hipZ + 4), rotY(deg(lean))));
    m.ell(V3(0, 0, hipZ + 2), V3(9, 15, 6), armorD);
    m.ell(V3(1, 0, hipZ + 12), V3(10, 13.5f, 9), body);
    m.ell(V3(1, 0, hipZ + 26), V3(15, 21, 14.5f), armor);
    for (float s : {1.f, -1.f}) m.box(V3(12, s * 7.5f, hipZ + 29), V3(2.5f, 6, 8), armorD, rotZ(deg(s * 15)));
    m.ell(V3(13.5f, 0, hipZ + 24), V3(3, 6.5f, 6.5f), body);
    m.sph(V3(15.5f, 0, hipZ + 24), 4, glow);
    for (float s : {1.f, -1.f}) {
        m.ell(V3(0, s * 24, hipZ + 37), V3(10.5f, 9, 7), armor);
        m.cap(V3(0, s * 26, hipZ + 43), V3(-3, s * 31, hipZ + 53), 2.2f, horn);
        m.cap(V3(6, s * 25, hipZ + 42), V3(5, s * 29, hipZ + 50), 1.8f, horn);
    }
    m.cyl(V3(2, 0, hipZ + 37), V3(4, 0, hipZ + 42), 5, body);
    m.push(rotAbout(V3(3, 0, hipZ + 40), rotY(deg(p.pain ? -15.f : 0.f))));
    m.ell(V3(5, 0, hipZ + 46), V3(8, 7.5f, 8), armor);
    m.box(V3(11.5f, 0, hipZ + 44.5f), V3(2, 5.5f, 4.5f), body);
    m.box(V3(13.6f, 0, hipZ + 46), V3(0.6f, 4.5f, 0.9f), glow);
    m.box(V3(11, 0, hipZ + 40.5f), V3(3, 4.5f, 1.5f), armorD);
    for (float s : {1.f, -1.f}) {
        m.cap(V3(3, s * 5.5f, hipZ + 51), V3(-3, s * 12, hipZ + 57), 2.6f, horn);
        m.cap(V3(-3, s * 12, hipZ + 57), V3(-2, s * 14.5f, hipZ + 66), 1.9f, horn);
        m.cap(V3(-2, s * 14.5f, hipZ + 66), V3(0, s * 15, hipZ + 70), 1.2f, horn);
    }
    m.pop();
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    // cannon arm (right, -y)
    {
        V3 sh(0, -24, hipZ + 33);
        V3 el, c1;
        float swing = fL;
        if (p.attack) { el = V3(4, -27, hipZ + 24); c1 = V3(34, -25, hipZ + 25); }
        else if (p.pain) { el = V3(-2, -30, hipZ + 22); c1 = V3(14, -34, hipZ + 30); }
        else { el = V3(2 + swing * 4, -27, hipZ + 20); c1 = V3(24 + swing * 6, -27, hipZ + 11); }
        V3 dir = norm(c1 - el);
        m.cap(sh, el, 7, body);
        m.ell((sh + el) * 0.5f, V3(6.5f, 6.5f, 8), armor);
        m.cyl(el, c1, 5.8f, cannon);
        m.cyl(el + (c1 - el) * 0.3f, el + (c1 - el) * 0.3f + dir * 3, 6.6f, armorD);
        m.cyl(c1 - dir * 2.5f, c1, 6.8f, armorD);
        if (p.attack >= 2) m.sph(c1 + dir * 0.3f, 3.6f, glow);
        if (p.flash) m.ell(c1 + dir * 6, V3(7, 6, 6), flash);
    }
    // claw arm (left, +y)
    {
        V3 sh(0, 24, hipZ + 33);
        float swing = -fL;
        V3 hand(10 + swing * 8, 28, hipZ + 0);
        if (p.attack) hand = V3(18, 24, hipZ + 18);
        if (p.pain) hand = V3(2, 32, hipZ + 8);
        V3 el = ikJoint(sh, hand, 16, 16, V3(-1, 0.6f, 0));
        m.cap(sh, el, 7, body);
        m.cap(el, hand, 6, armorD);
        m.sph(hand, 5.5f, armor);
        V3 dir = norm(norm(hand - el) + V3(0, 0, -0.3f));
        V3 side = norm(cross(dir, V3(0, 0, 1)));
        for (int c = -1; c <= 1; ++c) {
            V3 b0 = hand + side * (c * 2.8f) + dir * 3;
            m.cap(b0, b0 + dir * 11 + V3(0, 0, -2), 1.6f, claw);
        }
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Gunner: heavily armoured soldier with a rotary arm-cannon (burst hitscan)
// ---------------------------------------------------------------------------
void buildGunner(Model& m, const Pose& p) {
    int plate = m.mat(STEEL, 3.0f, 0, 0.75f);
    int plateD = m.mat(STEEL, 6.5f, 0, 0.5f);
    int olive = m.mat(OLIVE, 3.0f, 0, 0.35f);
    int suit = m.mat(GRAY, 9.0f, 0, 0.1f);
    int visor = m.mat(ORANGE, 1.0f, 0.9f, 1.0f);
    int gun = m.mat(GRAY, 5.5f, 0, 0.85f);
    int gunD = m.mat(GRAY, 10.0f, 0, 0.4f);
    int flash = m.mat(HOT, 2, 1.0f);

    float hipZ = 26 - p.kneel * 12;
    legPair(m, p, hipZ, 7, 8, 7, 4, 13, 13, 4.5f, 5.0f, 4.6f, suit, plateD, [&](V3 a, float) {
        m.box(a + V3(2.2f, 0, -1.8f), V3(6, 3.8f, 3.2f), gunD);
        m.box(a + V3(4.5f, 0, 0.6f), V3(2.5f, 3.4f, 1.2f), plate);
    });
    {
        float fL = p.walk >= 0 ? kStep[p.walk] : 0;
        for (int si = 0; si < 2; ++si) {
            float s = si == 0 ? 1.f : -1.f, f = s > 0 ? fL : -fL, l = 0;
            if ((p.walk == 3 && s > 0) || (p.walk == 1 && s < 0)) l = 1;
            V3 hip(0, s * 7, hipZ), ankle(f * 7 + l * 2 - p.kneel * 4.2f, s * 8, 4.5f + l * 4);
            V3 knee = ikJoint(hip, ankle, 13, 13, V3(1, 0, 0));
            m.box(knee + V3(2.6f, 0, 0.8f), V3(2.2f, 3.8f, 3.8f), plate);
            m.ell((hip + knee) * 0.5f + V3(1.5f, 0, 0), V3(4, 4.6f, 6), plateD);
        }
    }
    float lean = (p.pain ? -16.f : 0.f) + p.slump + (p.attack ? 4.f : 0.f);
    m.push(rotAbout(V3(0, 0, hipZ + 3), rotY(deg(lean))));
    m.ell(V3(0, 0, hipZ + 1.5f), V3(6, 9.5f, 4), suit);
    m.box(V3(0.5f, 0, hipZ + 4.5f), V3(6.5f, 10.2f, 1.5f), olive);
    m.ell(V3(0.5f, 0, hipZ + 9), V3(6, 8.5f, 5), suit);
    m.ell(V3(1, 0, hipZ + 17), V3(9, 12.5f, 9), plate);
    m.box(V3(7.4f, 0, hipZ + 17.5f), V3(2.2f, 8.5f, 6.5f), olive, rotY(deg(-10)));
    m.box(V3(8.4f, 0, hipZ + 11.5f), V3(1.4f, 6.5f, 1.2f), plateD);
    m.box(V3(-8.5f, 0, hipZ + 18), V3(3.5f, 8, 7.5f), plateD);
    for (float s : {1.f, -1.f}) m.cyl(V3(-11.5f, s * 4.5f, hipZ + 13), V3(-11.5f, s * 4.5f, hipZ + 27), 1.9f, gun);
    for (float s : {1.f, -1.f}) {
        m.ell(V3(0.5f, s * 13.5f, hipZ + 22.5f), V3(6.8f, 5.8f, 5.0f), plate);
        m.box(V3(0.5f, s * 15.8f, hipZ + 19.2f), V3(6.4f, 2.0f, 1.5f), olive);
    }
    m.cyl(V3(0.5f, 0, hipZ + 25), V3(1, 0, hipZ + 27.5f), 3.2f, suit);
    m.push(rotAbout(V3(1, 0, hipZ + 26), rotY(deg(p.pain ? -14.f : 0.f))));
    m.ell(V3(1, 0, hipZ + 30.5f), V3(5.8f, 5.4f, 5.0f), plate);
    m.box(V3(6.0f, 0, hipZ + 31), V3(0.8f, 3.8f, 0.8f), visor);
    m.box(V3(4.9f, 0, hipZ + 27.6f), V3(1.8f, 3.9f, 1.7f), plateD);
    m.box(V3(-0.5f, 0, hipZ + 35.4f), V3(4.4f, 1.0f, 0.9f), olive);
    for (float s : {1.f, -1.f}) m.box(V3(0.5f, s * 5.2f, hipZ + 30), V3(3.6f, 0.8f, 3.4f), plateD);
    m.pop();

    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    // rotary cannon on the right arm (-y)
    {
        V3 sh(0.5f, -13.5f, hipZ + 21);
        V3 el, dir;
        if (p.attack) { el = sh + V3(4, -1.5f, -7); dir = V3(1, 0, 0.02f); }
        else if (p.pain) { el = sh + V3(-2, -3, -6.5f); dir = V3(0.5f, -0.35f, 0.75f); }
        else { el = sh + V3(2 + fL * 2.5f, -1.5f, -8.5f); dir = V3(1, 0, -0.42f); }
        dir = norm(dir);
        m.cap(sh, el, 3.9f, suit);
        m.sph(el, 3.8f, plateD);
        V3 h0 = el - dir * 1.5f, h1 = el + dir * 8;
        m.cyl(h0, h1, 4.8f, gunD);
        m.cyl(h1, h1 + dir * 2.5f, 5.4f, plate);
        V3 side = norm(cross(dir, V3(0, 0, 1)));
        V3 up2 = norm(cross(side, dir));
        float spin = p.flash ? deg(45) : (p.walk >= 0 ? deg(20.f * p.walk) : 0);
        V3 b0 = h1 + dir * 2.5f, b1 = h1 + dir * 16;
        for (int k = 0; k < 4; ++k) {
            float a = spin + k * PI / 2;
            V3 off = side * (std::cos(a) * 2.4f) + up2 * (std::sin(a) * 2.4f);
            m.cyl(b0 + off, b1 + off, 1.2f, gun);
        }
        m.cyl(b0 + dir * 5, b0 + dir * 6.4f, 3.9f, plateD);
        m.cyl(b1 - dir * 1.6f, b1, 4.0f, gunD);
        if (p.flash) {
            m.ell(b1 + dir * 4.5f, V3(4.8f, 3.8f, 3.8f), flash);
            m.ell(b1 + dir * 2, V3(1.5f, 5.8f, 1.5f), flash);
        }
        m.cap(V3(-8, -6, hipZ + 15), el + V3(-1, -2.5f, 1), 1.1f, olive);
    }
    // left arm with a heavy gauntlet
    {
        V3 sh(0.5f, 13.5f, hipZ + 21);
        V3 hand(5 - fL * 5, 15.5f, hipZ + 6);
        if (p.attack) hand = V3(9, 6, hipZ + 13);
        if (p.pain) hand = V3(-3, 19, hipZ + 11);
        V3 el = ikJoint(sh, hand, 9, 9, V3(-0.4f, 1, -0.4f));
        m.cap(sh, el, 3.7f, suit);
        m.cap(el, hand, 3.5f, olive);
        m.ell((el + hand) * 0.5f, V3(3.8f, 3.8f, 4.4f), plate);
        m.sph(hand, 3.1f, gunD);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Charger: low, wide quadruped with a bone battering plate (charge + bite)
// attack: 1 wind-up, 2 gallop (stretched), 3 gallop (gathered), 4 bite
// ---------------------------------------------------------------------------
void buildCharger(Model& m, const Pose& p) {
    int hide = m.mat(RED, 6.5f, 0, 0.15f);
    int hideD = m.mat(RED, 9.0f, 0, 0.1f);
    int bone = m.mat(BONE, 1.5f, 0, 0.35f);
    int boneD = m.mat(BONE, 4.5f, 0, 0.25f);
    int eye = m.mat(GREEN, 1.0f, 0.95f);
    int mouth = m.mat(RED, 11.0f);
    int tooth = m.mat(BONE, 0.5f);
    float bodyPitch = 0, headPitch = 0, crouch = 0, jaw = 0, fFront = 0, fRear = 0;
    if (p.attack == 1) { bodyPitch = 8; headPitch = 16; crouch = 4; }
    if (p.attack == 2) { bodyPitch = 3; headPitch = 20; fFront = 11; fRear = -11; }
    if (p.attack == 3) { bodyPitch = -3; headPitch = 20; fFront = -5; fRear = 6; crouch = 2; }
    if (p.attack == 4) { headPitch = -16; jaw = 1; }
    if (p.pain) { bodyPitch = -10; headPitch = -20; jaw = 1; }
    bodyPitch += p.slump;
    float bodyZ = 28 - crouch - p.kneel * 12;
    struct Leg { float x, y; int phase; };
    const Leg legs[4] = {{14, 11, 0}, {14, -11, 1}, {-15, 11, 1}, {-15, -11, 0}};
    for (const Leg& lg : legs) {
        float sgn = lg.phase ? -1.f : 1.f;
        float f = p.walk >= 0 ? kStep[p.walk] * sgn : 0;
        float lift = 0;
        if (p.walk >= 0 && ((p.walk == 3 && lg.phase == 0) || (p.walk == 1 && lg.phase == 1))) lift = 1;
        if (p.attack == 2) lift = 0.7f;
        float gx = lg.x > 0 ? fFront : fRear;
        V3 hip(lg.x, lg.y, bodyZ - 4 + (lg.x > 0 ? -bodyPitch : bodyPitch) * 0.12f);
        V3 foot(lg.x + f * 6 + gx, lg.y * 1.1f, 2.5f + lift * 4);
        V3 knee = ikJoint(hip, foot, 13.5f, 13.5f, V3(lg.x > 0 ? -1.f : 1.f, 0, 0));
        m.cap(hip, knee, 5.4f, hide);
        m.cap(knee, foot, 4.2f, hideD);
        m.ell(foot + V3(1.5f, 0, -0.8f), V3(4.4f, 3.8f, 2.2f), boneD);
        for (int c = -1; c <= 1; c += 2) m.cap(foot + V3(4.2f, c * 1.7f, -1.2f), foot + V3(6.8f, c * 2.0f, -2.2f), 0.9f, bone);
    }
    m.push(rotAbout(V3(0, 0, bodyZ), rotY(deg(bodyPitch))));
    m.ell(V3(-3, 0, bodyZ), V3(21, 13.5f, 12), hide);
    m.ell(V3(10, 0, bodyZ + 2), V3(11, 15, 12.5f), hide);
    m.ell(V3(-4, 0, bodyZ - 7), V3(16, 9, 5), hideD);
    for (int i = 0; i < 5; ++i) {
        float x = 12 - i * 7.5f;
        float z = bodyZ + 10.5f - std::fabs(i - 1.5f) * 0.8f;
        m.ell(V3(x, 0, z), V3(5.5f, 12.f - i * 0.8f, 3.2f), (i % 2) ? boneD : bone, rotY(deg(-12)));
    }
    for (int i = 0; i < 4; ++i)
        m.cap(V3(10.f - i * 8, 0, bodyZ + 13), V3(6.5f - i * 8, 0, bodyZ + 17.5f - i * 0.6f), 1.4f, bone);
    m.cap(V3(-21, 0, bodyZ + 2), V3(-29, 0, bodyZ - 2), 3.2f, hide);
    m.cap(V3(-29, 0, bodyZ - 2), V3(-35, 0, bodyZ - 7 + (p.walk >= 0 ? kStep[p.walk] * 1.5f : 0)), 2.0f, hideD);
    m.cap(V3(-35, 0, bodyZ - 7), V3(-38.5f, 0, bodyZ - 5.5f), 1.4f, bone);
    // head with a broad battering plate
    m.push(rotAbout(V3(18, 0, bodyZ + 1), rotY(deg(headPitch))));
    m.ell(V3(23, 0, bodyZ - 1), V3(7.5f, 9, 7), hide);
    m.ell(V3(27.5f, 0, bodyZ - 6 - jaw * 1.8f), V3(5.5f, 6.8f, 3), hideD);
    m.box(V3(31.2f, 0, bodyZ - 4.0f - jaw * 0.8f), V3(1.2f, 4.8f, 0.8f + jaw * 1.4f), mouth);
    for (int i = -2; i <= 2; ++i) {
        m.box(V3(32.2f, i * 1.8f, bodyZ - 2.8f), V3(0.6f, 0.5f, 0.9f), tooth);
        m.box(V3(31.8f, i * 1.8f + 0.9f, bodyZ - 5.4f - jaw * 2.2f), V3(0.6f, 0.5f, 0.8f), tooth);
    }
    for (float s : {1.f, -1.f}) m.sph(V3(29.6f, s * 6.4f, bodyZ + 0.6f), 1.8f, eye);
    m.ell(V3(26.5f, 0, bodyZ + 5.5f), V3(4.2f, 14.f, 7.5f), bone, rotY(deg(-30)));
    m.ell(V3(23, 0, bodyZ + 9), V3(5, 11, 4.5f), boneD, rotY(deg(-40)));
    for (float s : {1.f, -1.f}) {
        m.cap(V3(27, s * 12.5f, bodyZ + 1), V3(34, s * 14, bodyZ - 3), 2.1f, bone);
        m.cap(V3(34, s * 14, bodyZ - 3), V3(37, s * 13.5f, bodyZ - 2), 1.3f, bone);
    }
    m.pop();
    m.pop();
}

// ---------------------------------------------------------------------------
// Leaper: skinny, long-limbed pouncer with hooked fore-claws
// attack: 1 crouch, 2 airborne, 3 claw slash
// ---------------------------------------------------------------------------
void buildLeaper(Model& m, const Pose& p) {
    int skin = m.mat(TEAL, 6.5f, 0, 0.3f);
    int skinD = m.mat(TEAL, 9.5f, 0, 0.2f);
    int belly = m.mat(GRAY, 4.5f, 0, 0.2f);
    int claw = m.mat(BONE, 1.5f, 0, 0.5f);
    int eye = m.mat(YELLOW, 0.8f, 1.0f);
    int crest = m.mat(PURPLE, 6.0f, 0, 0.3f);
    float hipZ = 20, bodyPitch = -22, headPitch = 0, legExt = 0, crouchK = 0;
    int reach = 0;
    if (p.attack == 1) { hipZ = 13; bodyPitch = -6; crouchK = 1; }
    if (p.attack == 2) { hipZ = 20; bodyPitch = 4; legExt = 1; reach = 1; }
    if (p.attack == 3) { bodyPitch = -15; reach = 2; }
    if (p.pain) { bodyPitch = -38; headPitch = -25; }
    hipZ -= p.kneel * 9;
    bodyPitch += p.slump;
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        float f = s > 0 ? fL : -fL;
        float lift = ((p.walk == 3 && s > 0) || (p.walk == 1 && s < 0)) ? 1.f : 0.f;
        V3 hip(0, s * 4.5f, hipZ);
        V3 toe(f * 8 + 6 - legExt * 20 - crouchK * 2, s * 6, lift * 4 + legExt * 7);
        V3 hock(toe.x - 7 + legExt * 3, s * 6, toe.z + 6 - crouchK * 2.5f);
        V3 knee = ikJoint(hip, hock, 10, 10, V3(1, 0, 0.2f));
        m.cap(hip, knee, 3.4f, skin);
        m.cap(knee, hock, 2.2f, skinD);
        m.cap(hock, toe, 1.6f, skinD);
        for (int c = -1; c <= 1; ++c) m.cap(toe, toe + V3(3.6f, c * 1.6f, -0.8f), 0.7f, claw);
    }
    m.push(rotAbout(V3(0, 0, hipZ), rotY(deg(bodyPitch))));
    m.ell(V3(0, 0, hipZ + 1), V3(5, 5, 4), skinD);
    m.ell(V3(7, 0, hipZ + 3), V3(9, 4.6f, 4.8f), skin);
    m.ell(V3(8, 0, hipZ + 0.8f), V3(7, 3.4f, 2.6f), belly);
    m.ell(V3(13, 0, hipZ + 4), V3(4.5f, 5.2f, 4.5f), skin);
    for (int i = 0; i < 4; ++i)
        m.cap(V3(11.f - i * 3.6f, 0, hipZ + 7.5f), V3(8.5f - i * 3.6f, 0, hipZ + 11.f), 0.8f, crest);
    float tw = p.walk >= 0 ? fL * 2.f : (legExt ? -2.f : 0.f);
    m.cap(V3(-4, 0, hipZ + 1), V3(-13, 0, hipZ + 1.5f), 2.2f, skin);
    m.cap(V3(-13, 0, hipZ + 1.5f), V3(-22, tw, hipZ + 3.5f), 1.4f, skinD);
    m.cap(V3(-22, tw, hipZ + 3.5f), V3(-27.5f, tw * 1.6f, hipZ + 6.5f), 0.8f, crest);
    m.cap(V3(15, 0, hipZ + 5.5f), V3(20, 0, hipZ + 9), 2.0f, skin);
    m.push(rotAbout(V3(20, 0, hipZ + 9), rotY(deg(headPitch - bodyPitch * 0.8f))));
    m.ell(V3(24, 0, hipZ + 10), V3(5.8f, 2.8f, 2.4f), skin);
    m.ell(V3(25, 0, hipZ + 8.4f), V3(4.4f, 2.2f, 1.2f), skinD);
    for (float s : {1.f, -1.f}) {
        m.ell(V3(25.8f, s * 2.0f, hipZ + 11), V3(1.7f, 0.8f, 0.9f), eye);
        m.cap(V3(21, s * 1.5f, hipZ + 12), V3(15.5f, s * 2.8f, hipZ + 15.5f), 0.7f, crest);
    }
    m.pop();
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(13, s * 4.4f, hipZ + 3);
        V3 el(9, s * 6.5f, hipZ - 4), wr(15, s * 5.5f, hipZ - 1);
        if (reach == 1) { el = V3(18, s * 6, hipZ + 3); wr = V3(26, s * 5.5f, hipZ + 3); }
        if (reach == 2 && s > 0) { el = V3(17, s * 7.5f, hipZ + 8); wr = V3(25, s * 3.5f, hipZ + 4); }
        if (p.pain) { el = V3(10, s * 8, hipZ - 2); wr = V3(12, s * 9, hipZ + 3.5f); }
        m.cap(sh, el, 1.9f, skin);
        m.cap(el, wr, 1.5f, skinD);
        V3 d = norm(wr - el);
        V3 tip = wr + d * 5.5f + V3(0, 0, 2);
        m.cap(wr, tip, 1.0f, claw);
        m.cap(tip, tip + d * 1.0f + V3(0.5f, 0, -3.8f), 0.75f, claw);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Swarmer: small flying bio-mechanical stinger. var = wing frame (0 up, 1 down)
// attack: 1 curl, 2 sting
// ---------------------------------------------------------------------------
void buildSwarmer(Model& m, const Pose& p) {
    int shell = m.mat(STEEL, 6.0f, 0, 0.8f);
    int shellL = m.mat(STEEL, 3.0f, 0, 0.9f);
    int glow = m.mat(ORANGE, 1.5f, 0.85f);
    int band = m.mat(GRAY, 11.0f, 0, 0.3f);
    int eye = m.mat(TEAL, 1.0f, 1.0f);
    int wing = m.mat(BLUE, 1.5f, 0.35f, 1.0f);
    int sting = m.mat(GRAY, 12.0f, 0, 0.6f);
    float zc = 13 + p.bob;
    float curl = p.attack == 1 ? 35.f : (p.attack == 2 ? 62.f : 0.f);
    float tilt = p.pain ? 25.f : (p.attack == 2 ? 12.f : 0.f);
    m.push(rotAbout(V3(0, 0, zc), rotY(deg(tilt)) * rotX(deg(p.pain ? 18.f : 0.f))));
    m.ell(V3(0, 0, zc), V3(4.8f, 3.8f, 3.8f), shell);
    m.box(V3(0, 0, zc + 3.2f), V3(3.2f, 2.4f, 0.8f), shellL);
    m.ell(V3(5.5f, 0, zc + 0.5f), V3(3, 3.2f, 2.8f), shellL);
    for (float s : {1.f, -1.f}) {
        m.sph(V3(7, s * 2, zc + 1.2f), 1.5f, eye);
        m.cap(V3(8, s * 1.2f, zc - 1), V3(10.2f, s * 0.5f, zc - 3.2f), 0.5f, sting);
        m.cap(V3(6, s * 1.5f, zc + 3), V3(9, s * 3.8f, zc + 6.5f), 0.35f, band);
    }
    m.push(rotAbout(V3(-3.5f, 0, zc), rotY(deg(curl))));
    m.ell(V3(-9, 0, zc - 1), V3(6.5f, 4.6f, 4.6f), glow);
    for (int i = 0; i < 3; ++i)
        m.ell(V3(-6.5f - i * 2.6f, 0, zc - 1), V3(0.7f, 4.9f - i * 0.4f, 4.9f - i * 0.4f), band);
    m.cap(V3(-15, 0, zc - 2), V3(-19.5f, 0, zc - 4.5f), 0.8f, sting);
    m.pop();
    for (int k = 0; k < 3; ++k)
        for (float s : {1.f, -1.f}) {
            V3 a(2.f - k * 2.2f, s * 2.8f, zc - 2.5f);
            V3 b = a + V3(1.f - k, s * 2.5f, -4.5f);
            m.cap(a, b, 0.45f, band);
            m.cap(b, b + V3(1.2f, s * 0.4f, -2.5f), 0.35f, band);
        }
    float flap = p.var == 0 ? 34.f : -14.f;
    for (float s : {1.f, -1.f}) {
        m.push(rotAbout(V3(0, s * 2.5f, zc + 3), rotX(deg(s * flap))));
        m.ell(V3(-2, s * 9.5f, zc + 3.5f), V3(4.2f, 7.5f, 0.4f), wing, rotZ(deg(s * 12)));
        m.ell(V3(-4.5f, s * 7, zc + 3.2f), V3(3, 5, 0.35f), wing, rotZ(deg(s * 30)));
        m.pop();
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Spitter: bloated biped with an acid sac (spread of acid globs)
// attack: 1 inflate, 2 spit. var 1 = sac burst (death)
// ---------------------------------------------------------------------------
void buildSpitter(Model& m, const Pose& p) {
    int skin = m.mat(OLIVE, 3.5f, 0, 0.25f);
    int skinD = m.mat(OLIVE, 6.5f, 0, 0.15f);
    int belly = m.mat(YELLOW, 5.5f, 0, 0.3f);
    int sac = m.mat(GREEN, 1.5f, 0.75f, 0.9f);
    int vein = m.mat(GREEN, 9.0f);
    int eye = m.mat(RED, 2.0f, 0.8f);
    int mouth = m.mat(GREEN, 1.5f, 0.9f);
    int nail = m.mat(BONE, 3.0f);
    float inf = p.attack == 1 ? 1.12f : (p.attack == 2 ? 0.95f : 1.0f);
    float hipZ = 18 - p.kneel * 9;
    legPair(m, p, hipZ, 8, 10, 8.5f, 5.5f, 9.5f, 9.5f, 3.5f, 5.0f, 4.0f, skinD, skinD, [&](V3 a, float) {
        m.ell(a + V3(3, 0, -1.8f), V3(5.5f, 4.2f, 2.2f), skinD);
        for (int c = -1; c <= 1; ++c) m.cap(a + V3(7, c * 2.f, -2.5f), a + V3(9, c * 2.4f, -3), 0.8f, nail);
    });
    float lean = (p.pain ? -14.f : 0.f) + p.slump + (p.attack == 2 ? 10.f : 0.f);
    m.push(rotAbout(V3(0, 0, hipZ), rotY(deg(lean))));
    V3 bc(2, 0, hipZ + 13);
    m.ell(bc, V3(13 * inf, 14 * inf, 13 * inf), skin);
    m.ell(V3(7, 0, hipZ + 10), V3(9 * inf, 11 * inf, 9.5f * inf), belly);
    for (int i = 0; i < 9; ++i) {
        float a = deg(20.f + i * 37.f), zz = (i % 3 - 1) * 6.f;
        float rr = std::sqrt(std::max(0.f, 1 - zz * zz / 169.f));
        m.sph(bc + V3(12.6f * rr * std::cos(a) * inf, 13.6f * rr * std::sin(a) * inf, zz * inf), 1.5f, skinD);
    }
    if (p.var == 0) {
        V3 sc(-10, 0, hipZ + 25);
        m.sph(sc, 8.8f * inf, sac);
        for (int k = 0; k < 5; ++k) {
            float a = k * 1.25f;
            V3 v0 = sc + V3(std::cos(a) * 3, std::sin(a) * 8.5f * inf, 6 * inf);
            V3 v1 = sc + V3(std::cos(a) * 7 * inf, std::sin(a) * 6.5f * inf, -4);
            m.cap(v0, v1, 0.5f, vein);
        }
        for (float s : {1.f, -1.f}) m.cap(sc + V3(5, s * 4, 5), V3(9, s * 3.5f, hipZ + 28), 1.4f, vein);
    } else {
        m.ell(V3(-10, 0, hipZ + 21), V3(7, 7, 3), vein);
    }
    m.ell(V3(10, 0, hipZ + 25), V3(6, 7, 5), skin);
    for (float s : {1.f, -1.f}) m.sph(V3(14.6f, s * 3.4f, hipZ + 27.8f), 1.2f, eye);
    V3 sn0(13.5f, 0, hipZ + 23);
    V3 dir = p.attack == 2 ? V3(1, 0, 0.05f) : (p.attack == 1 ? V3(1, 0, 0.35f) : V3(1, 0, -0.5f));
    dir = norm(dir);
    m.cyl(sn0, sn0 + dir * 7, 2.5f, skinD);
    m.cyl(sn0 + dir * 7, sn0 + dir * 8.6f, 3.1f, skin);
    m.sph(sn0 + dir * 8.7f, 1.7f, mouth);
    if (p.flash) {
        m.ell(sn0 + dir * 12.5f, V3(3.5f, 3, 3), sac);
        m.sph(sn0 + dir * 16.5f, 1.8f, sac);
    }
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(5, s * 12.5f, hipZ + 16);
        V3 hand(10 + (s > 0 ? -fL : fL) * 3, s * 14, hipZ + 6);
        if (p.pain) hand = V3(4, s * 18, hipZ + 13);
        if (p.attack) hand = V3(12, s * 10, hipZ + 11);
        V3 el = ikJoint(sh, hand, 6, 6, V3(-0.4f, s, -0.3f));
        m.cap(sh, el, 2.6f, skinD);
        m.cap(el, hand, 2.2f, skinD);
        for (int c = -1; c <= 1; ++c) m.cap(hand, hand + V3(2.5f, c * 1.2f, -1.5f), 0.6f, nail);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Mortar: squat tripod walker with a launcher tube (lobbed shells)
// ---------------------------------------------------------------------------
void buildMortar(Model& m, const Pose& p) {
    int hull = m.mat(RUST, 3.0f, 0, 0.5f);
    int hullD = m.mat(RUST, 6.0f, 0, 0.35f);
    int steel = m.mat(STEEL, 3.5f, 0, 0.8f);
    int steelD = m.mat(STEEL, 7.5f, 0, 0.5f);
    int dark = m.mat(GRAY, 11.0f, 0, 0.3f);
    int lamp = m.mat(RED, 1.5f, 1.0f);
    int haz = m.mat(YELLOW, 3.0f, 0, 0.3f);
    int flash = m.mat(HOT, 2, 1.0f);
    float bob = p.walk >= 0 ? ((p.walk & 1) ? 1.4f : 0.f) : 0;
    float bodyZ = 30 + bob - p.kneel * 10 - (p.attack ? 3.f : 0.f);
    float tilt = p.pain ? -12.f : (p.attack ? 6.f : 0.f);
    const float angs[3] = {180, 55, -55};
    for (int i = 0; i < 3; ++i) {
        float a = deg(angs[i]);
        V3 dv(std::cos(a), std::sin(a), 0);
        float lift = 0, fwd = 0;
        if (p.walk >= 0) {
            if ((p.walk == 0 && i == 1) || (p.walk == 1 && i == 0) || (p.walk == 2 && i == 2)) lift = 5;
            fwd = (i == 0 ? -1.f : 1.f) * kStep[p.walk] * 3;
        }
        V3 hip = V3(0, 0, bodyZ + 2) + dv * 11;
        V3 knee = V3(fwd * 0.5f, 0, bodyZ + 9 + lift * 0.6f) + dv * 22;
        V3 foot = dv * 27 + V3(fwd, 0, 1.5f + lift);
        m.cap(hip, knee, 3.0f, steel);
        m.cyl(hip, hip + (knee - hip) * 0.4f, 4.2f, steelD);
        m.sph(knee, 3.8f, hullD);
        m.cap(knee, foot + V3(0, 0, 2), 2.5f, steel);
        m.cyl(foot + V3(0, 0, -1.5f), foot + V3(0, 0, 1.5f), 5.0f, dark);
    }
    m.push(rotAbout(V3(0, 0, bodyZ), rotY(deg(tilt))));
    m.cyl(V3(0, 0, bodyZ - 6), V3(0, 0, bodyZ + 9), 14, hull);
    m.cyl(V3(0, 0, bodyZ - 8), V3(0, 0, bodyZ - 6), 12, steelD);
    m.ell(V3(0, 0, bodyZ + 9), V3(14, 14, 5), hullD);
    for (int k = 0; k < 6; ++k) {
        float a = k * PI / 3 + PI / 6;
        m.box(V3(14.2f * std::cos(a), 14.2f * std::sin(a), bodyZ + 1.5f), V3(1.2f, 2.4f, 7.5f), steelD, rotZ(a));
    }
    m.cyl(V3(0, 0, bodyZ + 4), V3(0, 0, bodyZ + 6), 14.4f, haz);
    m.box(V3(13.8f, 0, bodyZ + 1), V3(1.6f, 4.2f, 2.6f), dark);
    m.sph(V3(15.3f, 0, bodyZ + 1), 1.9f, lamp);
    m.cyl(V3(-6, 8, bodyZ + 12), V3(-7, 9, bodyZ + 22), 0.5f, dark);
    m.sph(V3(-7, 9, bodyZ + 22.5f), 1.0f, lamp);
    float tubeTilt = p.attack ? 18.f : 6.f;
    m.push(rotAbout(V3(0, 0, bodyZ + 11), rotY(deg(tubeTilt))));
    m.box(V3(0, 0, bodyZ + 13), V3(5.5f, 6.5f, 3), steelD);
    m.cyl(V3(0, 0, bodyZ + 12), V3(0, 0, bodyZ + 32), 4.6f, steel);
    m.cyl(V3(0, 0, bodyZ + 18), V3(0, 0, bodyZ + 20), 5.3f, hullD);
    m.cyl(V3(0, 0, bodyZ + 29), V3(0, 0, bodyZ + 33), 5.5f, steelD);
    if (p.flash) {
        m.ell(V3(0, 0, bodyZ + 39), V3(5.5f, 5.5f, 6.5f), flash);
        m.ell(V3(0, 0, bodyZ + 34.5f), V3(8.5f, 8.5f, 2), flash);
    }
    m.pop();
    m.pop();
}

void buildMortarWreck(Model& m) {
    int hull = m.mat(RUST, 5.5f, 0, 0.4f);
    int steel = m.mat(STEEL, 6.0f, 0, 0.6f);
    int dark = m.mat(GRAY, 11.5f);
    int ember = m.mat(HOT, 3, 0.6f);
    m.cyl(V3(-2, 2, 6), V3(4, -3, 18), 13, hull);
    m.cyl(V3(14, -14, 3), V3(30, -6, 4), 4.2f, steel);
    for (float a : {150.f, 60.f, -70.f}) {
        V3 dv(std::cos(deg(a)), std::sin(deg(a)), 0);
        m.cap(dv * 10 + V3(0, 0, 3), dv * 26 + V3(0, 0, 2), 2.6f, steel);
        m.cyl(dv * 28 + V3(0, 0, 0), dv * 28 + V3(0, 0, 2.5f), 4.6f, dark);
    }
    m.sph(V3(2, 0, 20), 3.0f, ember);
}

// ===========================================================================
// Horror wave: original creatures built on horror-film tropes
// ===========================================================================

// ---------------------------------------------------------------------------
// Wretch: emaciated contorted crawler on all fours, limbs bent back and up.
// attack: 1 crouch (pre-lunge), 2 airborne lunge, 3 bite
// ---------------------------------------------------------------------------
void buildWretch(Model& m, const Pose& p) {
    int skin = m.mat(GRAY, 2.2f, 0, 0.3f);
    int skinD = m.mat(GRAY, 5.0f, 0, 0.2f);
    int scar = m.mat(RED, 2.5f, 0.35f, 0.3f);
    int rib = m.mat(BONE, 0.8f, 0, 0.35f);
    int eye = m.mat(MAGENTA, 0.2f, 1.0f);
    int mouth = m.mat(RED, 10.5f);
    int tooth = m.mat(BONE, 0.4f);
    float bodyZ = 21, pitch = -6, headPitch = 12, crouch = 0, stretch = 0, bite = 0;
    if (p.attack == 1) { bodyZ = 13; pitch = -14; headPitch = -14; crouch = 1; }
    if (p.attack == 2) { bodyZ = 22; pitch = 4; headPitch = -4; stretch = 1; bite = 0.6f; }
    if (p.attack == 3) { pitch = 10; headPitch = -18; bite = 1; }
    if (p.pain) { pitch = -22; headPitch = -42; bite = 1; }
    bodyZ -= p.kneel * 11;
    pitch += p.slump;
    Xf bodyX = rotAbout(V3(0, 0, bodyZ), rotY(deg(pitch)));
    struct L { float hx, hy; bool front; int phase; };
    const L limbs[4] = {{9, 5.5f, true, 0}, {9, -5.5f, true, 1}, {-10, 4.5f, false, 1}, {-10, -4.5f, false, 0}};
    for (const L& lb : limbs) {
        float s = lb.hy > 0 ? 1.f : -1.f;
        float sgn = lb.phase ? -1.f : 1.f;
        float f = p.walk >= 0 ? kStep[p.walk] * sgn : 0;
        float lift = (p.walk >= 0 && ((p.walk == 3 && lb.phase == 0) || (p.walk == 1 && lb.phase == 1))) ? 1.f : 0.f;
        V3 sh = bodyX.p(V3(lb.hx, lb.hy, bodyZ + 1));
        V3 foot = lb.front ? V3(lb.hx + 9 + f * 6, s * 12.5f, 1.5f + lift * 4) : V3(lb.hx - 7 + f * 6, s * 11.5f, 1.5f + lift * 4);
        if (crouch > 0) foot = lb.front ? V3(lb.hx + 7, s * 14, 1.5f) : V3(lb.hx - 3, s * 14, 1.5f);
        if (stretch > 0) foot = lb.front ? V3(lb.hx + 21, s * 7.5f, bodyZ - 1) : V3(lb.hx - 19, s * 7, bodyZ + 3);
        if (p.pain && lb.front) foot = V3(lb.hx + 4, s * 17, 6);
        V3 bend(lb.front ? -0.5f : 0.6f, s * 1.0f, 1.3f);
        V3 joint = ikJoint(sh, foot, 13, 15, bend);
        m.cap(sh, joint, 2.1f, skin);
        m.cap(joint, foot, 1.6f, skinD);
        m.sph(joint, 2.3f, skinD);
        V3 mid = (sh + joint) * 0.5f;
        m.cap(mid + V3(0, 0, 1.8f), mid + V3(1.5f, s * 0.6f, 2.2f), 0.4f, scar);
        float dx = lb.front ? 1.f : -1.f;
        for (int c = -1; c <= 1; ++c) m.cap(foot, foot + V3(dx * 4.5f, c * 1.7f, -0.9f), 0.6f, skin);
    }
    m.push(bodyX);
    m.ell(V3(0, 0, bodyZ), V3(12.5f, 5.6f, 4.6f), skin);
    m.ell(V3(-9, 0, bodyZ - 0.3f), V3(5.5f, 5.8f, 4.6f), skinD);
    m.ell(V3(7, 0, bodyZ + 0.6f), V3(6, 7.2f, 5.0f), skin);
    for (int i = 0; i < 7; ++i) {
        float x = 9.f - i * 2.8f;
        m.sph(V3(x, 0, bodyZ + 3.9f), 1.25f, rib);
        if (i < 5)
            for (float s : {1.f, -1.f}) m.cap(V3(x, 0, bodyZ + 3.6f), V3(x - 1.4f, s * 5.2f, bodyZ + 0.8f), 0.6f, rib);
    }
    for (float s : {1.f, -1.f}) {
        m.cap(V3(7, s * 4.9f, bodyZ + 0.5f), V3(-7, s * 5.1f, bodyZ + 1.5f), 0.42f, scar);
        for (int k = 0; k < 6; ++k) {
            float x = 6 - k * 2.4f;
            m.cap(V3(x - 0.4f, s * 4.4f, bodyZ - 0.3f), V3(x + 0.4f, s * 5.6f, bodyZ + 2.4f), 0.28f, scar);
        }
    }
    m.cap(V3(11, 0, bodyZ + 1), V3(15, 0, bodyZ - 0.5f), 2.0f, skin);
    m.push(rotAbout(V3(15, 0, bodyZ - 0.5f), rotY(deg(headPitch))));
    float gape = 0.6f + bite * 0.6f;
    m.ell(V3(18.8f, 0, bodyZ - 0.5f), V3(5.6f, 4.7f, 5.2f), skin);
    m.ell(V3(21.5f, 0, bodyZ - 5.2f - gape * 2.0f), V3(3.4f, 3.3f, 1.6f), skinD);
    m.box(V3(23.4f, 0, bodyZ - 3.4f - gape * 1.0f), V3(0.9f, 2.6f, 0.7f + gape * 1.5f), mouth);
    for (int i = -2; i <= 2; ++i) {
        m.box(V3(24.2f, i * 1.0f, bodyZ - 2.2f), V3(0.4f, 0.35f, 0.8f), tooth);
        m.box(V3(23.9f, i * 1.0f + 0.5f, bodyZ - 4.6f - gape * 2.2f), V3(0.4f, 0.35f, 0.7f), tooth);
    }
    for (float s : {1.f, -1.f}) {
        m.ell(V3(23.0f, s * 2.0f, bodyZ + 0.6f), V3(1.1f, 1.5f, 1.4f), eye);
        m.ell(V3(21.8f, s * 2.6f, bodyZ + 2.3f), V3(1.6f, 1.2f, 0.5f), skinD);  // furrowed brow
    }
    // stitched scalp
    m.cap(V3(15.0f, 0, bodyZ + 4.5f), V3(22.0f, 0, bodyZ + 3.2f), 0.45f, scar);
    for (int k = 0; k < 5; ++k) {
        float x = 15.6f + k * 1.5f;
        m.cap(V3(x, -1.1f, bodyZ + 3.8f), V3(x + 0.3f, 1.1f, bodyZ + 4.6f), 0.28f, scar);
    }
    m.pop();
    m.pop();
}

// ---------------------------------------------------------------------------
// Hollowman: very tall featureless figure in a tattered violet-black coat with a
// high flared collar and a glowing seam down its blank face.
// attack: 1 rake wind-up, 2 rake, 3 blink (face seam blazing, arms wrapped)
// ---------------------------------------------------------------------------
void buildHollowman(Model& m, const Pose& p) {
    int coat = m.mat(PURPLE, 10.0f, 0, 0.25f);
    int coatD = m.mat(PURPLE, 12.5f, 0, 0.15f);
    int lining = m.mat(MAGENTA, 5.0f, 0.25f, 0.4f);
    int face = m.mat(BONE, 0.2f, 0.45f, 0.7f);
    int seam = m.mat(MAGENTA, p.attack == 3 ? 0.0f : 0.8f, 1.0f);
    int hand = m.mat(BONE, 1.2f, 0.05f, 0.45f);
    int leg = m.mat(GRAY, 12.5f, 0, 0.35f);
    float hipZ = 32 - p.kneel * 16;
    legPair(m, p, hipZ, 3.5f, 4, 5, 3, 16.5f, 16.5f, 2, 1.8f, 1.5f, leg, leg,
            [&](V3 a, float) { m.ell(a + V3(2.5f, 0, -1), V3(4.2f, 1.6f, 1.2f), leg); });
    float lean = (p.pain ? -16.f : 0.f) + p.slump + (p.attack == 2 ? 10.f : 0.f);
    m.push(rotAbout(V3(0, 0, hipZ), rotY(deg(lean))));
    float z = hipZ - 32;  // offset so the coat follows the hip height
    float sway = p.walk >= 0 ? kStep[p.walk] * 1.5f : 0;
    for (int i = 0; i < 9; ++i) {  // smooth coat tapering out towards the hem
        float t = i / 8.f;
        float cz = z + 60 - t * 44;
        m.ell(V3(-0.5f * t - sway * 0.3f * t, sway * 0.4f * t, cz), V3(5.4f + t * 3.2f, 8.4f + t * 3.4f, 10.0f),
              i < 5 ? coat : coatD);
    }
    for (float sd : {1.f, -1.f}) m.ell(V3(0, sd * 8.2f, z + 60), V3(4.2f, 3.8f, 3.2f), coatD);
    for (int k = 0; k < 16; ++k) {
        float a = deg(k * 22.5f + 11.f);
        float ln = 6 + hashf(k, 0, 9100) * 11;
        m.box(V3(std::cos(a) * 8.0f - 1 - sway * 0.4f, std::sin(a) * 11.0f + sway * 0.3f, z + 14.5f - ln / 2),
              V3(0.7f, 1.3f, ln / 2), (k % 3) ? coatD : coat, rotZ(a));
    }
    m.box(V3(6.2f, 0, z + 36), V3(0.6f, 2.0f, 15), lining);
    for (int k = 0; k < 12; ++k) {
        float a = deg(k * 30.f);
        if (std::cos(a) > 0.6f) continue;  // open at the front
        m.box(V3(std::cos(a) * 5.2f, std::sin(a) * 5.6f, z + 68), V3(0.6f, 2.2f, 6.5f), k % 2 ? coat : lining,
              rotZ(a) * rotY(deg(-28)));
    }
    m.cap(V3(0, 0, z + 62), V3(0.5f, 0, z + 67), 1.6f, face);
    float tilt = p.pain ? -26.f : (p.attack == 3 ? 0.f : 10.f);
    m.push(rotAbout(V3(0.5f, 0, z + 68.5f), rotX(deg(tilt)) * rotY(deg(p.pain ? -20.f : 0.f))));
    m.ell(V3(1, 0, z + 74), V3(5.0f, 4.6f, 7.4f), face);
    m.cap(V3(5.9f, 0, z + 80.5f), V3(5.9f, 0, z + 68.0f), 0.55f, seam);
    m.pop();
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(0, s * 8.6f, z + 60);
        V3 hnd(3 + (s > 0 ? -fL : fL) * 3, s * 10.5f, z + 22);
        if (p.attack == 1 && s < 0) hnd = V3(6, s * 9, z + 74);
        if (p.attack == 2 && s < 0) hnd = V3(19, -1, z + 42);
        if (p.attack == 3) hnd = V3(7, -s * 3.5f, z + 47);
        if (p.pain) hnd = V3(-2, s * 15, z + 34);
        V3 el = ikJoint(sh, hnd, 20, 20, V3(-0.3f, s, -0.2f));
        m.cap(sh, el, 2.3f, coat);
        m.cap(el, hnd, 1.9f, coat);
        m.sph(hnd, 1.7f, hand);
        V3 dir = norm(hnd - el);
        V3 side = norm(cross(dir, V3(0, 0, 1)));
        if (len(side) < 0.1f) side = V3(0, 1, 0);
        for (int c = -2; c <= 1; ++c) {
            V3 b0 = hnd + side * (c * 0.9f + 0.45f);
            m.cap(b0, b0 + dir * 9.5f + side * (c * 0.8f), 0.42f, hand);
        }
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Marionette: possessed porcelain puppet hanging from glowing strings.
// attack: 1 strings jerk the arms up, 2 needle volley (arms flung wide)
// ---------------------------------------------------------------------------
void buildMarionette(Model& m, const Pose& p) {
    int porc = m.mat(BONE, 0.5f, 0.05f, 1.0f);
    int porcD = m.mat(BONE, 2.8f, 0, 0.8f);
    int crack = m.mat(GRAY, 12.5f);
    int dress = m.mat(RED, 3.2f, 0, 0.4f);
    int dressD = m.mat(RED, 7.0f, 0, 0.3f);
    int lace = m.mat(BONE, 1.6f, 0, 0.3f);
    int eye = m.mat(MAGENTA, 0.1f, 1.0f);
    int str = m.mat(MAGENTA, 1.5f, 0.9f);
    int hair = m.mat(PURPLE, 12.0f, 0, 0.6f);
    int flash = m.mat(MAGENTA, 0.0f, 1.0f);
    float z0 = 12 + p.bob;
    float ph = p.walk >= 0 ? kStep[p.walk] : 0;
    float headTilt = p.pain ? -34.f : 18.f + ph * 6;
    // skirt and bodice
    m.ell(V3(0, 0, z0 + 22), V3(4.6f, 5.6f, 6), dress);
    m.ell(V3(0, 0, z0 + 14), V3(8.5f, 9, 7), dress);
    for (int k = 0; k < 14; ++k) {
        float a = k * 2 * PI / 14;
        m.sph(V3(std::cos(a) * 8.2f, std::sin(a) * 8.6f, z0 + 8.6f), 2.0f, (k % 2) ? dressD : lace);
    }
    for (int k = 0; k < 10; ++k) {
        float a = k * 2 * PI / 10;
        m.sph(V3(std::cos(a) * 3.8f + 0.3f, std::sin(a) * 4.6f, z0 + 27.6f), 1.2f, lace);
    }
    V3 knees[2], hands[2];
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        float sw = (s > 0 ? ph : -ph) * 1.5f;
        V3 hip(0, s * 2.6f, z0 + 9);
        V3 knee(0.8f + sw, s * 3.0f, z0 + 1.5f);
        V3 foot(1.2f + sw * 1.6f, s * 3.0f, z0 - 5.5f);
        if (p.attack == 1) { knee = V3(2.5f, s * 3.5f, z0 + 3); foot = V3(1, s * 3.2f, z0 - 3); }
        m.cap(hip, knee, 1.3f, porc);
        m.sph(knee, 1.6f, porcD);
        m.cap(knee, foot, 1.1f, porc);
        m.ell(foot + V3(1.0f, 0, -0.6f), V3(2.0f, 1.1f, 1.0f), dressD);
        knees[si] = knee;
        V3 sh(0, s * 5.4f, z0 + 25);
        V3 hd(1.2f - sw, s * 6.8f, z0 + 13);
        if (p.attack == 1) hd = V3(2, s * 9.5f, z0 + 37);
        if (p.attack == 2) hd = V3(4.5f, s * 15, z0 + 26);
        if (p.pain) hd = V3(-2, s * 9, z0 + 19 + s * 6);
        V3 el = ikJoint(sh, hd, 6.8f, 6.8f, V3(0.3f, s, -0.1f));
        m.sph(sh, 1.7f, porcD);
        m.cap(sh, el, 1.2f, porc);
        m.sph(el, 1.4f, porcD);
        m.cap(el, hd, 1.05f, porc);
        m.ell(hd, V3(1.4f, 0.9f, 1.8f), porc);
        if (p.flash) m.sph(hd + V3(1.5f, 0, 0), 2.4f, flash);
        hands[si] = hd;
    }
    m.cyl(V3(0, 0, z0 + 27), V3(0, 0, z0 + 29.6f), 1.2f, porcD);
    Xf headX = rotAbout(V3(0, 0, z0 + 29.5f), rotX(deg(headTilt)));
    m.push(headX);
    m.ell(V3(0.5f, 0, z0 + 34.5f), V3(4.6f, 4.3f, 5.1f), porc);
    m.ell(V3(-0.9f, 0, z0 + 36), V3(4.5f, 4.8f, 4.9f), hair);
    m.box(V3(2.4f, 0, z0 + 38.6f), V3(1.8f, 4.2f, 1.1f), hair);
    for (float s : {1.f, -1.f}) {
        m.ell(V3(4.7f, s * 1.8f, z0 + 34.8f), V3(0.6f, 1.15f, 1.35f), eye);
        m.sph(V3(4.4f, s * 2.7f, z0 + 32.7f), 0.75f, dress);
    }
    m.box(V3(5.0f, 0, z0 + 31.5f), V3(0.22f, 1.2f, 0.25f), dressD);
    m.cap(V3(4.1f, -0.6f, z0 + 38.4f), V3(5.0f, 0.5f, z0 + 35.8f), 0.22f, crack);
    m.cap(V3(5.0f, 0.5f, z0 + 35.8f), V3(4.8f, 1.6f, z0 + 33.6f), 0.2f, crack);
    m.cap(V3(4.8f, 1.6f, z0 + 33.6f), V3(5.0f, 1.1f, z0 + 31.2f), 0.18f, crack);
    m.cap(V3(5.0f, 0.5f, z0 + 35.8f), V3(4.6f, -1.9f, z0 + 34.5f), 0.18f, crack);
    m.pop();
    // strings rise out of the top of the frame
    std::vector<V3> anchors = {headX.p(V3(0.5f, 0, z0 + 39.5f)), hands[0], hands[1], knees[0], knees[1]};
    for (size_t i = 0; i < anchors.size(); ++i) {
        V3 a = anchors[i];
        if (p.var == 0) m.cap(a, V3(a.x * 0.5f, a.y * 0.55f, 160), 0.5f, str);
        else if (p.var == 1) m.cap(a, a + V3(-1 + (float)i, 0.5f * (float)i - 1, 9 + 3 * (float)(i % 2)), 0.5f, str);  // snapped
    }
}

// ---------------------------------------------------------------------------
// Spider legs shared by the Broodmother and its Brood.
// ---------------------------------------------------------------------------
void spiderLegs(Model& m, const Pose& p, float S, float bodyZ, float bodyX, int legM, int legD, int tipM, float curl) {
    const float hx[4] = {9, 4, -1, -6};
    for (int i = 0; i < 4; ++i)
        for (int si = 0; si < 2; ++si) {
            float s = si == 0 ? 1.f : -1.f;
            int phase = (i + si) % 2;
            float sgn = phase ? -1.f : 1.f;
            float f = p.walk >= 0 ? kStep[p.walk] * sgn : 0;
            float lift = (p.walk >= 0 && ((p.walk == 3 && phase == 0) || (p.walk == 1 && phase == 1))) ? 1.f : 0.f;
            V3 hip(bodyX + hx[i] * S, s * 6.5f * S, bodyZ);
            V3 foot(bodyX + (hx[i] + 17 - i * 11.5f) * S + f * 4 * S, s * (27 - std::fabs(i - 1.5f) * 3.0f) * S,
                    (0.8f + lift * 3.5f) * S);
            if (curl > 0) {
                V3 tuck(bodyX + hx[i] * 0.6f * S, s * 5 * S, bodyZ * 0.5f);
                foot = foot + (tuck - foot) * curl;
            }
            V3 knee = ikJoint(hip, foot, 17 * S, 19 * S, V3(0, s * 0.15f, 1));
            m.cap(hip, knee, 1.7f * S, legM);
            m.sph(knee, 2.0f * S, legD);
            m.cap(knee, foot, 1.15f * S, legD);
            m.cap(foot, foot + norm(foot - knee) * (2.2f * S), 0.8f * S, tipM);
            if (i == 0 || i == 2) m.sph((hip + knee) * 0.5f + V3(0, 0, 1.2f * S), 0.9f * S, tipM);  // markings
        }
}

// ---------------------------------------------------------------------------
// Broodmother: bloated arachnid with a glowing magenta egg sac.
// attack: 1 spit (fangs open, head raised), 2 birth (sac heaving, eggs dropping).
// var 1 = ruptured sac (death)
// ---------------------------------------------------------------------------
void buildBroodmother(Model& m, const Pose& p) {
    int chitin = m.mat(GRAY, 11.5f, 0, 0.9f);
    int chitinL = m.mat(GRAY, 8.5f, 0, 0.95f);
    int mark = m.mat(RED, 2.2f, 0.35f, 0.5f);
    int sac = m.mat(MAGENTA, 3.5f, 0.4f, 0.9f);
    int vein = m.mat(PURPLE, 11.5f, 0.0f);
    int egg = m.mat(MAGENTA, 0.3f, 1.0f);
    int eye = m.mat(RED, 0.3f, 1.0f);
    int fang = m.mat(BONE, 0.8f, 0, 0.6f);
    int spit = m.mat(GREEN, 0.8f, 0.9f);
    float bodyZ = 30 - p.kneel * 16;
    float headUp = p.attack == 1 ? -14.f : (p.pain ? 10.f : 0.f);
    float open = (p.attack == 1 || p.pain) ? 1.f : 0.f;
    float sacS = p.attack == 2 ? 0.92f : 1.f;
    spiderLegs(m, p, 1.55f, bodyZ, 8, chitin, chitinL, mark, p.var ? 0.6f : 0.f);
    m.push(rotAbout(V3(8, 0, bodyZ), rotY(deg(p.slump))));
    m.ell(V3(10, 0, bodyZ), V3(14, 12, 8.5f), chitin);
    m.ell(V3(10, 0, bodyZ + 7.2f), V3(7, 3.2f, 1.6f), mark);
    for (float s : {1.f, -1.f}) m.ell(V3(9, s * 7.5f, bodyZ + 5), V3(5, 1.6f, 1.2f), mark, rotX(deg(s * 35)));
    m.push(rotAbout(V3(20, 0, bodyZ + 1), rotY(deg(headUp))));
    m.ell(V3(25, 0, bodyZ + 1), V3(6.2f, 7, 5.6f), chitinL);
    const float ey[8][3] = {{29.6f, 1.5f, 4.2f}, {29.6f, -1.5f, 4.2f}, {30.2f, 3.4f, 3.0f}, {30.2f, -3.4f, 3.0f},
                            {28.8f, 2.5f, 6.0f}, {28.8f, -2.5f, 6.0f}, {30.6f, 0.6f, 2.0f}, {30.6f, -0.6f, 2.0f}};
    for (auto& e : ey) m.sph(V3(e[0], e[1], bodyZ + e[2]), 0.9f, eye);
    for (float s : {1.f, -1.f}) {
        V3 b(29, s * 2.6f, bodyZ - 1.5f);
        m.cap(b, V3(32 + open * 2, s * (1.6f + open * 1.8f), bodyZ - 7.5f), 1.2f, fang);
    }
    if (p.attack == 1 && p.flash) m.sph(V3(34, 0, bodyZ - 4), 2.8f, spit);
    m.pop();
    m.cyl(V3(-3, 0, bodyZ + 1), V3(-7, 0, bodyZ + 3), 4, chitin);
    V3 sc(-24, 0, bodyZ + 10);
    if (p.var == 0) {
        m.ell(sc, V3(21 * sacS, 18 * sacS, 17 * sacS), sac);
        for (int k = 0; k < 9; ++k) {
            float a = k * 0.7f, b = 0.4f + (k % 3) * 0.35f;
            V3 d0(std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), std::sin(b));
            V3 d1(std::cos(a + 0.5f) * std::cos(b - 0.3f), std::sin(a + 0.5f) * std::cos(b - 0.3f), std::sin(b - 0.3f));
            m.cap(sc + V3(d0.x * 20.5f * sacS, d0.y * 17.5f * sacS, d0.z * 16.5f * sacS),
                  sc + V3(d1.x * 20.5f * sacS, d1.y * 17.5f * sacS, d1.z * 16.5f * sacS), 1.0f, vein);
        }
        for (int k = 0; k < 14; ++k) {  // eggs bulging under the skin
            float a = hashf(k, 0, 9220) * 2 * PI, b = (hashf(k, 1, 9220) - 0.3f) * 1.4f;
            V3 d(std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), std::sin(b));
            m.sph(sc + V3(d.x * 19.6f * sacS, d.y * 16.6f * sacS, d.z * 15.6f * sacS), 2.0f + hashf(k, 2, 9220), egg);
        }
        m.ell(V3(-13, 0, bodyZ + 21), V3(10, 12, 4.2f), chitin, rotY(deg(12)));
        for (float s : {1.f, -1.f}) m.ell(V3(-15, s * 6, bodyZ + 24), V3(4, 1.4f, 1.0f), mark);
        if (p.attack == 2) {
            for (int k = 0; k < 7; ++k)
                m.sph(V3(-40 + hashf(k, 0, 9200) * 8, (hashf(k, 1, 9200) - 0.5f) * 14, bodyZ - 6 - hashf(k, 2, 9200) * 16),
                      1.6f + hashf(k, 3, 9200), egg);
        }
    } else {
        m.ell(sc + V3(0, 0, -6), V3(17, 15, 9), vein);
        for (int k = 0; k < 6; ++k) {
            float a = k * 1.05f;
            m.ell(sc + V3(std::cos(a) * 12, std::sin(a) * 11, 2), V3(6, 4, 1.5f), chitin, rotZ(a) * rotY(deg(35)));
        }
        for (int k = 0; k < 10; ++k)
            m.sph(V3(-24 + (hashf(k, 0, 9210) - 0.5f) * 44, (hashf(k, 1, 9210) - 0.5f) * 40, 1 + hashf(k, 2, 9210) * 3),
                  1.2f + hashf(k, 3, 9210) * 1.6f, egg);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Brood: small skittering spiderling with a glowing abdomen.
// attack: 1 bite lunge
// ---------------------------------------------------------------------------
void buildBrood(Model& m, const Pose& p) {
    int chitin = m.mat(GRAY, 12.0f, 0, 0.9f);
    int chitinL = m.mat(GRAY, 9.0f, 0, 0.95f);
    int glow = m.mat(MAGENTA, 2.8f, 0.55f, 0.9f);
    int mark = m.mat(GRAY, 13.0f);
    int eye = m.mat(RED, 0.2f, 1.0f);
    int fang = m.mat(BONE, 1.0f, 0, 0.5f);
    float bodyZ = 7.5f - p.kneel * 4;
    float tilt = p.attack ? 14.f : (p.pain ? -18.f : 0.f);
    spiderLegs(m, p, 0.48f, bodyZ, 1, chitin, chitinL, glow, p.var ? 0.8f : 0.f);
    m.push(rotAbout(V3(0, 0, bodyZ), rotY(deg(tilt + p.slump))));
    m.ell(V3(3.5f, 0, bodyZ), V3(4.4f, 3.9f, 2.9f), chitin);
    m.ell(V3(7.6f + (p.attack ? 1.2f : 0.f), 0, bodyZ + 0.3f), V3(2.4f, 2.6f, 2.1f), chitinL);
    for (float s : {1.f, -1.f}) {
        m.sph(V3(9.6f + (p.attack ? 1.2f : 0.f), s * 0.9f, bodyZ + 1.4f), 0.55f, eye);
        m.cap(V3(9.2f, s * 1.0f, bodyZ - 0.8f), V3(10.8f + (p.attack ? 1.5f : 0.f), s * (0.6f + (p.attack ? 1.0f : 0.f)), bodyZ - 3.2f),
              0.45f, fang);
    }
    m.ell(V3(-5, 0, bodyZ + 2.2f), V3(6, 5, 4.6f), glow);
    m.box(V3(-4, 0, bodyZ + 6.4f), V3(3.5f, 0.6f, 0.4f), mark);
    m.box(V3(-6.5f, 0, bodyZ + 6.0f), V3(0.6f, 2.6f, 0.4f), mark);
    m.pop();
}

// ---------------------------------------------------------------------------
// Shroud: floating wraith of tattered black cloth around an acid-green void face.
// attack: 1 wind-up (arms spread, face blazing), 2 cast (hands together)
// var = cloth sway frame
// ---------------------------------------------------------------------------
void buildShroud(Model& m, const Pose& p) {
    int cloth = m.mat(GRAY, 13.0f, 0, 0.2f);
    int clothV = m.mat(PURPLE, 10.5f, 0, 0.25f);
    int glow = m.mat(GREEN, p.attack ? 0.0f : 0.8f, 1.0f);
    int core = m.mat(YELLOW, 0.2f, 1.0f);
    int wisp = m.mat(GREEN, 3.5f, 0.75f);
    int bone = m.mat(BONE, 2.5f, 0, 0.45f);
    float z0 = 6 + p.bob;
    float sw = p.var ? 1.f : -1.f;
    float lean = (p.pain ? -18.f : 0.f) + p.slump + (p.attack == 2 ? 12.f : 0.f);
    m.push(rotAbout(V3(0, 0, z0 + 30), rotY(deg(lean))));
    m.ell(V3(0, 0, z0 + 39), V3(6, 11.5f, 5), cloth);       // broad shoulders
    m.ell(V3(-0.5f, 0, z0 + 31), V3(5.5f, 8.8f, 8), cloth);
    for (int i = 0; i < 6; ++i) {  // robe tapering into wisps
        float t = i / 5.f;
        m.ell(V3(-1 - t * 3, sw * t * 1.4f, z0 + 25 - t * 19), V3(5.2f - t * 2.6f, 8.2f - t * 4.6f, 5.5f), cloth);
    }
    for (float s : {1.f, -1.f}) m.cap(V3(5.2f, s * 2.4f, z0 + 33), V3(3.5f - 2, s * 2.0f + sw, z0 + 9), 0.9f, clothV);  // folds
    for (int k = 0; k < 9; ++k) {
        float a = deg(-80 + k * 20.f);
        V3 s0(-3 + std::cos(a) * 2, std::sin(a) * 6.5f, z0 + 8 + (k % 3) * 3);
        float ln = 9 + hashf(k, 0, 9300) * 10;
        V3 s1 = s0 + V3(-ln * 0.75f, std::sin(a) * 2 + sw * 1.5f, -ln * 0.55f);
        V3 s2 = s1 + V3(-ln * 0.5f, sw * 2.0f, -ln * 0.15f + 2);
        m.cap(s0, s1, 1.5f, k % 2 ? clothV : cloth);
        m.cap(s1, s2, 0.7f, k % 2 ? cloth : clothV);
        m.sph(s2, 0.9f, wisp);
    }
    // hood with a glowing void face
    m.ell(V3(0, 0, z0 + 47), V3(7.2f, 6.8f, 8.0f), cloth);
    for (int k = 0; k < 12; ++k) {
        float a = k * 2 * PI / 12;
        m.sph(V3(6.2f, std::cos(a) * 4.5f, z0 + 47 + std::sin(a) * 5.4f), 1.5f, clothV);
    }
    float fs = p.attack ? 1.15f : 1.f;
    int socket = m.mat(GRAY, 14.0f);
    m.ell(V3(6.1f, 0, z0 + 47), V3(1.7f, 4.2f * fs, 5.4f * fs), glow);
    m.ell(V3(7.0f, 0, z0 + 47.6f), V3(0.9f, 2.3f * fs, 3.0f * fs), core);
    for (float s : {1.f, -1.f}) m.ell(V3(7.7f, s * 1.7f, z0 + 48.8f), V3(0.6f, 1.0f, 1.4f), socket);
    m.ell(V3(7.7f, 0, z0 + 44.2f - (p.attack ? 0.8f : 0.f)), V3(0.6f, 1.1f, 1.5f + (p.attack ? 0.9f : 0.f)), socket);
    m.cap(V3(-4, 0, z0 + 50), V3(-8, sw, z0 + 40), 1.6f, cloth);  // hood tail hangs down the back
    m.cap(V3(-8, sw, z0 + 40), V3(-11, sw * 1.5f, z0 + 30), 1.0f, clothV);
    m.sph(V3(-11, sw * 1.5f, z0 + 29.5f), 0.9f, wisp);
    for (int k = 0; k < 10; ++k) {  // acid-green glowing trim along the hem
        float a = deg(-90 + k * 20.f);
        m.sph(V3(-3 + std::cos(a) * 4.6f, std::sin(a) * 6.2f, z0 + 4.5f + (k % 2)), 0.8f, wisp);
    }
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(1, s * 9.2f, z0 + 37);
        V3 hd(10, s * 10, z0 + 27 + (s > 0 ? sw : -sw));
        if (p.attack == 1) hd = V3(4, s * 14, z0 + 47);
        if (p.attack == 2) hd = V3(13, s * 4, z0 + 41);
        if (p.pain) hd = V3(-1, s * 13, z0 + 38);
        V3 el = ikJoint(sh, hd, 8, 8, V3(-0.5f, s, -0.3f));
        m.cap(sh, el, 2.6f, cloth);
        m.cap(el, hd + (el - hd) * 0.25f, 2.4f, cloth);
        V3 cuff = hd + (el - hd) * 0.3f;
        m.ell(cuff, V3(3.4f, 3.4f, 3.4f), cloth);  // bell sleeve
        for (int k = 0; k < 3; ++k)
            m.cap(cuff + V3(-1.0f * k, s * (k - 1) * 1.2f, -2), cuff + V3(-2.0f - k, s * (k - 1) * 1.6f, -9 - k * 2), 0.7f,
                  k == 1 ? clothV : cloth);
        V3 dir = norm(hd - el);
        V3 side = norm(cross(dir, V3(0, 0, 1)));
        if (len(side) < 0.1f) side = V3(0, 1, 0);
        for (int c = -1; c <= 1; ++c) m.cap(hd, hd + dir * 5.5f + side * (c * 1.4f), 0.4f, bone);
    }
    if (p.flash) {
        m.sph(V3(16, 0, z0 + 42), 3.6f, glow);
        m.sph(V3(16, 0, z0 + 42), 1.8f, core);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// Abomination: boss mass of fused bodies, crimson and magenta flesh, glowing cyan
// veins, several mismatched arms and dim eyes.
// attack: 1 bile wind-up (maw open), 2 bile spit, 3 pound wind-up, 4 pound
// ---------------------------------------------------------------------------
void buildAbomination(Model& m, const Pose& p) {
    int flesh = m.mat(RED, 3.8f, 0, 0.35f);
    int fleshD = m.mat(RED, 7.5f, 0, 0.25f);
    int fleshM = m.mat(MAGENTA, 4.2f, 0, 0.4f);
    int vein = m.mat(TEAL, 2.5f, 0.85f);
    int eye = m.mat(YELLOW, 3.5f, 0.55f);
    int maw = m.mat(RED, 11.5f);
    int tooth = m.mat(BONE, 1.0f, 0, 0.5f);
    int bone = m.mat(BONE, 2.5f, 0, 0.4f);
    int bile = m.mat(YELLOW, 0.8f, 0.9f);
    float hipZ = 26 - p.kneel * 14;
    legPair(m, p, hipZ, 12, 14, 9, 5, 14, 14, 5, 8, 7, flesh, fleshD,
            [&](V3 a, float) { m.ell(a + V3(3, 0, -2.5f), V3(9, 7, 4), fleshD); });
    float lean = (p.pain ? -10.f : 0.f) + p.slump + (p.attack == 4 ? 16.f : 0.f) + (p.attack == 3 ? -8.f : 0.f);
    m.push(rotAbout(V3(0, 0, hipZ), rotY(deg(lean))));
    float z = hipZ - 26;
    V3 bc(0, 0, z + 54);
    m.ell(bc, V3(22, 26, 27), flesh);
    for (int k = 0; k < 20; ++k) {
        float th = hashf(k, 0, 9400) * 2 * PI, ph = (hashf(k, 1, 9400) - 0.35f) * PI * 0.9f;
        V3 d(std::cos(th) * std::cos(ph), std::sin(th) * std::cos(ph), std::sin(ph));
        float r = 6 + hashf(k, 2, 9400) * 6;
        int mt = k % 3 == 0 ? fleshM : (k % 3 == 1 ? flesh : fleshD);
        m.ell(bc + V3(d.x * 19, d.y * 23, d.z * 24), V3(r, r * 0.9f, r * 0.85f), mt);
    }
    // fused faces with dim eyes
    const float faces[3][3] = {{30, 0.5f, 0.55f}, {-35, 0.45f, 0.75f}, {60, -0.1f, 0.7f}};
    for (auto& f : faces) {
        float th = deg(f[0]), ph = f[1];
        V3 d(std::cos(th) * std::cos(ph), std::sin(th) * std::cos(ph), std::sin(ph));
        V3 c = bc + V3(d.x * 23, d.y * 26, d.z * 26);
        m.ell(c, V3(6, 5.5f, 6), fleshM);
        V3 side = norm(cross(d, V3(0, 0, 1)));
        for (float s : {1.f, -1.f}) m.sph(c + d * 5.0f + side * (s * 2.0f) + V3(0, 0, 1.2f), 1.1f, eye);
        m.ell(c + d * 5.2f + V3(0, 0, -2.2f), V3(0.8f, 1.8f, 1.0f), maw);
        (void)f[2];
    }
    // belly maw
    float open = (p.attack == 1 || p.attack == 2 || p.pain) ? 1.f : 0.f;
    m.ell(V3(21, 0, z + 44), V3(3.5f, 10, 7 + open * 4), maw);
    for (int i = -3; i <= 3; ++i) {
        m.cap(V3(22.5f, i * 2.6f, z + 51 + open * 3.5f), V3(23.5f, i * 2.6f, z + 48 + open * 2.5f), 0.7f, tooth);
        m.cap(V3(22.5f, i * 2.6f + 1.2f, z + 37 - open * 3.5f), V3(23.5f, i * 2.6f + 1.2f, z + 40 - open * 2.5f), 0.7f, tooth);
    }
    if (p.flash) {
        m.ell(V3(25, 0, z + 44), V3(5, 6, 5), bile);
        m.sph(V3(31, 0, z + 45), 2.6f, bile);
    }
    // glowing veins
    for (int k = 0; k < 14; ++k) {
        float th = hashf(k, 5, 9410) * 2 * PI, ph = (hashf(k, 6, 9410) - 0.4f) * 1.6f;
        V3 prev;
        for (int sgm = 0; sgm < 4; ++sgm) {
            float t2 = th + sgm * 0.18f * (k % 2 ? 1 : -1), p2 = ph + sgm * 0.16f;
            V3 d(std::cos(t2) * std::cos(p2), std::sin(t2) * std::cos(p2), std::sin(p2));
            V3 q = bc + V3(d.x * 22.5f, d.y * 26.3f, d.z * 27.2f);
            if (sgm) m.cap(prev, q, 0.95f, vein);
            prev = q;
        }
    }
    // exposed ribs on one flank
    for (int k = 0; k < 5; ++k) {
        float zz = z + 44 + k * 5.5f;
        m.cap(V3(10, -22, zz), V3(-4, -27.5f, zz - 2), 1.3f, bone);
        m.cap(V3(-4, -27.5f, zz - 2), V3(-15, -21, zz - 3), 1.1f, bone);
    }
    m.ell(V3(-2, -22, z + 54), V3(9, 3, 13), fleshD);
    // spines along the back
    for (int k = 0; k < 6; ++k) {
        V3 b0(-14 - k * 1.5f, (k % 2 ? 4.f : -4.f), z + 62 + k * 3);
        m.cap(b0, b0 + V3(-6, (k % 2 ? 2.f : -2.f), 7), 1.3f, bone);
    }
    // withered extra arms
    const float wa[3][4] = {{14, 18, 60, 1}, {10, -20, 70, -1}, {6, 14, 76, 1}};
    for (auto& a : wa) {
        V3 r0(a[0], a[1], z + a[2]);
        V3 r1 = r0 + V3(7, a[3] * 6, -4);
        V3 r2 = r1 + V3(6, a[3] * 1, -7);
        m.cap(r0, r1, 1.6f, fleshD);
        m.cap(r1, r2, 1.3f, bone);
        for (int c = -1; c <= 1; ++c) m.cap(r2, r2 + V3(2.5f, c * 1.2f, -2), 0.4f, bone);
    }
    // two huge arms
    float fL = p.walk >= 0 ? kStep[p.walk] : 0;
    for (int si = 0; si < 2; ++si) {
        float s = si == 0 ? 1.f : -1.f;
        V3 sh(2, s * 24, z + 66);
        V3 hd(14 + (s > 0 ? -fL : fL) * 5, s * 31, z + 16);
        if (p.attack == 1 || p.attack == 2) hd = V3(8, s * 34, z + 38);
        if (p.attack == 3) hd = V3(4, s * 20, z + 104);
        if (p.attack == 4) hd = V3(30, s * 14, z + 7);
        if (p.pain) hd = V3(-4, s * 36, z + 52);
        V3 el = ikJoint(sh, hd, 24, 24, V3(-0.5f, s, -0.4f));
        m.sph(sh, 9, fleshM);
        m.cap(sh, el, 6.4f, flesh);
        m.cap(el, hd, 5.4f, fleshD);
        for (int k = 0; k < 4; ++k) {  // muscle and tumour lumps along the arm
            float t = 0.2f + k * 0.22f;
            V3 q = k < 2 ? sh + (el - sh) * (t * 2) : el + (hd - el) * ((t - 0.4f) * 1.6f);
            m.ell(q + V3(0, s * 1.5f, 1.5f), V3(4.2f, 3.6f, 3.4f), k % 2 ? fleshM : flesh);
        }
        m.cap(sh + V3(2, 0, 3), el + V3(2, 0, 2), 0.95f, vein);
        m.ell(hd, V3(8, 7.5f, 7), fleshD);
        for (int c = -1; c <= 1; ++c) m.cap(hd + V3(5, c * 3.5f, 2), hd + V3(9, c * 4.2f, -2), 1.3f, bone);
    }
    m.pop();
}

// ---------------------------------------------------------------------------
// 2D effects
// ---------------------------------------------------------------------------
// Fireball / explosion. age 0 fresh .. 1 dissipating.
Image fireball(int R, int seed, float age) {
    int S = 2 * R + 6;
    Image im(S, S);
    float c = S / 2.f;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            float d = std::hypot(x + 0.5f - c, y + 0.5f - c) / R;
            float n = fbm((float)x, (float)y, S, S, 4, 4, 4, seed);
            float v = 1 - d + (n - 0.5f) * 0.9f - age * 0.4f;
            if (v <= 0) continue;
            if (age > 0.45f && n < 0.38f + (age - 0.45f) * 0.5f) continue;  // holes
            float heat = v * (1.7f - age * 1.1f);
            if (age > 0.5f && v < 0.25f) {
                im.set(x, y, rampIndex(GRAY, 8 + (int)((0.25f - v) * 20)));
            } else {
                im.set(x, y, rampIndex(HOT, (int)clampf((1 - clampf(heat, 0, 1)) * 13, 0, 14)));
            }
        }
    return im;
}

Image orb(int R, int ramp, int seed, float noiseAmt, float coreBoost = 0) {
    int S = 2 * R + 3;
    Image im(S, S);
    float c = S / 2.f;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            float d = std::hypot(x + 0.5f - c, y + 0.5f - c) / R;
            float n = fbm((float)x, (float)y, S, S, 3, 3, 3, seed);
            float v = 1 - d + (n - 0.5f) * noiseAmt;
            if (v <= 0) continue;
            float s = (1 - clampf(v * (1.4f + coreBoost), 0, 1)) * 11;
            im.set(x, y, rampIndex(ramp, (int)s));
        }
    return im;
}

Image ringBurst(int R, float thick, int ramp, int seed, float density) {
    int S = 2 * R + 5;
    Image im(S, S);
    float c = S / 2.f;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            float d = std::hypot(x + 0.5f - c, y + 0.5f - c);
            float off = std::fabs(d - R) / thick;
            float n = hashf(x, y, seed);
            if (off < 1 && n < density * (1 - off * 0.6f)) im.set(x, y, rampIndex(ramp, (int)(off * 8 + n * 3)));
            else if (d < R * 0.5f && n < density * 0.25f) im.set(x, y, rampIndex(ramp, 2));
        }
    return im;
}

Image smoke(int R, int seed, float sparse, int baseShade) {
    int S = 2 * R + 3;
    Image im(S, S);
    float c = S / 2.f;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            float d = std::hypot(x + 0.5f - c, y + 0.5f - c) / R;
            float n = fbm((float)x, (float)y, S, S, 3, 3, 3, seed);
            float v = 1 - d + (n - 0.5f) * 0.8f;
            if (v <= sparse) continue;
            im.set(x, y, rampIndex(GRAY, baseShade + (int)((1 - v) * 4)));
        }
    return im;
}

// Places a small image onto a canvas centred at (cx,cy).
void stamp(Image& canvas, const Image& src, float cx, float cy) {
    canvas.blit(src, (int)std::lround(cx - src.w / 2.f), (int)std::lround(cy - src.h / 2.f));
}

void sparks(Image& im, float cx, float cy, int count, float radius, int ramp, int seed) {
    for (int i = 0; i < count; ++i) {
        float a = hashf(i, 0, seed) * 2 * PI, r = radius * (0.3f + 0.7f * hashf(i, 1, seed));
        float x0 = cx + std::cos(a) * r * 0.4f, y0 = cy + std::sin(a) * r * 0.4f;
        float x1 = cx + std::cos(a) * r, y1 = cy + std::sin(a) * r;
        for (int k = 0; k <= 4; ++k) {
            float t = k / 4.f;
            im.set((int)(x0 + (x1 - x0) * t), (int)(y0 + (y1 - y0) * t), rampIndex(ramp, k < 2 ? 1 : 4));
        }
    }
}

// ---------------------------------------------------------------------------
// Emission helpers
// ---------------------------------------------------------------------------
const char kRotDigit[9] = {'0', '1', '2', '3', '4', '5', '6', '7', '8'};

using BuildFn = std::function<void(Model&, const Pose&)>;

struct MonsterCanvas {
    int W, H, ox, oy;
};

Image renderMonsterRot(const BuildFn& f, const Pose& p, int rot, const MonsterCanvas& mc) {
    Model m;
    f(m, p);
    float yaw = deg(270.f - 45.f * (rot - 1));
    m.apply(Xf{rotZ(yaw), V3()});
    return render(m, orthoCam(0), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
}

void addRotations(const std::string& prefix, char frame, const BuildFn& f, const Pose& p, const MonsterCanvas& mc,
                  std::vector<Image>* sheet) {
    for (int r = 1; r <= 8; ++r) {
        Image img = renderMonsterRot(f, p, r, mc);
        addSprite(prefix + frame + kRotDigit[r], img, mc.ox, mc.oy, 2);
        if (sheet) sheet->push_back(g_spr.back().img);
    }
}

// Death pose rendered once (rotation 0) from slightly above, rolled sideways.
Image renderDeath(const BuildFn& f, const Pose& p, float rollDeg, float shift, const MonsterCanvas& mc,
                  const std::function<void(Model&)>& extra = nullptr, int* outOy = nullptr) {
    Model m;
    f(m, p);
    if (rollDeg != 0) {
        m.apply(Xf{rotX(deg(rollDeg)), V3(0, 0, 0)});
        m.apply(translate(V3(0, std::sin(deg(rollDeg)) * shift, 0)));
    }
    float mz = m.minZ();
    if (mz < 0) m.apply(translate(V3(0, 0, -mz)));
    if (extra) {
        m.stack = {Xf()};
        extra(m);
    }
    m.apply(Xf{rotZ(deg(300)), V3()});
    if (outOy) *outOy = mc.oy;
    return render(m, orthoCam(18), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
}

void addPool(Model& m, float rx, float ry, float x, float y) {
    int blood = m.mat(RED, 6.0f, 0, 0.6f);
    m.ell(V3(x, y, 0.2f), V3(rx, ry, 0.5f), blood);
}

// Gib pile particle model
void addGibs(Model& m, float t, int seed, int nChunks, float spread, int fleshRamp, int armorRamp) {
    int flesh = m.mat(fleshRamp, 3.5f, 0, 0.4f);
    int meat = m.mat(RED, 4.0f, 0, 0.5f);
    int arm = m.mat(armorRamp, 2.5f, 0, 0.3f);
    int bone = m.mat(BONE, 2.0f);
    for (int i = 0; i < nChunks; ++i) {
        float a = hashf(i, 0, seed) * 2 * PI;
        float sp = (0.4f + 0.6f * hashf(i, 1, seed)) * spread;
        float up = 6 + 10 * hashf(i, 2, seed);
        float z0 = 12 + 30 * hashf(i, 3, seed);
        float r = 1.4f + 2.6f * hashf(i, 4, seed);
        float tt = t * 1.6f;
        float x = std::cos(a) * sp * tt * 0.7f, y = std::sin(a) * sp * tt;
        float z = z0 + up * tt * 2 - 30 * tt * tt;
        if (z < r * 0.6f) z = r * 0.6f;
        int k = i % 4;
        int mt = k == 0 ? flesh : (k == 1 ? meat : (k == 2 ? arm : bone));
        if (k == 3) m.cap(V3(x - r, y, z), V3(x + r, y, z), 0.7f, bone);
        else m.ell(V3(x, y, z), V3(r, r * 0.8f, r * 0.7f), mt);
    }
}

// ---------------------------------------------------------------------------
// Monsters
// ---------------------------------------------------------------------------
void sheetOut(const std::string& name, const std::vector<Image>& imgs, int cols) {
    std::vector<std::string> labels;
    size_t first = g_spr.size() - imgs.size();
    for (size_t i = 0; i < imgs.size(); ++i) labels.push_back(g_spr[first + i].name);
    saveSheet(name, imgs, labels, cols, 2);
}

void genTrooper() {
    MonsterCanvas mc{128, 128, 64, 116};
    BuildFn f = buildTrooper;
    std::vector<Image> sheet;
    size_t start = g_spr.size();
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("TRPR", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose aim; aim.attack = 1;
    addRotations("TRPR", 'E', f, aim, mc, &sheet);
    Pose fire; fire.attack = 2; fire.flash = true;
    addRotations("TRPR", 'F', f, fire, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("TRPR", 'G', f, pain, mc, &sheet);
    // Death H-L
    struct D { float roll, kneel, slump; bool pain; bool pool; };
    const D deaths[5] = {{0, 0.1f, -10, true, false}, {-25, 0.4f, -15, true, false}, {-55, 0.5f, -10, true, false},
                         {-85, 0.3f, 0, false, false}, {-88, 0.2f, 0, false, true}};
    for (int i = 0; i < 5; ++i) {
        Pose p;
        p.pain = deaths[i].pain;
        p.kneel = deaths[i].kneel;
        p.slump = deaths[i].slump;
        bool pool = deaths[i].pool;
        Image img = renderDeath(f, p, deaths[i].roll, 22, mc, pool ? std::function<void(Model&)>([](Model& m) { addPool(m, 14, 20, 0, 4); }) : nullptr);
        addSprite(std::string("TRPR") + (char)('H' + i) + "0", img, mc.ox, mc.oy, 2);
        sheet.push_back(g_spr.back().img);
    }
    // XDeath M-Q: gibs
    const float times[5] = {0.12f, 0.3f, 0.5f, 0.75f, 1.0f};
    for (int i = 0; i < 5; ++i) {
        Model m;
        Pose legsPose;
        legsPose.kneel = i == 0 ? 0 : (i == 1 ? 0.5f : 0.9f);
        // legs only
        int suit = m.mat(GRAY, 7.5f), boot = m.mat(GRAY, 9.5f);
        float hipZ = 27 - legsPose.kneel * 12;
        legPair(m, legsPose, hipZ, 5.5f, 6, 8, 5, 13, 13, 4, 3.6f, 3.2f, suit, suit,
                [&](V3 a, float) { m.box(a + V3(1.8f, 0, -1.4f), V3(4.8f, 2.9f, 2.6f), boot); });
        int meat = m.mat(RED, 4.5f, 0, 0.5f);
        m.ell(V3(0, 0, hipZ + 1.5f), V3(5, 8, 3.5f), meat);
        if (i >= 2) {
            m.apply(Xf{rotX(deg(i == 2 ? -50.f : -88.f)), V3()});
            float mz = m.minZ();
            if (mz < 0) m.apply(translate(V3(0, 0, -mz)));
        }
        addGibs(m, times[i], 4100, 22, 20, RED, OLIVE);
        if (i >= 3) addPool(m, 12 + i * 2, 18 + i * 2, 0, 0);
        m.apply(Xf{rotZ(deg(300)), V3()});
        Image img = render(m, orthoCam(18), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
        if (i < 2) {
            // blood spray
            for (int k = 0; k < 40; ++k) {
                float a = hashf(k, i, 4200) * 2 * PI, r = (6 + 18 * hashf(k, 7, 4200)) * (0.6f + i * 0.6f);
                int x = (int)(mc.ox + std::cos(a) * r), y = (int)(mc.oy - 40 + std::sin(a) * r * 0.8f);
                img.set(x, y, rampIndex(RED, 3 + (k % 5)));
                img.set(x + 1, y, rampIndex(RED, 6));
            }
        }
        addSprite(std::string("TRPR") + (char)('M' + i) + "0", img, mc.ox, mc.oy, 2);
        sheet.push_back(g_spr.back().img);
    }
    (void)start;
    sheetOut("spr_trooper", sheet, 8);
}

void genHusk() {
    MonsterCanvas mc{144, 128, 72, 116};
    BuildFn f = buildHusk;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("HUSK", (char)('A' + w), f, p, mc, &sheet);
    }
    for (int a = 1; a <= 3; ++a) {
        Pose p;
        p.attack = a;
        addRotations("HUSK", (char)('D' + a), f, p, mc, &sheet);
    }
    Pose pain; pain.pain = true;
    addRotations("HUSK", 'H', f, pain, mc, &sheet);
    struct D { float roll, kneel, slump; bool pain; bool pool; };
    const D deaths[5] = {{0, 0.15f, -15, true, false}, {0, 0.7f, 5, true, false}, {-30, 0.9f, 25, false, false},
                         {-70, 0.6f, 10, false, false}, {-88, 0.4f, 0, false, true}};
    for (int i = 0; i < 5; ++i) {
        Pose p;
        p.pain = deaths[i].pain;
        p.kneel = deaths[i].kneel;
        p.slump = deaths[i].slump;
        Image img = renderDeath(f, p, deaths[i].roll, 26, mc,
                                deaths[i].pool ? std::function<void(Model&)>([](Model& m) { addPool(m, 18, 24, 0, 6); }) : nullptr);
        addSprite(std::string("HUSK") + (char)('I' + i) + "0", img, mc.ox, mc.oy, 2);
        sheet.push_back(g_spr.back().img);
    }
    sheetOut("spr_husk", sheet, 8);
}

void genDrone() {
    MonsterCanvas mc{96, 96, 48, 84};
    std::vector<Image> sheet;
    BuildFn f = buildDrone;
    for (int fr = 0; fr < 2; ++fr) {
        Pose p;
        p.bob = fr ? 1.5f : 0;
        addRotations("DRON", (char)('A' + fr), f, p, mc, &sheet);
    }
    Pose charge; charge.attack = 1;
    addRotations("DRON", 'C', f, charge, mc, &sheet);
    Pose fire; fire.attack = 2; fire.flash = true;
    addRotations("DRON", 'D', f, fire, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("DRON", 'E', f, pain, mc, &sheet);
    // Death F-J (rotation 0)
    auto droneFront = [&](const Pose& p) {
        Model m;
        buildDrone(m, p);
        m.apply(Xf{rotZ(deg(285)), V3()});
        return render(m, orthoCam(10), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
    };
    float cy = mc.oy - 26.f;
    {
        Pose p; p.pain = true;
        Image img = droneFront(p);
        stamp(img, fireball(9, 5100, 0.0f), mc.ox + 4.f, cy - 2);
        sparks(img, mc.ox, cy, 14, 22, YELLOW, 5101);
        addSprite("DRONF0", img, mc.ox, mc.oy, 0);
    }
    {
        Image img(mc.W, mc.H);
        stamp(img, fireball(22, 5200, 0.1f), (float)mc.ox, cy);
        sparks(img, mc.ox, cy, 20, 30, YELLOW, 5201);
        addSprite("DRONG0", img, mc.ox, mc.oy, 0);
    }
    {
        Image img(mc.W, mc.H);
        stamp(img, fireball(25, 5300, 0.55f), (float)mc.ox, cy - 2);
        addSprite("DRONH0", img, mc.ox, mc.oy, 0);
    }
    {
        Model m;
        buildDroneWreck(m);
        m.apply(Xf{rotZ(deg(300)), V3()});
        Image img = render(m, orthoCam(18), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
        stamp(img, smoke(14, 5400, 0.2f, 7), (float)mc.ox, mc.oy - 22.f);
        addSprite("DRONI0", img, mc.ox, mc.oy, 0);
    }
    {
        Model m;
        buildDroneWreck(m);
        m.apply(Xf{rotZ(deg(300)), V3()});
        Image img = render(m, orthoCam(18), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
        addSprite("DRONJ0", img, mc.ox, mc.oy, 1);
    }
    for (int i = 0; i < 5; ++i) sheet.push_back(g_spr[g_spr.size() - 5 + i].img);
    sheetOut("spr_drone", sheet, 8);
}

void genWarden() {
    MonsterCanvas mc{176, 160, 88, 150};
    BuildFn f = buildWarden;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("WARD", (char)('A' + w), f, p, mc, &sheet);
    }
    for (int a = 1; a <= 3; ++a) {
        Pose p;
        p.attack = a;
        p.flash = a == 3;
        addRotations("WARD", (char)('D' + a), f, p, mc, &sheet);
    }
    Pose pain; pain.pain = true;
    addRotations("WARD", 'H', f, pain, mc, &sheet);
    struct D { float roll, kneel, slump; bool pain; bool pool; };
    const D deaths[7] = {{0, 0.1f, -12, true, false},  {0, 0.45f, 0, true, false},   {0, 0.85f, 15, false, false},
                         {-30, 0.9f, 25, false, false}, {-60, 0.7f, 15, false, false}, {-86, 0.5f, 0, false, false},
                         {-88, 0.4f, 0, false, true}};
    for (int i = 0; i < 7; ++i) {
        Pose p;
        p.pain = deaths[i].pain;
        p.kneel = deaths[i].kneel;
        p.slump = deaths[i].slump;
        Image img = renderDeath(f, p, deaths[i].roll, 36, mc,
                                deaths[i].pool ? std::function<void(Model&)>([](Model& m) { addPool(m, 26, 34, 0, 10); }) : nullptr);
        addSprite(std::string("WARD") + (char)('I' + i) + "0", img, mc.ox, mc.oy, 2);
        sheet.push_back(g_spr.back().img);
    }
    sheetOut("spr_warden", sheet, 8);
}

// ---------------------------------------------------------------------------
// Expansion monsters
// ---------------------------------------------------------------------------
struct DeathKey {
    float roll, kneel, slump;
    bool pain;
    int var;
};

void addPoolRamp(Model& m, float rx, float ry, float x, float y, int ramp) {
    int pool = m.mat(ramp, ramp == RED ? 6.0f : 4.0f, ramp == RED ? 0.f : 0.3f, 0.6f);
    m.ell(V3(x, y, 0.2f), V3(rx, ry, 0.5f), pool);
}

// Standard ground death sequence; the last frame lies in a pool.
void addDeaths(const std::string& prefix, char first, const BuildFn& f, const MonsterCanvas& mc, const DeathKey* d,
               int n, float shift, float prx, float pry, float pox, int poolRamp, std::vector<Image>& sheet,
               const std::function<void(Image&, int)>& post = nullptr) {
    for (int i = 0; i < n; ++i) {
        Pose p;
        p.pain = d[i].pain;
        p.kneel = d[i].kneel;
        p.slump = d[i].slump;
        p.var = d[i].var;
        bool pool = i == n - 1 && prx > 0;
        Image img = renderDeath(f, p, d[i].roll, shift, mc,
                                pool ? std::function<void(Model&)>([&](Model& m) { addPoolRamp(m, prx, pry, 0, pox, poolRamp); })
                                     : nullptr);
        if (post) post(img, i);
        addSprite(prefix + (char)(first + i) + "0", img, mc.ox, mc.oy, 2);
        sheet.push_back(g_spr.back().img);
    }
}

void genGunner() {
    MonsterCanvas mc{136, 128, 68, 116};
    BuildFn f = buildGunner;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("GNNR", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose aim; aim.attack = 1;
    addRotations("GNNR", 'E', f, aim, mc, &sheet);
    Pose fire; fire.attack = 2; fire.flash = true;
    addRotations("GNNR", 'F', f, fire, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("GNNR", 'G', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.1f, -12, true, 0}, {-20, 0.45f, -18, true, 0}, {-50, 0.6f, -10, true, 0},
                           {-84, 0.3f, 0, false, 0}, {-88, 0.2f, 0, false, 0}};
    addDeaths("GNNR", 'H', f, mc, d, 5, 24, 15, 21, 4, RED, sheet);
    sheetOut("spr_gunner", sheet, 8);
}

void genCharger() {
    MonsterCanvas mc{168, 112, 84, 100};
    BuildFn f = buildCharger;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("CHRG", (char)('A' + w), f, p, mc, &sheet);
    }
    for (int a = 1; a <= 4; ++a) {
        Pose p;
        p.attack = a;
        addRotations("CHRG", (char)('D' + a), f, p, mc, &sheet);
    }
    Pose pain; pain.pain = true;
    addRotations("CHRG", 'I', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.1f, -10, true, 0}, {-15, 0.5f, -6, true, 0}, {-45, 0.8f, 0, true, 0},
                           {-80, 0.6f, 0, false, 0}, {-88, 0.5f, 0, false, 0}};
    addDeaths("CHRG", 'J', f, mc, d, 5, 20, 22, 30, 4, RED, sheet);
    sheetOut("spr_charger", sheet, 8);
}

void genLeaper() {
    MonsterCanvas mc{120, 100, 60, 88};
    BuildFn f = buildLeaper;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("LEAP", (char)('A' + w), f, p, mc, &sheet);
    }
    for (int a = 1; a <= 3; ++a) {
        Pose p;
        p.attack = a;
        addRotations("LEAP", (char)('D' + a), f, p, mc, &sheet);
    }
    Pose pain; pain.pain = true;
    addRotations("LEAP", 'H', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.2f, -15, true, 0}, {-25, 0.6f, -5, true, 0}, {-55, 0.9f, 10, false, 0},
                           {-85, 0.7f, 0, false, 0}, {-88, 0.6f, 0, false, 0}};
    addDeaths("LEAP", 'I', f, mc, d, 5, 14, 11, 15, 2, RED, sheet);
    sheetOut("spr_leaper", sheet, 8);
}

void genSwarmer() {
    MonsterCanvas mc{80, 64, 40, 56};
    BuildFn f = buildSwarmer;
    std::vector<Image> sheet;
    for (int fr = 0; fr < 2; ++fr) {
        Pose p;
        p.var = fr;
        p.bob = fr ? 0.8f : 0;
        addRotations("SWRM", (char)('A' + fr), f, p, mc, &sheet);
    }
    Pose curl; curl.attack = 1;
    addRotations("SWRM", 'C', f, curl, mc, &sheet);
    Pose stingP; stingP.attack = 2; stingP.var = 1;
    addRotations("SWRM", 'D', f, stingP, mc, &sheet);
    Pose pain; pain.pain = true; pain.var = 1;
    addRotations("SWRM", 'E', f, pain, mc, &sheet);
    // death: F/G tumbling in the air (crackle), H/I crumpled on the floor
    auto airFrame = [&](float roll, float pitch, int seed, bool sparksOn) {
        Model m;
        Pose p; p.pain = true; p.var = 1;
        buildSwarmer(m, p);
        m.apply(rotAbout(V3(0, 0, 13), rotX(deg(roll)) * rotY(deg(pitch))));
        m.apply(Xf{rotZ(deg(285)), V3()});
        Image img = render(m, orthoCam(10), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
        if (sparksOn) {
            sparks(img, mc.ox, mc.oy - 14.f, 12, 16, ORANGE, seed);
            stamp(img, orb(4, ORANGE, seed + 1, 0.8f, 0.6f), (float)mc.ox - 4, mc.oy - 12.f);
        }
        return img;
    };
    {
        Image img = airFrame(40, 20, 8100, true);
        addSprite("SWRMF0", img, mc.ox, mc.oy, 0);
        sheet.push_back(g_spr.back().img);
    }
    {
        Image img = airFrame(110, 50, 8110, true);
        addSprite("SWRMG0", img, mc.ox, mc.oy, 0);
        sheet.push_back(g_spr.back().img);
    }
    const DeathKey d[2] = {{-80, 0, 0, true, 1}, {-90, 0, 0, true, 1}};
    addDeaths("SWRM", 'H', f, mc, d, 2, 0, 0, 0, 0, RED, sheet, [&](Image& img, int i) {
        if (i == 0) sparks(img, mc.ox, mc.oy - 6.f, 6, 10, ORANGE, 8120);
    });
    sheetOut("spr_swarmer", sheet, 8);
}

void genSpitter() {
    MonsterCanvas mc{128, 112, 64, 100};
    BuildFn f = buildSpitter;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("SPIT", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose inflate; inflate.attack = 1;
    addRotations("SPIT", 'E', f, inflate, mc, &sheet);
    Pose spit; spit.attack = 2; spit.flash = true;
    addRotations("SPIT", 'F', f, spit, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("SPIT", 'G', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.15f, -12, true, 0}, {0, 0.3f, -18, true, 1}, {-20, 0.8f, 15, false, 1},
                           {-60, 0.7f, 5, false, 1}, {-88, 0.5f, 0, false, 1}};
    addDeaths("SPIT", 'H', f, mc, d, 5, 18, 20, 26, 2, GREEN, sheet, [&](Image& img, int i) {
        if (i == 1) {
            stamp(img, ringBurst(15, 3.5f, GREEN, 8200, 0.85f), (float)mc.ox - 6, mc.oy - 46.f);
            stamp(img, orb(7, GREEN, 8201, 0.9f, 0.4f), (float)mc.ox - 6, mc.oy - 46.f);
        }
        if (i == 2) stamp(img, ringBurst(20, 3, GREEN, 8202, 0.35f), (float)mc.ox - 6, mc.oy - 40.f);
    });
    sheetOut("spr_spitter", sheet, 8);
}

void genMortar() {
    MonsterCanvas mc{152, 128, 76, 116};
    BuildFn f = buildMortar;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("MORT", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose aim; aim.attack = 1;
    addRotations("MORT", 'E', f, aim, mc, &sheet);
    Pose fire; fire.attack = 2; fire.flash = true;
    addRotations("MORT", 'F', f, fire, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("MORT", 'G', f, pain, mc, &sheet);
    auto front = [&](const Pose& p) {
        Model m;
        buildMortar(m, p);
        m.apply(Xf{rotZ(deg(285)), V3()});
        return render(m, orthoCam(10), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
    };
    auto wreck = [&]() {
        Model m;
        buildMortarWreck(m);
        m.apply(Xf{rotZ(deg(300)), V3()});
        return render(m, orthoCam(18), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
    };
    float cy = mc.oy - 34.f;
    {
        Pose p; p.pain = true;
        Image img = front(p);
        stamp(img, fireball(10, 8300, 0.0f), mc.ox + 6.f, cy);
        sparks(img, mc.ox, cy, 16, 26, YELLOW, 8301);
        addSprite("MORTH0", img, mc.ox, mc.oy, 2);
    }
    {
        Image img = wreck();
        stamp(img, fireball(26, 8310, 0.1f), (float)mc.ox, cy);
        sparks(img, mc.ox, cy, 22, 36, YELLOW, 8311);
        addSprite("MORTI0", img, mc.ox, mc.oy, 2);
    }
    {
        Image img = wreck();
        stamp(img, fireball(30, 8320, 0.55f), (float)mc.ox, cy - 4);
        addSprite("MORTJ0", img, mc.ox, mc.oy, 2);
    }
    {
        Image img = wreck();
        stamp(img, smoke(16, 8330, 0.2f, 7), (float)mc.ox, mc.oy - 30.f);
        addSprite("MORTK0", img, mc.ox, mc.oy, 2);
    }
    {
        Image img = wreck();
        addSprite("MORTL0", img, mc.ox, mc.oy, 2);
    }
    for (int i = 0; i < 5; ++i) sheet.push_back(g_spr[g_spr.size() - 5 + i].img);
    sheetOut("spr_mortar", sheet, 8);
}

// ---------------------------------------------------------------------------
// Horror wave generators
// ---------------------------------------------------------------------------
void bloodSpray(Image& img, float cx, float cy, int n, float radius, int ramp, int seed) {
    for (int k = 0; k < n; ++k) {
        float a = hashf(k, 0, seed) * 2 * PI, r = radius * (0.3f + 0.7f * hashf(k, 1, seed));
        int x = (int)(cx + std::cos(a) * r), y = (int)(cy + std::sin(a) * r * 0.8f);
        img.set(x, y, rampIndex(ramp, 3 + (k % 5)));
        if (k % 2) img.set(x + 1, y, rampIndex(ramp, 6));
    }
}

void genWretch() {
    MonsterCanvas mc{136, 100, 68, 88};
    BuildFn f = buildWretch;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("WRCH", (char)('A' + w), f, p, mc, &sheet);
    }
    for (int a = 1; a <= 3; ++a) {
        Pose p;
        p.attack = a;
        addRotations("WRCH", (char)('D' + a), f, p, mc, &sheet);
    }
    Pose pain; pain.pain = true;
    addRotations("WRCH", 'H', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.2f, -10, true, 0}, {-30, 0.5f, -5, true, 0}, {-60, 0.8f, 5, false, 0},
                           {-85, 0.6f, 0, false, 0}, {-88, 0.5f, 0, false, 0}};
    addDeaths("WRCH", 'I', f, mc, d, 5, 14, 13, 18, 2, RED, sheet, [&](Image& img, int i) {
        if (i == 0) bloodSpray(img, mc.ox + 8.f, mc.oy - 22.f, 26, 16, RED, 9500);
    });
    sheetOut("spr_wretch", sheet, 8);
}

void genHollowman() {
    MonsterCanvas mc{128, 168, 64, 156};
    BuildFn f = buildHollowman;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("HOLW", (char)('A' + w), f, p, mc, &sheet);
    }
    for (int a = 1; a <= 3; ++a) {
        Pose p;
        p.attack = a;
        addRotations("HOLW", (char)('D' + a), f, p, mc, &sheet);
    }
    Pose pain; pain.pain = true;
    addRotations("HOLW", 'H', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.2f, -12, true, 0}, {0, 0.6f, 12, true, 0}, {-30, 0.95f, 28, false, 0},
                           {-70, 0.8f, 12, false, 0}, {-88, 0.6f, 0, false, 0}};
    addDeaths("HOLW", 'I', f, mc, d, 5, 30, 12, 26, 4, PURPLE, sheet);
    sheetOut("spr_hollowman", sheet, 8);
}

void genMarionette() {
    MonsterCanvas mc{112, 136, 56, 126};
    BuildFn f = buildMarionette;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        p.bob = (w & 1) ? 1.0f : 0.f;
        addRotations("MRNT", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose up; up.attack = 1;
    addRotations("MRNT", 'E', f, up, mc, &sheet);
    Pose fire; fire.attack = 2; fire.flash = true;
    addRotations("MRNT", 'F', f, fire, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("MRNT", 'G', f, pain, mc, &sheet);
    // death: strings snap (H), it drops limp (I), crumples (J/K) and lies broken (L)
    const DeathKey d[5] = {{0, 0.0f, 0, true, 1}, {-25, 0.3f, 10, true, 2}, {-60, 0.7f, 20, false, 2},
                           {-85, 0.6f, 5, false, 2}, {-88, 0.5f, 0, false, 2}};
    addDeaths("MRNT", 'H', f, mc, d, 5, 10, 0, 0, 0, RED, sheet, [&](Image& img, int i) {
        if (i == 0) sparks(img, mc.ox, mc.oy - 70.f, 14, 18, MAGENTA, 9600);
        if (i >= 3) {
            for (int k = 0; k < 9; ++k) {  // porcelain shards
                int x = (int)(mc.ox - 16 + hashf(k, 0, 9610 + i) * 32), y = (int)(mc.oy - 2 - hashf(k, 1, 9610 + i) * 6);
                img.set(x, y, rampIndex(BONE, 1 + k % 3));
                img.set(x + 1, y, rampIndex(BONE, 3));
            }
        }
    });
    sheetOut("spr_marionette", sheet, 8);
}

void genBroodmother() {
    MonsterCanvas mc{208, 128, 104, 116};
    BuildFn f = buildBroodmother;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("BRDM", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose spitP; spitP.attack = 1; spitP.flash = true;
    addRotations("BRDM", 'E', f, spitP, mc, &sheet);
    Pose birth; birth.attack = 2;
    addRotations("BRDM", 'F', f, birth, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("BRDM", 'G', f, pain, mc, &sheet);
    const DeathKey d[5] = {{0, 0.0f, 0, true, 1}, {0, 0.45f, 0, true, 1}, {-60, 0.7f, 0, false, 1},
                           {-140, 0.6f, 0, false, 1}, {-180, 0.5f, 0, false, 1}};
    addDeaths("BRDM", 'H', f, mc, d, 5, 10, 34, 30, -10, MAGENTA, sheet, [&](Image& img, int i) {
        if (i == 0) {
            stamp(img, ringBurst(24, 4, MAGENTA, 9700, 0.8f), mc.ox + 18.f, mc.oy - 46.f);
            stamp(img, orb(10, MAGENTA, 9701, 0.9f, 0.5f), mc.ox + 18.f, mc.oy - 46.f);
        }
        if (i == 1) stamp(img, ringBurst(30, 3, MAGENTA, 9702, 0.35f), mc.ox + 18.f, mc.oy - 40.f);
    });
    sheetOut("spr_broodmother", sheet, 8);
}

void genBrood() {
    MonsterCanvas mc{72, 48, 36, 40};
    BuildFn f = buildBrood;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("BROD", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose bite; bite.attack = 1;
    addRotations("BROD", 'E', f, bite, mc, &sheet);
    Pose pain; pain.pain = true;
    addRotations("BROD", 'F', f, pain, mc, &sheet);
    const DeathKey d[4] = {{0, 0.2f, 0, true, 1}, {-90, 0.4f, 0, false, 1}, {-180, 0.5f, 0, false, 1},
                           {-180, 0.6f, 0, false, 1}};
    addDeaths("BROD", 'G', f, mc, d, 4, 3, 7, 8, -2, MAGENTA, sheet, [&](Image& img, int i) {
        if (i == 0) sparks(img, mc.ox, mc.oy - 8.f, 8, 9, MAGENTA, 9800);
    });
    sheetOut("spr_brood", sheet, 8);
}

void genShroud() {
    MonsterCanvas mc{112, 136, 56, 126};
    BuildFn f = buildShroud;
    std::vector<Image> sheet;
    for (int fr = 0; fr < 2; ++fr) {
        Pose p;
        p.var = fr;
        p.bob = fr ? 1.5f : 0;
        addRotations("SHRD", (char)('A' + fr), f, p, mc, &sheet);
    }
    Pose wind; wind.attack = 1;
    addRotations("SHRD", 'C', f, wind, mc, &sheet);
    Pose cast; cast.attack = 2; cast.flash = true;
    addRotations("SHRD", 'D', f, cast, mc, &sheet);
    Pose pain; pain.pain = true; pain.var = 1;
    addRotations("SHRD", 'E', f, pain, mc, &sheet);
    auto front = [&](const Pose& p) {
        Model m;
        buildShroud(m, p);
        m.apply(Xf{rotZ(deg(285)), V3()});
        return render(m, orthoCam(10), mc.W, mc.H, (float)mc.ox, (float)mc.oy);
    };
    float cy = mc.oy - 52.f;
    {
        Pose p; p.pain = true; p.attack = 1;
        Image img = front(p);
        stamp(img, ringBurst(20, 3.5f, GREEN, 9900, 0.8f), (float)mc.ox + 4, cy);
        sparks(img, mc.ox + 4.f, cy, 16, 26, YELLOW, 9901);
        addSprite("SHRDF0", img, mc.ox, mc.oy, 0);
        sheet.push_back(g_spr.back().img);
    }
    {
        Pose p; p.pain = true; p.kneel = 0.5f;
        Image img = front(p);
        stamp(img, smoke(18, 9910, 0.25f, 9), (float)mc.ox, cy + 6);
        stamp(img, ringBurst(26, 3, GREEN, 9911, 0.35f), (float)mc.ox + 4, cy);
        addSprite("SHRDG0", img, mc.ox, mc.oy, 0);
        sheet.push_back(g_spr.back().img);
    }
    const DeathKey d[3] = {{-40, 0.8f, 20, false, 1}, {-88, 0.6f, 0, false, 1}, {-90, 0.5f, 0, false, 0}};
    addDeaths("SHRD", 'H', f, mc, d, 3, 16, 0, 0, 0, RED, sheet, [&](Image& img, int i) {
        if (i == 0) stamp(img, smoke(14, 9920, 0.3f, 10), (float)mc.ox, mc.oy - 30.f);
        if (i == 2) sparks(img, mc.ox, mc.oy - 8.f, 6, 10, GREEN, 9921);
    });
    sheetOut("spr_shroud", sheet, 8);
}

void genAbomination() {
    MonsterCanvas mc{224, 184, 112, 172};
    BuildFn f = buildAbomination;
    std::vector<Image> sheet;
    for (int w = 0; w < 4; ++w) {
        Pose p;
        p.walk = w;
        addRotations("ABOM", (char)('A' + w), f, p, mc, &sheet);
    }
    Pose wind; wind.attack = 1;
    addRotations("ABOM", 'E', f, wind, mc, &sheet);
    Pose spitP; spitP.attack = 2; spitP.flash = true;
    addRotations("ABOM", 'F', f, spitP, mc, &sheet);
    Pose raise; raise.attack = 3;
    addRotations("ABOM", 'G', f, raise, mc, &sheet);
    {
        Pose pound; pound.attack = 4;
        for (int r = 1; r <= 8; ++r) {
            Image img = renderMonsterRot(f, pound, r, mc);
            // shock dust ring at the feet
            stamp(img, ringBurst(44, 4, BONE, 9990 + r, 0.55f), (float)mc.ox, mc.oy - 2.f);
            sparks(img, mc.ox, mc.oy - 8.f, 18, 40, TEAL, 9980 + r);
            addSprite(std::string("ABOMH") + kRotDigit[r], img, mc.ox, mc.oy, 2);
            sheet.push_back(g_spr.back().img);
        }
    }
    Pose pain; pain.pain = true;
    addRotations("ABOM", 'I', f, pain, mc, &sheet);
    const DeathKey d[7] = {{0, 0.1f, -12, true, 0}, {0, 0.45f, 0, true, 0}, {0, 0.85f, 18, false, 0},
                           {-30, 0.9f, 26, false, 0}, {-60, 0.75f, 16, false, 0}, {-86, 0.55f, 0, false, 0},
                           {-88, 0.45f, 0, false, 0}};
    addDeaths("ABOM", 'J', f, mc, d, 7, 40, 34, 44, 8, RED, sheet, [&](Image& img, int i) {
        if (i <= 2) {
            bloodSpray(img, mc.ox + 10.f, mc.oy - 70.f + i * 14, 50, 34 + i * 6, RED, 9960 + i);
            sparks(img, mc.ox, mc.oy - 60.f + i * 12, 12, 30, TEAL, 9970 + i);
        }
    });
    sheetOut("spr_abomination", sheet, 8);
}

// ---------------------------------------------------------------------------
// Items & decorations (rotation 0, seen from slightly above)
// ---------------------------------------------------------------------------
void addItem(const std::string& name, const std::function<void(Model&)>& f, float pitch = 25, float yaw = 300,
             int sink = 1, float scale = 1, std::vector<Image>* sheet = nullptr) {
    Model m;
    f(m);
    m.apply(Xf{rotZ(deg(yaw)), V3()});
    Cam c = orthoCam(pitch);
    c.scale = scale;
    const int W = 128, H = 160, ox = 64, oy = 140;
    Image img = render(m, c, W, H, (float)ox, (float)oy);
    addSprite(name, img, ox, oy, sink);
    if (sheet) sheet->push_back(g_spr.back().img);
}

// ---------------------------------------------------------------------------
// First-person weapons (perspective, 320x200 virtual screen)
// ---------------------------------------------------------------------------
// Weapons point along +x (+y = left). Guns are rendered by a level camera looking
// straight down the barrel axis, with its optical centre at the centre of the 320x200
// screen: that is the game view's vanishing point (and the crosshair), so barrels held
// parallel to the view direction aim exactly at the crosshair. The camera sits slightly
// above and to the left of the gun so it appears low and to the right.
const float kWpnPPX = 160, kWpnPPY = 100;
Cam weaponCam() {
    Cam c;
    c.persp = true;
    c.pos = V3(-28, 0, 14);
    c.fwd = V3(1, 0, 0);
    c.right = V3(0, -1, 0);
    c.up = V3(0, 0, 1);
    c.focal = 220;
    c.vAspect = 1.2f;
    c.light = norm(c.fwd * -0.45f + c.up * 0.8f + V3(0, 0.45f, 0));
    c.edge = 1.5f;
    return c;
}
// The melee baton is not aimed: it keeps the original elevated framing.
const float kBatonPPX = 160, kBatonPPY = 150;
Cam batonCam() {
    Cam c = weaponCam();
    c.focal = 520;
    c.pos = V3(-70, 0, 46);
    c.fwd = norm(V3(12, 0, -2) - c.pos);
    c.up = norm(cross(c.right, c.fwd));
    c.light = norm(c.fwd * -0.45f + c.up * 0.8f + V3(0, 0.45f, 0));
    return c;
}

struct WPose {
    float recoil = 0;   // 0..1
    float pump = 0;     // scattergun fore-grip slide (units back)
    float tilt = 0;     // scattergun: roll/tip toward the viewer while cocking (0..1)
    float shell = -1;   // scattergun: spent shell, -1 none, 0 at the port .. 1 flown out
    float coil = 0.4f;  // pulse rifle coil glow
    int swing = 0;      // baton: 0 ready, 1 wind-up, 2 mid, 3 strike
    bool hands = true;
};

struct WMats {
    int glove, sleeve, cuff;
    explicit WMats(Model& m) {
        glove = m.mat(GRAY, 9.0f, 0, 0.2f);
        sleeve = m.mat(OLIVE, 4.5f, 0, 0.1f);
        cuff = m.mat(OLIVE, 7.0f);
    }
};

void rightArm(Model& m, const WMats& w, V3 hand) {
    V3 shoulder = hand + V3(-30, -8, -26);
    m.cyl(shoulder, hand + V3(-5, -1, -4), 6.8f, w.sleeve);
    m.cyl(hand + V3(-7.5f, -1.4f, -6), hand + V3(-5, -1, -4), 7.1f, w.cuff);
}
void leftArm(Model& m, const WMats& w, V3 hand) {
    V3 shoulder = hand + V3(-26, 22, -26);
    m.cyl(shoulder, hand + V3(-4, 3, -4), 6.4f, w.sleeve);
    m.cyl(hand + V3(-6.5f, 5, -6.5f), hand + V3(-4, 3, -4), 6.7f, w.cuff);
}

void buildPistol(Model& m, const WPose& w) {
    int slideM = m.mat(STEEL, 3.0f, 0, 0.9f);
    int frameM = m.mat(GRAY, 7.5f, 0, 0.5f);
    int gripM = m.mat(GRAY, 10.0f, 0, 0.2f);
    int accent = m.mat(TEAL, 2, 0.8f);
    WMats wm(m);
    V3 grip(-2, 0.5f, -6);
    m.push(Xf{rotZ(0), V3(0, w.hands ? -9.f : 0.f, 0)});
    m.push(rotAbout(grip, rotY(deg(-13 * w.recoil))));
    m.push(translate(V3(-2.5f * w.recoil, 0, 0)));
    float sb = w.recoil * 3;
    m.box(V3(9 - sb, 0, 4), V3(11, 3.2f, 2.8f), slideM);
    for (int i = 0; i < 4; ++i) m.box(V3(0.5f + i * 1.6f - sb, 3.25f, 4.4f), V3(0.35f, 0.15f, 1.7f), frameM);
    m.box(V3(12 - sb, 3.25f, 5.0f), V3(2.5f, 0.15f, 1.0f), gripM);
    m.box(V3(9 - sb, 3.27f, 2.2f), V3(7, 0.12f, 0.45f), accent);
    m.box(V3(-1.5f - sb, 0, 7.2f), V3(0.8f, 2.2f, 0.6f), frameM);
    m.box(V3(19 - sb, 0, 7.1f), V3(0.8f, 0.7f, 0.5f), frameM);
    m.box(V3(6, 0, 0.2f), V3(8, 3, 2), frameM);
    m.box(V3(-1, 0, -6), V3(3.5f, 2.8f, 6), gripM, rotY(deg(-14)));
    m.cyl(V3(20 - sb, 0, 4), V3(21.5f - sb, 0, 4), 1.6f, gripM);
    if (w.hands) {
        m.ell(grip, V3(5, 4.8f, 6.5f), wm.glove);
        for (int i = 0; i < 3; ++i) m.cap(V3(2.5f, 3.6f, -3 - i * 3), V3(3.5f, -3.6f, -3 - i * 3), 1.7f, wm.glove);
        m.cap(V3(-3, 3.9f, -1.5f), V3(5, 3.8f, 1.4f), 1.7f, wm.glove);
        rightArm(m, wm, grip);
    }
    m.pop();
    m.pop();
    m.pop();
}
Xf pistolXf() { return Xf{rotZ(0), V3(0, -9, 0)}; }
const V3 kPistolMuzzle = V3(23, 0, 4);

void buildScattergun(Model& m, const WPose& w) {
    int barrel = m.mat(STEEL, 4.0f, 0, 0.9f);
    int recv = m.mat(GRAY, 7.5f, 0, 0.5f);
    int wood = m.mat(BROWN, 4.0f, 0, 0.3f);
    WMats wm(m);
    V3 grip(-4, 0.5f, -4);
    m.push(Xf{rotZ(0), V3(0, w.hands ? -7.f : 0.f, 0)});
    // Cocking: swing the muzzle left and up and raise the gun, so the fore-grip and the
    // left hand racking it are seen from the side; a slight roll keeps the ejection port in view.
    m.push(rotAbout(grip, rotZ(deg(26 * w.tilt)) * rotY(deg(-9 * w.tilt)) * rotX(deg(-12 * w.tilt))));
    m.push(translate(V3(-1 * w.tilt, 3.0f * w.tilt, 3.0f * w.tilt)));
    m.push(rotAbout(grip, rotY(deg(-10 * w.recoil))));
    m.push(translate(V3(-3 * w.recoil, 0, 0)));
    for (float s : {1.f, -1.f}) m.cyl(V3(6, s * 2.3f, 4), V3(44, s * 2.3f, 4), 2.2f, barrel);
    m.box(V3(44, 0, 4), V3(0.8f, 4.6f, 2.4f), recv);
    m.box(V3(25, 0, 6.5f), V3(19, 0.8f, 0.45f), barrel);
    m.box(V3(2, 0, 2.5f), V3(8, 4.4f, 4), recv);
    m.box(V3(3, 4.45f, 3), V3(4, 0.12f, 1.5f), barrel);
    float pf = 22 - w.pump;
    m.ell(V3(pf, 0, 1.5f), V3(8, 5.2f, 4), wood);
    for (int i = -2; i <= 2; ++i) m.box(V3(pf + i * 2.8f, 0, -1.9f), V3(0.45f, 4.4f, 0.8f), recv);
    if (!w.hands) m.box(V3(-10, 0, 0), V3(6, 3.8f, 4.5f), wood, rotY(deg(-6)));
    if (w.hands) {
        // ejection port on the right side of the receiver, open while the action is back
        if (w.pump > 6) m.box(V3(4, -4.45f, 4.2f), V3(3, 0.1f, 1.6f), m.mat(GRAY, 13.0f));
        if (w.shell >= 0) {
            int hull = m.mat(RED, 4.5f, 0, 0.5f);
            int brass = m.mat(YELLOW, 3.5f, 0, 0.9f);
            float t = w.shell;
            V3 c = V3(4, -6.5f, 4.6f) + (V3(-1, -17, 12) - V3(4, -6.5f, 4.6f)) * t;
            V3 ax = norm(V3(0, -1, 0) + (V3(0.7f, -0.2f, 0.7f) - V3(0, -1, 0)) * t);
            m.cyl(c - ax * 2.6f, c + ax * 1.8f, 1.3f, hull);
            m.cyl(c + ax * 1.8f, c + ax * 2.7f, 1.45f, brass);
        }
        m.ell(grip, V3(5, 4.8f, 5.5f), wm.glove);
        rightArm(m, wm, grip);
        V3 lh(pf, 0.5f, -2.8f);
        m.ell(lh, V3(5.5f, 5.5f, 4), wm.glove);
        leftArm(m, wm, lh);
    }
    m.pop();
    m.pop();
    m.pop();
    m.pop();
    m.pop();
}
Xf scatterXf() { return Xf{rotZ(0), V3(0, -7, 0)}; }
const V3 kScatterMuzzle = V3(46, 0, 4);

void buildPulseRifle(Model& m, const WPose& w) {
    int body = m.mat(STEEL, 5.0f, 0, 0.8f);
    int dark = m.mat(GRAY, 10.0f, 0, 0.4f);
    int trim = m.mat(PURPLE, 5.0f, 0, 0.6f);
    int coil = m.mat(TEAL, 5.5f - w.coil * 4.5f, 0.6f + 0.4f * w.coil);
    WMats wm(m);
    V3 grip(-2.5f, 0.5f, -6);
    m.push(Xf{rotZ(0), V3(0, w.hands ? -8.f : 0.f, 0)});
    m.push(rotAbout(grip, rotY(deg(-5 * w.recoil))));
    m.push(translate(V3(-2 * w.recoil, 0, 0)));
    m.box(V3(6, 0, 2), V3(14, 4.8f, 4), body);
    m.box(V3(8, 0, 7), V3(10, 3, 1.8f), dark);
    m.box(V3(8, 4.85f, 2), V3(11, 0.15f, 1.1f), trim);
    m.box(V3(8, -4.85f, 2), V3(11, 0.15f, 1.1f), trim);
    m.cyl(V3(19, 0, 2.5f), V3(38, 0, 2.5f), 3, body);
    for (float cx : {23.f, 28.f, 33.f}) m.cyl(V3(cx - 1, 0, 2.5f), V3(cx + 1, 0, 2.5f), 4.4f, coil);
    m.box(V3(38.5f, 0, 6.2f), V3(3.2f, 1.2f, 0.8f), dark);
    m.box(V3(38.5f, 0, -1.2f), V3(3.2f, 1.2f, 0.8f), dark);
    m.box(V3(-2, 0, -5.5f), V3(3.4f, 2.8f, 5.5f), dark, rotY(deg(-12)));
    if (w.hands) {
        m.ell(grip, V3(5, 4.8f, 6), wm.glove);
        rightArm(m, wm, grip);
        V3 lh(16, 0.5f, -3);
        m.ell(lh, V3(5.2f, 5.2f, 3.8f), wm.glove);
        leftArm(m, wm, lh);
    }
    m.pop();
    m.pop();
    m.pop();
}
Xf pulseXf() { return Xf{rotZ(0), V3(0, -8, 0)}; }
const V3 kPulseMuzzle = V3(42, 0, 2.5f);

void buildBaton(Model& m, const WPose& w) {
    int grip = m.mat(GRAY, 10.5f, 0, 0.2f);
    int shaft = m.mat(STEEL, 3.0f, 0, 0.9f);
    int tip = m.mat(TEAL, w.swing == 3 ? 0.5f : 2.f, 0.9f);
    int spark = m.mat(TEAL, 0, 1.0f);
    WMats wm(m);
    V3 hand;
    M3 rot;
    switch (w.swing) {
        default:
        case 0: hand = V3(8, -15, -10); rot = rotX(deg(-15)) * rotY(deg(45)); break;
        case 1: hand = V3(2, -17, 0); rot = rotX(deg(30)) * rotY(deg(-10)); break;
        case 2: hand = V3(14, -6, -4); rot = rotX(deg(-55)) * rotY(deg(60)); break;
        case 3: hand = V3(16, 3, -8); rot = rotX(deg(-80)) * rotY(deg(50)); break;
    }
    m.push(Xf{rot, hand});
    m.cyl(V3(0, 0, -4), V3(0, 0, 5), 2.4f, grip);
    m.cyl(V3(0, 0, 5), V3(0, 0, 6.2f), 3.4f, shaft);
    m.cyl(V3(0, 0, 6.2f), V3(0, 0, 24), 1.8f, shaft);
    m.cyl(V3(0, 0, 24), V3(0, 0, 29), 2.4f, tip);
    for (int i = 0; i < 3; ++i) m.cyl(V3(0, 0, 10 + i * 4.5f), V3(0, 0, 10.8f + i * 4.5f), 2.1f, grip);
    if (w.swing == 3) {
        m.sph(V3(0, 0, 29.5f), 3.2f, spark);
        for (int i = 0; i < 6; ++i) {
            float a = i * PI / 3;
            m.cap(V3(0, 0, 29.5f), V3(std::cos(a) * 8, std::sin(a) * 8, 29.5f + (i % 2) * 3), 0.6f, spark);
        }
    }
    m.ell(V3(0, 0, 0.5f), V3(4.6f, 4.4f, 5), wm.glove);
    m.pop();
    rightArm(m, wm, hand);
}

Image renderWeapon(const std::function<void(Model&)>& f, bool aimed = true) {
    Model m;
    f(m);
    if (!aimed) return render(m, batonCam(), 320, 200, kBatonPPX, kBatonPPY);
    return render(m, weaponCam(), 320, 200, kWpnPPX, kWpnPPY);
}

void muzzleFlash(Image& canvas, V3 muzzle, int R, int ramp, int seed) {
    float px, py;
    project(weaponCam(), muzzle, kWpnPPX, kWpnPPY, px, py);
    Image o = orb(R, ramp, seed, 1.0f, 0.7f);
    int S = o.w, pad = R + 8;
    float c = S / 2.f;
    Image star(S + 2 * pad, S + 2 * pad);
    star.blit(o, pad, pad);
    for (int i = 0; i < 10; ++i) {
        float a = i * PI / 5 + hashf(i, 0, seed) * 0.35f;
        float L = R + 4 + (R + 4) * hashf(i, 1, seed);
        for (float t = R * 0.6f; t < L; t += 0.4f) {
            int sh = 1 + (int)(t / L * 8);
            star.set((int)(pad + c + std::cos(a) * t), (int)(pad + c + std::sin(a) * t * 0.85f), rampIndex(ramp, sh));
        }
    }
    stamp(canvas, star, px, py);
}

void genWeapons(std::vector<Image>& sheet) {
    auto out = [&](const std::string& name, const Image& img) {
        addPSprite(name, img);
        sheet.push_back(img);
    };
    for (int s = 0; s < 4; ++s) {
        WPose w;
        w.swing = s;
        out(std::string("BATN") + (char)('A' + s) + "0", renderWeapon([&](Model& m) { buildBaton(m, w); }, false));
    }
    const float pr[3] = {0, 1, 0.45f};
    for (int f = 0; f < 3; ++f) {
        WPose w;
        w.recoil = pr[f];
        out(std::string("PSTG") + (char)('A' + f) + "0", renderWeapon([&](Model& m) { buildPistol(m, w); }));
    }
    for (int f = 0; f < 2; ++f) {
        Image c(320, 200);
        muzzleFlash(c, pistolXf().p(kPistolMuzzle + V3(-1.5f, 0, 4.5f)), f ? 5 : 8, f ? ORANGE : YELLOW, 6000 + f);
        out(std::string("PSTF") + (char)('A' + f) + "0", c);
    }
    // A idle, B fire, C settle, D-G pump action (rack back, eject, slam forward)
    const float sr[7] = {0, 1, 0.45f, 0.15f, 0, 0, 0};
    const float sp[7] = {0, 0, 0, 6, 13, 13, 5};
    const float st[7] = {0, 0, 0, 0.55f, 1, 1, 0.5f};
    const float ss[7] = {-1, -1, -1, -1, 0, 1, -1};
    for (int f = 0; f < 7; ++f) {
        WPose w;
        w.recoil = sr[f];
        w.pump = sp[f];
        w.tilt = st[f];
        w.shell = ss[f];
        out(std::string("SCTG") + (char)('A' + f) + "0", renderWeapon([&](Model& m) { buildScattergun(m, w); }));
    }
    for (int f = 0; f < 2; ++f) {
        Image c(320, 200);
        muzzleFlash(c, scatterXf().p(kScatterMuzzle + V3(-2, 0, 6)), f ? 8 : 12, f ? ORANGE : YELLOW, 6100 + f);
        out(std::string("SCTF") + (char)('A' + f) + "0", c);
    }
    const float pc[3] = {0.3f, 1.0f, 0.65f};
    const float prr[3] = {0, 1, 0.4f};
    for (int f = 0; f < 3; ++f) {
        WPose w;
        w.coil = pc[f];
        w.recoil = prr[f];
        out(std::string("PULG") + (char)('A' + f) + "0", renderWeapon([&](Model& m) { buildPulseRifle(m, w); }));
    }
    for (int f = 0; f < 2; ++f) {
        Image c(320, 200);
        muzzleFlash(c, pulseXf().p(kPulseMuzzle + V3(-1, 0, 2.5f)), f ? 6 : 9, TEAL, 6200 + f);
        out(std::string("PULF") + (char)('A' + f) + "0", c);
    }
}

// ---------------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------------
void genItems(std::vector<Image>& sheet) {
    auto item = [&](const std::string& n, const std::function<void(Model&)>& f, float pitch = 25, int sink = 1,
                    float scale = 1, float yaw = 300) { addItem(n, f, pitch, yaw, sink, scale, &sheet); };

    // health vial (3 glow frames)
    for (int fr = 0; fr < 3; ++fr)
        item(std::string("HVIA") + (char)('A' + fr) + "0", [fr](Model& m) {
            int glass = m.mat(GREEN, 2.5f, 0.25f + fr * 0.25f, 1.0f);
            int steel = m.mat(STEEL, 3, 0, 0.8f);
            m.cyl(V3(0, 0, 0), V3(0, 0, 8), 3.2f, glass);
            m.cyl(V3(0, 0, 8), V3(0, 0, 10), 1.6f, glass);
            m.cyl(V3(0, 0, 10), V3(0, 0, 12), 2.1f, steel);
            m.cyl(V3(0, 0, -0.01f), V3(0, 0, 1), 3.4f, steel);
        });
    item("HMSMA0", [](Model& m) {
        int body = m.mat(BONE, 1.5f, 0, 0.4f);
        int cross = m.mat(GREEN, 2.5f, 0.2f);
        int dark = m.mat(GRAY, 9);
        m.box(V3(0, 0, 3.5f), V3(6, 4.5f, 3.5f), body);
        m.box(V3(0, 0, 7.05f), V3(3.6f, 1, 0.12f), cross);
        m.box(V3(0, 0, 7.05f), V3(1, 3.6f, 0.12f), cross);
        m.box(V3(6.05f, 0, 3.5f), V3(0.12f, 2.8f, 0.8f), cross);
        m.box(V3(6.05f, 0, 3.5f), V3(0.12f, 0.8f, 2.8f), cross);
        m.box(V3(0, 0, 3.5f), V3(6.1f, 4.6f, 0.3f), dark);
    });
    item("HMEDA0", [](Model& m) {
        int body = m.mat(BONE, 1.5f, 0, 0.4f);
        int cross = m.mat(GREEN, 2.5f, 0.2f);
        int dark = m.mat(GRAY, 9, 0, 0.4f);
        m.box(V3(0, 0, 5), V3(9, 6, 5), body);
        m.box(V3(0, 0, 10.05f), V3(5, 1.4f, 0.12f), cross);
        m.box(V3(0, 0, 10.05f), V3(1.4f, 4.5f, 0.12f), cross);
        m.box(V3(9.05f, 0, 5), V3(0.12f, 3.8f, 1.1f), cross);
        m.box(V3(9.05f, 0, 5), V3(0.12f, 1.1f, 3.8f), cross);
        m.box(V3(0, 0, 6), V3(9.1f, 6.1f, 0.4f), dark);
        m.cap(V3(-3, 0, 11.2f), V3(3, 0, 11.2f), 0.9f, dark);
        m.cyl(V3(-3, 0, 10), V3(-3, 0, 11.2f), 0.7f, dark);
        m.cyl(V3(3, 0, 10), V3(3, 0, 11.2f), 0.7f, dark);
    });
    for (int fr = 0; fr < 4; ++fr)
        item(std::string("HOVR") + (char)('A' + fr) + "0", [fr](Model& m) {
            float pulse = std::sin(fr * PI / 2);
            int core = m.mat(TEAL, 1.5f - pulse, 0.7f, 1.0f);
            int ringM = m.mat(PURPLE, 2, 0.9f);
            m.sph(V3(0, 0, 15), 8.5f + 0.6f * pulse, core);
            for (int i = 0; i < 16; ++i) {
                float a = i * PI / 8 + fr * 0.2f;
                m.sph(V3(std::cos(a) * 12, std::sin(a) * 12, 15 + std::sin(a) * 3), 1.2f, ringM);
            }
        }, 10, 0);
    for (int fr = 0; fr < 2; ++fr)
        item(std::string("ARSH") + (char)('A' + fr) + "0", [fr](Model& m) {
            int sh = m.mat(STEEL, 1.5f, 0, fr ? 1.4f : 0.8f);
            int gem = m.mat(BLUE, fr ? 1.f : 3.f, 0.9f);
            m.ell(V3(0, 0, 7), V3(1.8f, 5.5f, 6.5f), sh, rotY(deg(-15)));
            m.sph(V3(1.6f, 0, 7.6f), 2, gem);
        }, 15, 1, 1.4f);
    for (int fr = 0; fr < 2; ++fr)
        item(std::string("ARLT") + (char)('A' + fr) + "0", [fr](Model& m) {
            int vest = m.mat(OLIVE, 2.5f, 0, 0.3f);
            int plate = m.mat(OLIVE, 1.0f, 0, 0.6f);
            int strap = m.mat(BROWN, 6);
            int led = m.mat(GREEN, fr ? 1.f : 8.f, 0.9f);
            m.ell(V3(0, 0, 11), V3(5, 10, 10), vest);
            m.box(V3(4.2f, 0, 12), V3(1.4f, 7, 6), plate, rotY(deg(-6)));
            for (float s : {1.f, -1.f}) m.ell(V3(0, s * 7, 20), V3(4, 3, 2), strap);
            m.box(V3(5.7f, -4, 15), V3(0.2f, 1, 0.8f), led);
        }, 15);
    for (int fr = 0; fr < 2; ++fr)
        item(std::string("ARHV") + (char)('A' + fr) + "0", [fr](Model& m) {
            int vest = m.mat(STEEL, 3.0f, 0, 0.5f);
            int plate = m.mat(BLUE, 4.0f, 0, 0.8f);
            int led = m.mat(BLUE, fr ? 1.f : 8.f, 0.9f);
            m.ell(V3(0, 0, 12), V3(6, 11, 11), vest);
            m.box(V3(5, 0, 13), V3(1.8f, 8, 6.5f), plate, rotY(deg(-6)));
            m.box(V3(5.2f, 0, 4.5f), V3(1.5f, 7, 2), plate);
            for (float s : {1.f, -1.f}) m.ell(V3(0, s * 9, 20), V3(5.5f, 4.5f, 3), plate);
            m.box(V3(6.9f, 0, 14), V3(0.2f, 3, 0.6f), led);
        }, 15);
    item("SACKA0", [](Model& m) {
        int bag = m.mat(BROWN, 3.5f, 0, 0.15f);
        int flap = m.mat(BROWN, 5.0f, 0, 0.2f);
        int buckle = m.mat(YELLOW, 4, 0, 0.9f);
        m.ell(V3(0, 0, 8), V3(6, 9, 8), bag);
        m.box(V3(1, 0, 13), V3(6.2f, 7, 2.5f), flap, rotY(deg(-10)));
        for (float s : {1.f, -1.f}) m.ell(V3(5, s * 5, 5.5f), V3(2.2f, 3, 3), flap);
        m.box(V3(7.1f, 0, 11), V3(0.3f, 1, 1), buckle);
    });
    const struct { const char* n; int ramp; } keys[3] = {{"KBLU", BLUE}, {"KYEL", YELLOW}, {"KRED", RED}};
    for (auto& k : keys)
        for (int fr = 0; fr < 2; ++fr) {
            int ramp = k.ramp;
            item(std::string(k.n) + (char)('A' + fr) + "0", [ramp, fr](Model& m) {
                int card = m.mat(BONE, 3, 0, 0.6f);
                int stripe = m.mat(ramp, fr ? 1.0f : 3.5f, fr ? 0.9f : 0.2f);
                int chip = m.mat(YELLOW, 3, 0, 1.0f);
                m.push(Xf{rotZ(deg(20)) * rotY(deg(-25)), V3(0, 0, 4)});
                m.box(V3(0, 0, 3.5f), V3(0.5f, 5, 3.5f), card);
                m.box(V3(0.55f, 0, 5.4f), V3(0.08f, 5, 1.1f), stripe);
                m.box(V3(0.55f, -2.4f, 2), V3(0.08f, 1.3f, 1.0f), chip);
                m.pop();
            }, 15, 0, 1.9f);
        }
    item("AMCLA0", [](Model& m) {
        int mag = m.mat(GRAY, 7, 0, 0.6f);
        int brass = m.mat(YELLOW, 3, 0, 1.0f);
        m.box(V3(0, 0, 5), V3(1.7f, 3.6f, 5), mag, rotY(deg(-8)));
        m.cap(V3(0, -1.2f, 10), V3(1.2f, -1.2f, 11.2f), 0.9f, brass);
        m.cap(V3(0, 1.2f, 10.3f), V3(1.2f, 1.2f, 11.5f), 0.9f, brass);
    }, 25, 1, 1.5f);
    item("AMBXA0", [](Model& m) {
        int box = m.mat(OLIVE, 4, 0, 0.3f);
        int lid = m.mat(OLIVE, 6, 0, 0.3f);
        int label = m.mat(YELLOW, 3.5f, 0, 0.3f);
        m.box(V3(0, 0, 4.5f), V3(8, 5.5f, 4.5f), box);
        m.box(V3(0, 0, 9.2f), V3(8.3f, 5.8f, 0.5f), lid);
        m.box(V3(8.05f, 0, 5), V3(0.12f, 4.5f, 1.6f), label);
        m.box(V3(0, 0, 9.8f), V3(1.2f, 3, 0.3f), label);
    });
    item("AMSHA0", [](Model& m) {
        int shell = m.mat(RED, 3, 0, 0.6f);
        int brass = m.mat(YELLOW, 3, 0, 1.0f);
        for (int i = 0; i < 4; ++i) {
            float y = -3.9f + i * 2.6f;
            m.cyl(V3(-4, y, 1.6f), V3(3, y, 1.6f), 1.5f, shell);
            m.cyl(V3(3, y, 1.6f), V3(4.6f, y, 1.6f), 1.55f, brass);
        }
    }, 35);
    item("AMSBA0", [](Model& m) {
        int box = m.mat(RED, 6, 0, 0.3f);
        int lid = m.mat(RED, 8, 0, 0.3f);
        int brass = m.mat(YELLOW, 3, 0, 0.8f);
        m.box(V3(0, 0, 5), V3(9, 6, 5), box);
        m.box(V3(0, 0, 10.2f), V3(9.3f, 6.3f, 0.5f), lid);
        for (int i = 0; i < 3; ++i) m.box(V3(9.05f, -3 + i * 3, 5), V3(0.15f, 0.9f, 2.4f), brass);
    });
    item("AMCEA0", [](Model& m) {
        int body = m.mat(STEEL, 3.5f, 0, 0.7f);
        int band = m.mat(TEAL, 2, 0.85f);
        int term = m.mat(GRAY, 7, 0, 0.5f);
        m.cyl(V3(0, 0, 0), V3(0, 0, 10), 3.8f, body);
        m.cyl(V3(0, 0, 2), V3(0, 0, 3.5f), 3.95f, band);
        m.cyl(V3(0, 0, 6.5f), V3(0, 0, 8), 3.95f, band);
        m.cyl(V3(0, 0, 10), V3(0, 0, 11.5f), 1.5f, term);
    });
    item("AMCBA0", [](Model& m) {
        int body = m.mat(STEEL, 3.5f, 0, 0.6f);
        int win = m.mat(TEAL, 2, 0.85f);
        int bump = m.mat(RUST, 4, 0, 0.4f);
        m.box(V3(0, 0, 6), V3(7, 5, 6), body);
        m.box(V3(7.05f, 0, 6), V3(0.12f, 3.5f, 4), win);
        m.box(V3(0, 5.05f, 6), V3(4.5f, 0.12f, 3.5f), win);
        for (float sx : {1.f, -1.f})
            for (float sy : {1.f, -1.f}) m.cyl(V3(sx * 7, sy * 5, 0), V3(sx * 7, sy * 5, 12), 1.2f, bump);
        m.cap(V3(-3, 0, 13.2f), V3(3, 0, 13.2f), 0.9f, bump);
    });
    // weapon pickups lying on the floor (side view)
    item("WSCTA0", [](Model& m) {
        WPose w;
        w.hands = false;
        buildScattergun(m, w);
        m.apply(Xf{rotX(deg(90)), V3()});
        float mz = m.minZ();
        m.apply(translate(V3(-17, 0, -mz)));
    }, 35, 0, 0.9f, 0);
    item("WPULA0", [](Model& m) {
        WPose w;
        w.hands = false;
        w.coil = 0.6f;
        buildPulseRifle(m, w);
        m.apply(Xf{rotX(deg(90)), V3()});
        float mz = m.minZ();
        m.apply(translate(V3(-17, 0, -mz)));
    }, 35, 0, 0.9f, 0);

    // decorations
    for (int fr = 0; fr < 2; ++fr)
        item(std::string("FLMP") + (char)('A' + fr) + "0", [fr](Model& m) {
            int steel = m.mat(STEEL, 3.5f, 0, 0.7f);
            int dark = m.mat(GRAY, 9, 0, 0.4f);
            int bulb = m.mat(YELLOW, fr ? 2.f : 0.5f, 0.95f);
            m.cyl(V3(0, 0, 0), V3(0, 0, 2.5f), 6, dark);
            m.cyl(V3(0, 0, 2.5f), V3(0, 0, 37), 1.4f, steel);
            m.cyl(V3(0, 0, 37), V3(0, 0, 39), 4.5f, dark);
            m.sph(V3(0, 0, 43), 4.8f, bulb);
            m.cyl(V3(0, 0, 47.5f), V3(0, 0, 48.5f), 3.5f, dark);
            for (int i = 0; i < 4; ++i) {
                float a = i * PI / 2 + PI / 4;
                m.cyl(V3(std::cos(a) * 4.8f, std::sin(a) * 4.8f, 39), V3(std::cos(a) * 3.4f, std::sin(a) * 3.4f, 48), 0.5f, dark);
            }
        }, 8, 1);
    for (int fr = 0; fr < 2; ++fr)
        item(std::string("CANI") + (char)('A' + fr) + "0", [fr](Model& m) {
            int body = m.mat(RED, 3.5f, 0, 0.5f);
            int band = m.mat(STEEL, 4, 0, 0.6f);
            int haz = m.mat(YELLOW, 3, 0, 0.4f);
            int dark = m.mat(GRAY, 9);
            int lamp = m.mat(RED, fr ? 1.5f : 7.f, 0.9f);
            m.cyl(V3(0, 0, 0), V3(0, 0, 38), 9, body);
            m.cyl(V3(0, 0, 0), V3(0, 0, 3), 9.4f, band);
            m.cyl(V3(0, 0, 35), V3(0, 0, 38), 9.4f, band);
            m.cyl(V3(0, 0, 16), V3(0, 0, 22), 9.15f, haz);
            m.cyl(V3(0, 0, 38), V3(0, 0, 40), 6, band);
            m.cyl(V3(0, 0, 40), V3(0, 0, 42), 2, dark);
            m.sph(V3(8.2f, 0, 29), 1.7f, lamp);
        }, 8, 1);
    for (int fr = 0; fr < 2; ++fr)
        item(std::string("TCOL") + (char)('A' + fr) + "0", [fr](Model& m) {
            int steel = m.mat(STEEL, 3.0f, 0, 0.6f);
            int dark = m.mat(STEEL, 8, 0, 0.4f);
            int strip = m.mat(TEAL, 1.5f, 0.9f);
            int stripOff = m.mat(TEAL, 8, 0.1f);
            int top = m.mat(RED, fr ? 1.5f : 7.f, 0.9f);
            m.box(V3(0, 0, 4), V3(11, 11, 4), dark);
            m.cyl(V3(0, 0, 8), V3(0, 0, 88), 8, steel);
            for (int i = 0; i < 4; ++i) {
                float a = i * PI / 2 + PI / 4;
                for (int seg = 0; seg < 4; ++seg) {
                    bool on = ((seg + i + fr) & 1) == 0;
                    m.box(V3(std::cos(a) * 8.1f, std::sin(a) * 8.1f, 18 + seg * 18), V3(0.4f, 1.2f, 8), on ? strip : stripOff, rotZ(a));
                }
            }
            m.box(V3(0, 0, 90), V3(10, 10, 2), dark);
            m.sph(V3(0, 0, 93), 3, top);
        }, 5, 1);
    item("SPILA0", [](Model& m) {
        int stone = m.mat(BONE, 4, 0, 0.1f);
        int band = m.mat(BONE, 6.5f, 0, 0.1f);
        m.cyl(V3(0, 0, 0), V3(0, 0, 40), 12, stone);
        m.cyl(V3(0, 0, 0), V3(0, 0, 4), 13, band);
        m.cyl(V3(0, 0, 36), V3(0, 0, 40), 13, band);
        m.cyl(V3(0, 0, 18), V3(0, 0, 20), 12.4f, band);
    }, 8, 1);
    item("HLMPA0", [](Model& m) {
        int cable = m.mat(GRAY, 10);
        int shade = m.mat(STEEL, 3, 0, 0.7f);
        int bulb = m.mat(YELLOW, 0.5f, 1.0f);
        m.cyl(V3(0, 0, 11), V3(0, 0, 32), 0.6f, cable);
        m.ell(V3(0, 0, 9), V3(7, 7, 3.5f), shade);
        m.sph(V3(0, 0, 5), 3.2f, bulb);
    }, 5, 0);
}

// ---------------------------------------------------------------------------
// Projectiles & effects
// ---------------------------------------------------------------------------
void addFX(const std::string& name, const Image& img, float zCenter) {
    // centred horizontally, centre at zCenter above the actor's z
    int lo = img.w / 2, to = (int)std::lround(img.h / 2.f + zCenter);
    int x0, y0, x1, y1;
    if (!img.bounds(x0, y0, x1, y1)) { x0 = y0 = 0; x1 = y1 = 0; }
    g_spr.push_back({name, img.crop(x0, y0, x1, y1), lo - x0, to - y0});
}

void genFX(std::vector<Image>& sheet) {
    auto fx = [&](const std::string& n, const Image& img, float zc) {
        addFX(n, img, zc);
        sheet.push_back(g_spr.back().img);
    };
    // drone plasma (purple)
    fx("DPLSA0", orb(5, PURPLE, 7000, 0.8f, 0.6f), 4);
    fx("DPLSB0", orb(6, PURPLE, 7001, 1.0f, 0.4f), 4);
    fx("DPLSC0", ringBurst(7, 2.5f, PURPLE, 7002, 0.9f), 4);
    fx("DPLSD0", ringBurst(10, 3, PURPLE, 7003, 0.6f), 4);
    fx("DPLSE0", ringBurst(13, 3, PURPLE, 7004, 0.3f), 4);
    // warden fire bolt (hot)
    {
        for (int f = 0; f < 2; ++f) {
            Image c(30, 22);
            stamp(c, fireball(7, 7100 + f, 0.0f), 18, 11);
            stamp(c, fireball(4, 7110 + f, 0.3f), 8, 11 + (f ? 1.f : -1.f));
            fx(std::string("WFBL") + (char)('A' + f) + "0", c, 5);
        }
        fx("WFBLC0", fireball(11, 7120, 0.05f), 5);
        fx("WFBLD0", fireball(15, 7121, 0.35f), 5);
        fx("WFBLE0", fireball(17, 7122, 0.75f), 5);
    }
    // pulse bolt (cyan)
    fx("PLSBA0", orb(5, TEAL, 7200, 0.6f, 0.8f), 4);
    fx("PLSBB0", orb(4, TEAL, 7201, 0.6f, 1.0f), 4);
    fx("PLSBC0", ringBurst(6, 2.5f, TEAL, 7202, 0.95f), 4);
    fx("PLSBD0", ringBurst(9, 3, TEAL, 7203, 0.6f), 4);
    fx("PLSBE0", ringBurst(12, 3, TEAL, 7204, 0.3f), 4);
    // spitter acid glob (green)
    {
        for (int f = 0; f < 2; ++f) {
            Image c(20, 18);
            stamp(c, orb(5, GREEN, 7700 + f, 0.9f, 0.5f), 12, 9);
            for (int k = 0; k < 5; ++k) {
                int x = 5 - k + (f ? 1 : 0), y = 9 + (int)((hashf(k, f, 7710) - 0.5f) * 6);
                c.set(x, y, rampIndex(GREEN, 2 + k));
            }
            fx(std::string("ACID") + (char)('A' + f) + "0", c, 4);
        }
        fx("ACIDC0", ringBurst(6, 2.5f, GREEN, 7720, 0.95f), 4);
        fx("ACIDD0", ringBurst(9, 3, GREEN, 7721, 0.65f), 4);
        fx("ACIDE0", ringBurst(12, 3, GREEN, 7722, 0.3f), 4);
    }
    // mortar shell (dark casing, glowing fuse) and its explosion
    {
        for (int f = 0; f < 2; ++f) {
            Image c(20, 20);
            stamp(c, orb(5, STEEL, 7800 + f, 0.3f, 0.0f), 10, 10);
            int fx0 = f ? 12 : 8, fy0 = 5;
            c.set(fx0, fy0, rampIndex(HOT, 0));
            c.set(fx0 + 1, fy0, rampIndex(HOT, 2));
            c.set(fx0, fy0 - 1, rampIndex(HOT, 3));
            sparks(c, (float)fx0, (float)fy0, 4, 4, YELLOW, 7810 + f);
            fx(std::string("MSHL") + (char)('A' + f) + "0", c, 4);
        }
        fx("MSHLC0", fireball(14, 7820, 0.0f), 14);
        fx("MSHLD0", fireball(21, 7821, 0.2f), 18);
        fx("MSHLE0", fireball(25, 7822, 0.5f), 20);
        fx("MSHLF0", fireball(27, 7823, 0.85f), 22);
    }
    // canister explosion
    fx("CANIC0", fireball(16, 7300, 0.0f), 22);
    fx("CANID0", fireball(24, 7301, 0.15f), 24);
    fx("CANIE0", fireball(28, 7302, 0.45f), 26);
    fx("CANIF0", fireball(30, 7303, 0.8f), 28);
    // bullet puff
    {
        Image a(13, 13);
        sparks(a, 6.5f, 6.5f, 8, 6, YELLOW, 7400);
        a.set(6, 6, rampIndex(GRAY, 0));
        a.set(7, 6, rampIndex(YELLOW, 1));
        a.set(6, 7, rampIndex(YELLOW, 1));
        fx("SMKPA0", a, 0);
        Image b(13, 13);
        stamp(b, smoke(4, 7401, 0.1f, 5), 6.5f, 6.5f);
        sparks(b, 6.5f, 6.5f, 4, 6, ORANGE, 7402);
        fx("SMKPB0", b, 0);
        fx("SMKPC0", smoke(6, 7403, 0.25f, 7), 0);
        fx("SMKPD0", smoke(7, 7404, 0.45f, 9), 0);
    }
    // blood
    for (int f = 0; f < 3; ++f) {
        Image b(24, 24);
        int n = 26 - f * 7;
        for (int i = 0; i < n; ++i) {
            float a = hashf(i, f, 7500) * 2 * PI, r = (2 + f * 3.5f) * (0.3f + hashf(i, 9, 7500));
            int x = (int)(12 + std::cos(a) * r), y = (int)(12 + std::sin(a) * r + f * 2.5f);
            int sz = (i % 3 == 0) ? 3 : 2;
            for (int dy = 0; dy < sz; ++dy)
                for (int dx = 0; dx < sz; ++dx) b.set(x + dx, y + dy, rampIndex(RED, 3 + (i % 4) + f));
        }
        fx(std::string("BLDS") + (char)('A' + f) + "0", b, 0);
    }
    // teleport fog
    for (int f = 0; f < 6; ++f) {
        Image t(48, 72);
        float life = f / 5.f;
        int count = (int)(160 * (1 - std::fabs(life - 0.35f)));
        for (int i = 0; i < count; ++i) {
            float x = 24 + (hashf(i, 0, 7600) - 0.5f) * 30 * (0.6f + life);
            float y = 68 - hashf(i, 1, 7600) * 60 * (0.3f + life * 0.9f);
            int ramp = (i % 3) ? TEAL : GREEN;
            int sh = (int)(life * 6 + hashf(i, 2, 7600) * 3);
            t.set((int)x, (int)y, rampIndex(ramp, sh));
            if (i % 4 == 0) {
                t.set((int)x + 1, (int)y, rampIndex(ramp, sh + 2));
                t.set((int)x, (int)y - 1, rampIndex(ramp, sh + 2));
            }
        }
        float rr = 6 + life * 16;
        for (int k = 0; k < 64; ++k) {
            float a = k * 2 * PI / 64;
            if (hashf(k, f, 7601) < 0.7f - life * 0.5f)
                t.set((int)(24 + std::cos(a) * rr), (int)(66 + std::sin(a) * rr * 0.3f), rampIndex(TEAL, 1 + (int)(life * 6)));
        }
        if (f < 2) stamp(t, orb(5 + f * 3, TEAL, 7602 + f, 0.8f, 0.5f), 24, 50);
        // bottom of the fog at the actor's feet
        int x0, y0, x1, y1;
        if (!t.bounds(x0, y0, x1, y1)) { x0 = y0 = 0; x1 = y1 = 0; }
        g_spr.push_back({std::string("TPFX") + (char)('A' + f) + "0", t.crop(x0, y0, x1, y1), 24 - x0, 70 - y0});
        sheet.push_back(g_spr.back().img);
    }
    // ---- horror wave projectiles ----
    // marionette needle (bright magenta)
    for (int f = 0; f < 2; ++f) {
        Image c(22, 9);
        for (int x = 3; x <= 17; ++x) c.set(x, 4, rampIndex(MAGENTA, x > 14 ? 0 : (x > 9 ? 2 : 5)));
        c.set(18, 4, rampIndex(GRAY, 0));
        c.set(17, 3, rampIndex(MAGENTA, 1));
        c.set(17, 5, rampIndex(MAGENTA, 1));
        for (int k = 0; k < 4; ++k) c.set(1 + k + f, 4 + ((k + f) % 2 ? 1 : -1), rampIndex(MAGENTA, 7 + k));
        fx(std::string("NEDL") + (char)('A' + f) + "0", c, 3);
    }
    {
        Image c(16, 16);
        sparks(c, 8, 8, 8, 7, MAGENTA, 7900);
        c.set(8, 8, rampIndex(GRAY, 0));
        fx("NEDLC0", c, 3);
        fx("NEDLD0", ringBurst(6, 2, MAGENTA, 7901, 0.8f), 3);
        fx("NEDLE0", ringBurst(8, 2, MAGENTA, 7902, 0.35f), 3);
    }
    // broodmother spit (acid green, yellow core)
    for (int f = 0; f < 2; ++f) {
        Image c(22, 18);
        stamp(c, orb(5, GREEN, 7910 + f, 1.0f, 0.4f), 13, 9);
        stamp(c, orb(2, YELLOW, 7912 + f, 0.5f, 1.0f), 14, 8);
        for (int k = 0; k < 6; ++k) c.set(6 - k / 2, 9 + (int)((hashf(k, f, 7914) - 0.5f) * 7), rampIndex(GREEN, 3 + k));
        fx(std::string("BSPT") + (char)('A' + f) + "0", c, 4);
    }
    fx("BSPTC0", ringBurst(6, 2.5f, YELLOW, 7920, 0.9f), 4);
    fx("BSPTD0", ringBurst(10, 3, GREEN, 7921, 0.6f), 4);
    fx("BSPTE0", ringBurst(13, 3, GREEN, 7922, 0.3f), 4);
    // shroud soul orb (seeker): acid-green orb with a trailing wisp
    for (int f = 0; f < 2; ++f) {
        Image c(30, 20);
        stamp(c, orb(6, GREEN, 7930 + f, 0.7f, 0.9f), 21, 10);
        stamp(c, orb(2, YELLOW, 7932 + f, 0.3f, 1.2f), 22, 9);
        for (int k = 0; k < 14; ++k) {
            float t = k / 13.f;
            int x = 15 - (int)(t * 13), y = 10 + (int)(std::sin(t * 6 + f * 2) * 3);
            if (hashf(k, f, 7934) < 0.85f - t * 0.4f) c.set(x, y, rampIndex(GREEN, 2 + (int)(t * 9)));
        }
        fx(std::string("SORB") + (char)('A' + f) + "0", c, 5);
    }
    {
        Image c(30, 30);
        stamp(c, ringBurst(9, 3, GREEN, 7940, 0.9f), 15, 15);
        sparks(c, 15, 15, 10, 13, YELLOW, 7941);
        fx("SORBC0", c, 5);
        fx("SORBD0", ringBurst(13, 3, GREEN, 7942, 0.55f), 5);
        fx("SORBE0", ringBurst(16, 3, GREEN, 7943, 0.25f), 5);
    }
    // abomination bile (sickly yellow with green flecks)
    for (int f = 0; f < 2; ++f) {
        Image c(24, 22);
        stamp(c, orb(7, YELLOW, 7950 + f, 1.0f, 0.3f), 14, 11);
        for (int k = 0; k < 10; ++k) {
            int x = 9 + (int)(hashf(k, f, 7952) * 11), y = 6 + (int)(hashf(k, f + 3, 7952) * 10);
            c.set(x, y, rampIndex(GREEN, 4 + k % 4));
        }
        for (int k = 0; k < 5; ++k) c.set(5 - k + f, 11 + (int)((hashf(k, f, 7954) - 0.5f) * 6), rampIndex(YELLOW, 4 + k));
        fx(std::string("BLGB") + (char)('A' + f) + "0", c, 5);
    }
    fx("BLGBC0", ringBurst(8, 3, YELLOW, 7960, 0.95f), 5);
    fx("BLGBD0", ringBurst(12, 3, YELLOW, 7961, 0.7f), 5);
    fx("BLGBE0", ringBurst(16, 3, GREEN, 7962, 0.45f), 5);
    fx("BLGBF0", ringBurst(19, 3, GREEN, 7963, 0.2f), 5);
}

Image compositeWeapon(const Image& gun, const Image* flash) {
    ImageRGB bg(320, 200);
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 320; ++x) bg.at(x, y) = y < 100 ? RGB(60, 64, 76) : RGB(70, 58, 44);
    Image c = bg.quantize(0);
    if (flash) c.blit(*flash, 0, 0);
    c.blit(gun, 0, 0);
    return c;
}

}  // namespace

void genSprites(WadWriter& w) {
    g_spr.clear();
    genTrooper();
    genHusk();
    genDrone();
    genWarden();
    genGunner();
    genCharger();
    genLeaper();
    genSwarmer();
    genSpitter();
    genMortar();
    genWretch();
    genHollowman();
    genMarionette();
    genBroodmother();
    genBrood();
    genShroud();
    genAbomination();
    std::vector<Image> itemSheet, fxSheet, wpnSheet;
    genItems(itemSheet);
    genFX(fxSheet);
    size_t wpnStart = g_spr.size();
    genWeapons(wpnSheet);

    w.marker("S_START");
    for (auto& s : g_spr) w.add(s.name, encodePatch(s.img, s.lo, s.to));
    w.marker("S_END");

    if (previewEnabled()) {
        std::vector<std::string> labels;
        size_t itemStart = wpnStart - itemSheet.size() - fxSheet.size();
        for (size_t i = 0; i < itemSheet.size(); ++i) labels.push_back(g_spr[itemStart + i].name);
        saveSheet("spr_items", itemSheet, labels, 10, 3);
        labels.clear();
        for (size_t i = 0; i < fxSheet.size(); ++i) labels.push_back(g_spr[itemStart + itemSheet.size() + i].name);
        saveSheet("spr_fx", fxSheet, labels, 10, 3);
        // weapons composited on a 320x200 frame, with flash where relevant
        std::vector<Image> comp;
        labels.clear();
        auto find = [&](const std::string& n) -> const Image* {
            for (auto& s : g_spr)
                if (s.name == n) return &s.img;
            return nullptr;
        };
        auto place = [&](const std::string& n) {
            Image full(320, 200);
            for (auto& s : g_spr)
                if (s.name == n) full.blit(s.img, 1 - s.lo, 32 - s.to);
            return full;
        };
        (void)find;
        const char* gunsFr[][2] = {{"BATNA0", ""}, {"BATNB0", ""}, {"BATNC0", ""}, {"BATND0", ""},
                                   {"PSTGA0", ""}, {"PSTGB0", "PSTFA0"}, {"PSTGC0", "PSTFB0"},
                                   {"SCTGA0", ""}, {"SCTGB0", "SCTFA0"}, {"SCTGC0", "SCTFB0"}, {"SCTGD0", ""}, {"SCTGE0", ""}, {"SCTGF0", ""}, {"SCTGG0", ""},
                                   {"PULGA0", ""}, {"PULGB0", "PULFA0"}, {"PULGC0", "PULFB0"}};
        for (auto& gf : gunsFr) {
            Image g = place(gf[0]);
            Image fl = place(gf[1]);
            comp.push_back(compositeWeapon(g, gf[1][0] ? &fl : nullptr));
            labels.push_back(gf[0]);
        }
        saveSheet("spr_weapons", comp, labels, 4, 1);
    }
    printf("wadgen: %zu sprite lumps\n", g_spr.size());
}
