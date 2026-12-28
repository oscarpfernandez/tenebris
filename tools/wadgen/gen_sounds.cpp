// Procedurally synthesised, original sound effects for the demo WAD.
//
// Every sound is generated at 11025 Hz from oscillators, filtered noise and
// envelopes, then normalised and stored as a DMX sound lump:
//   u16 format (3), u16 rate, u32 count (samples + 32 pad bytes),
//   16 pad bytes, 8-bit unsigned samples, 16 pad bytes.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "gen.h"

namespace {

constexpr double SR = 11025.0;
constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 2.0 * PI;

using Buf = std::vector<double>;

// ---------------------------------------------------------------------------
// DSP building blocks

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed * 2654435761u + 0x9E3779B9u) { if (!s) s = 1; }
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    double uni() { return (next() >> 8) * (1.0 / 16777216.0); }
    double bi() { return uni() * 2.0 - 1.0; }
};

// Zavalishin TPT state-variable filter: stable at any cutoff / Q.
struct SVF {
    double ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0, k = 1;
    double lp = 0, bp = 0, hp = 0;
    SVF() { set(1000, 0.707); }
    SVF(double fc, double q) { set(fc, q); }
    void set(double fc, double q) {
        fc = std::clamp(fc, 10.0, SR * 0.48);
        double g = std::tan(PI * fc / SR);
        k = 1.0 / std::max(q, 0.05);
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void run(double x) {
        double v3 = x - ic2;
        double v1 = a1 * ic1 + a2 * v3;
        double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        lp = v2;
        bp = v1;
        hp = x - k * v1 - v2;
    }
};

struct OnePole {
    double z = 0, a = 1;
    explicit OnePole(double fc = 1000) { set(fc); }
    void set(double fc) { a = 1.0 - std::exp(-TAU * std::clamp(fc, 1.0, SR * 0.48) / SR); }
    double lp(double x) { return z += a * (x - z); }
    double hp(double x) { return x - lp(x); }
};

double polyblep(double t, double dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0;
    }
    if (t > 1.0 - dt) {
        t = (t - 1.0) / dt;
        return t * t + t + t + 1.0;
    }
    return 0.0;
}

struct Osc {
    double ph = 0;
    explicit Osc(double phase = 0) : ph(phase) {}
    double adv(double f) {
        ph += f / SR;
        ph -= std::floor(ph);
        return ph;
    }
    double sine(double f) { return std::sin(TAU * adv(f)); }
    double saw(double f) {
        double dt = std::min(std::fabs(f) / SR, 0.5);
        double p = adv(f);
        return 2.0 * p - 1.0 - polyblep(p, dt);
    }
    double square(double f, double pw = 0.5) {
        double dt = std::min(std::fabs(f) / SR, 0.5);
        double p = adv(f);
        double v = p < pw ? 1.0 : -1.0;
        v += polyblep(p, dt);
        double q = p + (1.0 - pw);
        q -= std::floor(q);
        v -= polyblep(q, dt);
        return v;
    }
    double tri(double f) { return 1.0 - 4.0 * std::fabs(adv(f) - 0.5); }
};

// Smoothly interpolated random signal in [-1, 1] at `rate` new values per second.
struct SmoothNoise {
    Rng r;
    double a = 0, b = 0, ph = 1, rate;
    SmoothNoise(uint32_t seed, double hz) : r(seed), rate(hz) { b = r.bi(); }
    double next() {
        ph += rate / SR;
        if (ph >= 1.0) {
            ph -= std::floor(ph);
            a = b;
            b = r.bi();
        }
        double t = ph * ph * (3.0 - 2.0 * ph);
        return a + (b - a) * t;
    }
};

Buf make(double sec) { return Buf((size_t)std::lround(sec * SR), 0.0); }
double lerp(double a, double b, double t) { return a + (b - a) * t; }

// Piecewise-linear envelope through (time, level) points.
double pts(double t, std::initializer_list<std::pair<double, double>> p) {
    const std::pair<double, double>* prev = nullptr;
    for (auto& q : p) {
        if (t <= q.first) {
            if (!prev) return q.second;
            double u = (t - prev->first) / std::max(q.first - prev->first, 1e-9);
            return lerp(prev->second, q.second, u);
        }
        prev = &q;
    }
    return prev ? prev->second : 0.0;
}

// Smooth bump: 0 before t0, rises over `atk`, holds, falls over `rel` ending at t1.
double bump(double t, double t0, double t1, double atk, double rel) {
    if (t < t0 || t > t1) return 0.0;
    double a = atk > 0 ? std::min((t - t0) / atk, 1.0) : 1.0;
    double r = rel > 0 ? std::min((t1 - t) / rel, 1.0) : 1.0;
    a = std::sin(a * PI * 0.5);
    r = std::sin(r * PI * 0.5);
    return a * r;
}

void addAt(Buf& dst, const Buf& src, double t0, double gain = 1.0) {
    size_t o = (size_t)std::max(0L, std::lround(t0 * SR));
    if (dst.size() < o + src.size()) dst.resize(o + src.size(), 0.0);
    for (size_t i = 0; i < src.size(); ++i) dst[o + i] += src[i] * gain;
}

// Pitch-swept sine: kicks, thuds, booms.
Buf thump(double dur, double fStart, double fEnd, double pitchRate, double decayRate) {
    Buf b = make(dur);
    Osc o;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double f = fEnd + (fStart - fEnd) * std::exp(-t * pitchRate);
        b[i] = o.sine(f) * std::exp(-t * decayRate);
    }
    return b;
}

enum Filt { F_LP, F_BP, F_HP };

// Filtered noise burst with exponential decay and optional linear attack.
Buf noise(double dur, Filt type, double fc, double q, double decayRate, uint32_t seed,
          double attack = 0.0) {
    Buf b = make(dur);
    Rng r(seed);
    SVF f(fc, q);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double e = std::exp(-t * decayRate);
        if (attack > 0 && t < attack) e *= t / attack;
        f.run(r.bi());
        b[i] = (type == F_LP ? f.lp : type == F_BP ? f.bp : f.hp) * e;
    }
    return b;
}

// Inharmonic decaying partials: clanks, metal hits.
Buf ring(double dur, std::initializer_list<double> freqs, double decayRate) {
    Buf b = make(dur);
    std::vector<double> fr(freqs);
    std::vector<Osc> o;
    for (size_t j = 0; j < fr.size(); ++j) o.emplace_back(0.13 * j);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, y = 0;
        for (size_t j = 0; j < fr.size(); ++j)
            y += o[j].sine(fr[j]) / (1.0 + j * 0.6) * std::exp(-t * decayRate * (1.0 + j * 0.4));
        b[i] = y / fr.size();
    }
    return b;
}

// Two-operator FM bell tone.
Buf bell(double dur, double f, double ratio, double index, double decayRate, double idxDecay) {
    Buf b = make(dur);
    Osc c, m;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double I = index * std::exp(-t * idxDecay);
        double mod = std::sin(TAU * m.adv(f * ratio)) * I;
        c.adv(f);
        double atk = std::min(t / 0.003, 1.0);
        b[i] = std::sin(TAU * c.ph + mod) * std::exp(-t * decayRate) * atk;
    }
    return b;
}

// Short high-passed noise click (switches, gun mechanics).
Buf click(double fc, double decayRate, uint32_t seed, double dur = 0.04) {
    return noise(dur, F_HP, fc, 0.8, decayRate, seed);
}

// Voiced "creature" sound: a pitch contour driving a band-limited sawtooth with
// jitter and subharmonic growl, shaped by moving formant filters.
struct Formant {
    double f, q, g;
};
struct VoiceSpec {
    double dur = 0.5;
    std::function<double(double)> f0;
    std::function<double(double)> amp;
    std::vector<Formant> fa, fb;  // formants at the start and end (morphed)
    double breath = 0.1;          // aspiration noise amount
    double rough = 0.2;           // jitter + subharmonic growl
    uint32_t seed = 1;
};

Buf voice(const VoiceSpec& v) {
    Buf b = make(v.dur);
    Rng r(v.seed);
    SmoothNoise jit(v.seed + 7, 35.0), shimmer(v.seed + 13, 60.0);
    Osc o, sub;
    std::vector<SVF> f(v.fa.size());
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / v.dur;
        double f0 = v.f0(t) * (1.0 + v.rough * 0.05 * jit.next());
        double src = o.saw(f0) * 0.8;
        double growl = 0.5 + 0.5 * std::sin(TAU * sub.adv(f0 * 0.5));
        src *= 1.0 - v.rough * 0.6 * growl;
        src *= 1.0 + v.rough * 0.3 * shimmer.next();
        src += v.breath * r.bi();
        double y = 0;
        for (size_t k = 0; k < f.size(); ++k) {
            const Formant& a = v.fa[k];
            const Formant& c = k < v.fb.size() ? v.fb[k] : v.fa[k];
            f[k].set(lerp(a.f, c.f, u), lerp(a.q, c.q, u));
            f[k].run(src);
            y += f[k].bp * lerp(a.g, c.g, u);
        }
        b[i] = y * v.amp(t);
    }
    return b;
}

// Band-limits to a "radio" voice with mild saturation and static crackle.
void radio(Buf& b, uint32_t seed, double staticAmt) {
    SVF hp(380, 0.7), lp(2600, 0.9);
    Rng r(seed);
    double peak = 1e-9;
    for (double x : b) peak = std::max(peak, std::fabs(x));
    for (size_t i = 0; i < b.size(); ++i) {
        hp.run(b[i] / peak);
        lp.run(hp.hp);
        double y = std::tanh(lp.lp * 2.2);
        if (r.uni() < 0.012) y += r.bi() * staticAmt * 2.0;  // crackle
        y += r.bi() * staticAmt * 0.15;                        // hiss
        b[i] = y;
    }
}

void drive(Buf& b, double amount) {
    double peak = 1e-9;
    for (double x : b) peak = std::max(peak, std::fabs(x));
    double norm = std::tanh(amount);
    for (double& x : b) x = std::tanh(x / peak * amount) / norm;
}

void lowpass(Buf& b, double fc, double q = 0.707) {
    SVF f(fc, q);
    for (double& x : b) {
        f.run(x);
        x = f.lp;
    }
}

// ---------------------------------------------------------------------------
// Weapons

Buf sPistol() {
    Buf b = make(0.40);
    Rng r(101);
    SVF body;
    OnePole hp(1800);
    Osc o;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, n = r.bi();
        body.set(300 + 4200 * std::exp(-t * 14), 0.8);
        body.run(n);
        double crack = hp.hp(n) * std::exp(-t * 140);
        double thud = o.sine(48 + 120 * std::exp(-t * 45)) * std::exp(-t * 24);
        b[i] = body.lp * std::exp(-t * 13) * 1.1 + crack * 0.9 + thud * 0.9;
    }
    drive(b, 2.4);  // punchier: raise RMS, keep the transient
    addAt(b, click(3000, 160, 102), 0.20, 0.10);
    return b;
}

Buf sShotgun() {
    Buf b = make(0.95);
    Rng r(111);
    SVF body;
    OnePole hp(1500);
    Osc o;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, n = r.bi();
        body.set(180 + 3800 * std::exp(-t * 8), 0.7);
        body.run(n);
        double crack = hp.hp(n) * std::exp(-t * 90);
        double boom = o.sine(38 + 90 * std::exp(-t * 28)) * std::exp(-t * 11);
        b[i] = body.lp * std::exp(-t * 7.5) * 1.3 + crack * 0.8 + boom * 1.1;
    }
    drive(b, 2.0);
    return b;  // the pump action is a separate sound (DSSCTPMP) driven by the animation
}

// Scattergun pump action: rack back (slide rasp + clack), then slam forward (rasp + lock).
// The forward stroke lands 10 tics (0.286 s) after the back stroke, matching the weapon states.
Buf sScatterPump() {
    Buf b = make(0.48);
    Buf back = click(1300, 110, 1202, 0.06);
    addAt(back, thump(0.07, 260, 150, 60, 80), 0, 0.7);
    addAt(back, ring(0.09, {1830, 2770, 4110}, 55), 0, 0.30);
    addAt(b, noise(0.08, F_BP, 2600, 2.0, 38, 1201, 0.012), 0.0, 0.45);
    addAt(b, back, 0.045, 1.0);
    Buf fwd = click(2100, 140, 1204, 0.06);
    addAt(fwd, thump(0.08, 380, 210, 60, 70), 0, 0.85);
    addAt(fwd, ring(0.10, {2350, 3420, 5200}, 48), 0, 0.35);
    addAt(b, noise(0.06, F_BP, 3100, 2.0, 45, 1203, 0.008), 0.235, 0.40);
    addAt(b, fwd, 0.286, 1.0);
    return b;
}

Buf sPulse() {
    Buf b = make(0.36);
    Rng r(121);
    Osc a, c, w;
    SVF lp(4200, 0.8);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double f = 260 + 1500 * std::exp(-t * 16);
        double wob = 1.0 + 0.12 * w.sine(55);
        double y = a.square(f * wob, 0.3) * 0.6 + c.saw(f * 1.503) * 0.4;
        y += r.bi() * 0.35 * std::exp(-t * 30);
        lp.run(y);
        b[i] = lp.lp * std::exp(-t * 9.0) * std::min(t / 0.002, 1.0);
    }
    return b;
}

Buf sBaton() {
    Buf b = make(0.26);
    Rng r(131);
    SVF bp;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / 0.26;
        bp.set(pts(u, {{0, 450}, {0.45, 1700}, {1, 600}}), 1.6);
        bp.run(r.bi());
        double e = std::pow(std::sin(std::min(u, 1.0) * PI), 2.0);
        b[i] = bp.bp * e;
    }
    return b;
}

Buf sPunch() {
    Buf b = thump(0.22, 170, 55, 35, 26);
    addAt(b, noise(0.12, F_LP, 1100, 0.8, 45, 141), 0, 0.9);
    addAt(b, noise(0.05, F_BP, 2400, 1.2, 90, 142), 0.003, 0.4);
    return b;
}

// ---------------------------------------------------------------------------
// Trooper: armoured soldier speaking through a helmet radio

Buf sTrooperSight() {
    VoiceSpec v;
    v.dur = 0.72;
    v.f0 = [](double t) { return 112 + 30 * std::sin(PI * std::min(t / 0.30, 1.0)) + (t > 0.33 ? 14 : 0); };
    v.amp = [](double t) { return bump(t, 0.0, 0.29, 0.015, 0.05) + 0.9 * bump(t, 0.34, 0.66, 0.02, 0.12); };
    v.fa = {{640, 6, 1.0}, {1120, 8, 0.7}, {2350, 10, 0.3}};
    v.fb = {{480, 6, 1.0}, {880, 8, 0.6}, {2250, 10, 0.25}};
    v.breath = 0.12;
    v.rough = 0.35;
    v.seed = 201;
    Buf b = voice(v);
    radio(b, 202, 0.05);
    addAt(b, noise(0.05, F_BP, 2200, 1.0, 40, 203), 0.68, 0.4);  // squelch
    return b;
}

Buf sTrooperActive() {
    Buf b = make(0.48);
    Rng r(211);
    SVF bp(1600, 0.9);
    Osc beep;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        bp.run(r.bi());
        double crackle = (r.uni() < 0.03 ? r.bi() : 0.0);
        double stat = (bp.bp * 0.5 + crackle * 0.8) * bump(t, 0.05, 0.44, 0.02, 0.08);
        double bp1 = beep.sine(1760) * (bump(t, 0.0, 0.05, 0.003, 0.01) + bump(t, 0.42, 0.47, 0.003, 0.01));
        b[i] = stat + bp1 * 0.5;
    }
    return b;
}

Buf sTrooperPain() {
    VoiceSpec v;
    v.dur = 0.32;
    v.f0 = [](double t) { return 175 - 70 * (t / 0.32); };
    v.amp = [](double t) { return bump(t, 0.0, 0.32, 0.01, 0.14); };
    v.fa = {{620, 5, 1.0}, {1050, 7, 0.6}, {2400, 9, 0.2}};
    v.fb = {{520, 5, 1.0}, {900, 7, 0.5}, {2300, 9, 0.2}};
    v.breath = 0.2;
    v.rough = 0.45;
    v.seed = 221;
    Buf b = voice(v);
    radio(b, 222, 0.03);
    return b;
}

Buf sTrooperDeath() {
    VoiceSpec v;
    v.dur = 1.05;
    v.f0 = [](double t) { return 60 + 105 * std::exp(-t * 2.2); };
    v.amp = [](double t) { return bump(t, 0.0, 0.95, 0.02, 0.45); };
    v.fa = {{760, 6, 1.0}, {1180, 8, 0.7}, {2450, 10, 0.25}};
    v.fb = {{420, 5, 1.0}, {780, 7, 0.6}, {2200, 9, 0.15}};
    v.breath = 0.18;
    v.rough = 0.6;
    v.seed = 231;
    Buf b = voice(v);
    radio(b, 232, 0.06);
    addAt(b, noise(0.06, F_BP, 2000, 1.0, 50, 233), 0.97, 0.5);  // radio cuts out
    return b;
}

// ---------------------------------------------------------------------------
// Husk: hulking mutant

Buf sHuskSight() {
    VoiceSpec v;
    v.dur = 1.0;
    v.f0 = [](double t) { return 72 + 22 * std::sin(PI * std::min(t / 0.8, 1.0)); };
    v.amp = [](double t) { return bump(t, 0.0, 1.0, 0.08, 0.35); };
    v.fa = {{430, 4, 1.0}, {880, 5, 0.8}, {1750, 6, 0.4}};
    v.fb = {{520, 4, 1.0}, {980, 5, 0.7}, {1900, 6, 0.3}};
    v.breath = 0.5;
    v.rough = 0.95;
    v.seed = 301;
    Buf b = voice(v);
    drive(b, 2.5);
    lowpass(b, 3200);
    return b;
}

Buf sHuskActive() {
    VoiceSpec v;
    v.dur = 0.62;
    v.f0 = [](double t) { return 52 + 6 * std::sin(TAU * 3 * t); };
    v.amp = [](double t) { return bump(t, 0.0, 0.26, 0.04, 0.1) + 0.8 * bump(t, 0.3, 0.62, 0.05, 0.15); };
    v.fa = {{380, 3, 1.0}, {760, 4, 0.7}};
    v.fb = {{340, 3, 1.0}, {700, 4, 0.7}};
    v.breath = 0.9;
    v.rough = 1.0;
    v.seed = 311;
    Buf b = voice(v);
    drive(b, 1.6);
    return b;
}

Buf sHuskPain() {
    VoiceSpec v;
    v.dur = 0.38;
    v.f0 = [](double t) { return 205 - 90 * (t / 0.38); };
    v.amp = [](double t) { return bump(t, 0.0, 0.38, 0.01, 0.18); };
    v.fa = {{680, 5, 1.0}, {1150, 6, 0.6}};
    v.fb = {{560, 5, 1.0}, {950, 6, 0.5}};
    v.breath = 0.35;
    v.rough = 0.7;
    v.seed = 321;
    Buf b = voice(v);
    drive(b, 1.8);
    return b;
}

Buf sHuskDeath() {
    VoiceSpec v;
    v.dur = 1.25;
    v.f0 = [](double t) { return 34 + 80 * std::exp(-t * 1.6); };
    v.amp = [](double t) { return bump(t, 0.0, 1.2, 0.04, 0.6); };
    v.fa = {{560, 4, 1.0}, {1000, 5, 0.7}, {1800, 6, 0.3}};
    v.fb = {{330, 4, 1.0}, {650, 5, 0.6}, {1500, 6, 0.2}};
    v.breath = 0.45;
    v.rough = 1.0;
    v.seed = 331;
    Buf b = voice(v);
    drive(b, 2.2);
    lowpass(b, 2800);
    addAt(b, thump(0.3, 110, 45, 30, 14), 1.0, 0.25);
    return b;
}

Buf sHuskAttack() {
    Buf b = sBaton();
    addAt(b, noise(0.10, F_HP, 2500, 0.8, 35, 341), 0.08, 0.5);
    VoiceSpec v;
    v.dur = 0.25;
    v.f0 = [](double t) { return 95 - 25 * t; };
    v.amp = [](double t) { return bump(t, 0.0, 0.25, 0.02, 0.1); };
    v.fa = {{450, 4, 1.0}, {900, 5, 0.6}};
    v.breath = 0.6;
    v.rough = 0.9;
    v.seed = 342;
    addAt(b, voice(v), 0.0, 0.6);
    return b;
}

// ---------------------------------------------------------------------------
// Drone: floating machine

Buf sDroneSight() {
    Buf b = make(0.56);
    Osc sq, rm;
    SVF lp(3000, 0.8);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        bool hi = std::fmod(t * 14.0, 1.0) < 0.5;
        double f = (hi ? 1320 : 880) * (1.0 + 0.15 * t);
        double y = sq.square(f, 0.4) * (0.75 + 0.25 * rm.sine(63));
        lp.run(y);
        b[i] = lp.lp * bump(t, 0.0, 0.56, 0.01, 0.12);
    }
    return b;
}

Buf sDroneActive() {
    Buf b = make(0.62);
    Osc a, c, trem, ch;
    SVF lp(650, 1.4);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double y = a.saw(98) * 0.6 + c.saw(147.3) * 0.4;
        y *= 0.75 + 0.25 * trem.sine(6.0);
        lp.run(y);
        double chirp = ch.sine(2000 + 1200 * std::sin(TAU * 9 * t)) * bump(t, 0.36, 0.44, 0.005, 0.02) * 0.35;
        b[i] = lp.lp * bump(t, 0.0, 0.62, 0.08, 0.2) + chirp;
    }
    return b;
}

Buf sDronePain() {
    Buf b = make(0.28);
    Rng r(421);
    Osc sq;
    double f = 600;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        if (i % 165 == 0) f = 200 + r.uni() * 1300;  // sample & hold every 15 ms
        double y = sq.square(f, 0.5);
        y = std::round(y * 3.0 * (0.6 + 0.4 * r.uni())) / 3.0;  // bit-crush
        b[i] = y * std::exp(-t * 7.0) * std::min(t / 0.002, 1.0);
    }
    lowpass(b, 3800);
    return b;
}

Buf sDroneDeath() {
    Buf b = make(1.15);
    Rng r(431);
    SVF body;
    Osc sw, zap;
    double zf = 800;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        body.set(150 + 3200 * std::exp(-t * 4.5), 0.8);
        body.run(r.bi());
        double boom = body.lp * std::exp(-t * 3.2);
        double fall = sw.saw(45 + 1150 * std::exp(-t * 3.0)) * std::exp(-t * 2.6) * 0.4;
        if (i % 220 == 0) zf = 300 + r.uni() * 2000;
        double z = zap.square(zf) * (r.uni() < 0.35 ? 1.0 : 0.0) * std::exp(-t * 4.0) * 0.25;
        double crackle = (r.uni() < 0.02 ? r.bi() : 0.0) * std::exp(-t * 2.0);
        b[i] = boom * 1.2 + fall + z + crackle * 0.6;
    }
    lowpass(b, 4500);
    return b;
}

Buf sDroneAttack() {
    Buf b = make(0.42);
    Rng r(441);
    Osc s, z;
    SVF lp(4000, 0.8);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double y;
        if (t < 0.12) {
            y = s.sine(250 + 1150 * (t / 0.12)) * (t / 0.12) * 0.7;
        } else {
            double u = t - 0.12;
            y = z.saw(1400 * std::exp(-u * 9.0) + 160) * std::exp(-u * 8.0);
            y += r.bi() * 0.3 * std::exp(-u * 20.0);
        }
        lp.run(y);
        b[i] = lp.lp;
    }
    return b;
}

// ---------------------------------------------------------------------------
// Warden: large boss

Buf wardenRoar(double dur, double fA, double fB, double decay, uint32_t seed) {
    VoiceSpec v;
    v.dur = dur;
    v.f0 = [=](double t) { return fB + (fA - fB) * std::exp(-t * decay) + 6 * std::sin(TAU * 4 * t); };
    v.amp = [=](double t) { return bump(t, 0.0, dur, 0.1, dur * 0.45); };
    v.fa = {{380, 4, 1.0}, {800, 5, 0.8}, {1600, 5, 0.4}};
    v.fb = {{320, 4, 1.0}, {700, 5, 0.7}, {1450, 5, 0.3}};
    v.breath = 0.4;
    v.rough = 1.0;
    v.seed = seed;
    Buf a = voice(v);
    v.f0 = [=](double t) { return (fB + (fA - fB) * std::exp(-t * decay)) * 1.055; };
    v.seed = seed + 1;
    Buf b2 = voice(v);
    addAt(a, b2, 0.0, 0.8);
    Buf sub = make(dur);
    Osc o;
    for (size_t i = 0; i < sub.size(); ++i) sub[i] = o.sine(38) * bump(i / SR, 0.0, dur, 0.15, dur * 0.5);
    drive(a, 3.0);
    addAt(a, sub, 0.0, 0.5);
    lowpass(a, 3000);
    return a;
}

Buf sWardenSight() { return wardenRoar(1.5, 70, 52, 1.0, 501); }
Buf sWardenPain() { return wardenRoar(0.6, 130, 75, 4.0, 511); }

Buf sWardenDeath() {
    Buf b = wardenRoar(2.2, 95, 24, 1.1, 521);
    addAt(b, noise(1.4, F_LP, 220, 0.7, 1.8, 522, 0.2), 0.7, 0.7);
    addAt(b, thump(0.8, 90, 30, 10, 4.5), 1.6, 0.6);
    return b;
}

Buf sWardenActive() {
    Buf b = make(0.9);
    Rng r(531);
    SVF lp(380, 1.2);
    Osc g;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        lp.run(r.bi());
        double e = bump(t, 0.0, 0.42, 0.12, 0.2) + 0.85 * bump(t, 0.46, 0.9, 0.15, 0.25);
        b[i] = (lp.lp * 1.4 + g.saw(41 + 3 * std::sin(TAU * 2 * t)) * 0.25) * e;
    }
    return b;
}

Buf sWardenAttack() {
    Buf b = make(0.6);
    Rng r(541);
    SVF lp;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / 0.6;
        lp.set(pts(u, {{0, 300}, {0.25, 2600}, {1, 500}}), 0.9);
        lp.run(r.bi());
        double crackle = (r.uni() < 0.04 ? r.bi() * 0.7 : 0.0);
        b[i] = (lp.lp + crackle) * bump(t, 0.0, 0.6, 0.06, 0.35);
    }
    addAt(b, thump(0.25, 140, 50, 30, 14), 0.0, 0.7);
    return b;
}

// ---------------------------------------------------------------------------
// Impacts

Buf sPlasma() {
    Buf b = make(0.45);
    Rng r(601);
    OnePole hp(1200);
    Osc s, am;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double burst = hp.hp(r.bi()) * std::exp(-t * 22.0);
        double fall = s.sine(80 + 900 * std::exp(-t * 14.0)) * std::exp(-t * 9.0) * 0.7;
        double sizzle = r.bi() * (0.5 + 0.5 * am.sine(47)) * std::exp(-t * 7.0) * 0.25;
        b[i] = burst + fall + sizzle;
    }
    lowpass(b, 4600);
    return b;
}

Buf explosion(double dur, uint32_t seed, double size) {
    Buf b = make(dur);
    Rng r(seed);
    SVF body;
    OnePole brown(120), crackHp(2000);
    Osc boom;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, n = r.bi();
        body.set(130 + 3400 * std::exp(-t * 4.0 / size), 0.7);
        body.run(n);
        double e = std::exp(-t * 2.8 / size) * std::min(t / 0.004, 1.0);
        double crack = crackHp.hp(n) * std::exp(-t * 60.0);
        double low = boom.sine(30 + 45 * std::exp(-t * 6.0)) * std::exp(-t * 3.0 / size);
        double rumble = brown.lp(n) * 3.0 * std::exp(-t * 1.8 / size);
        double debris = (r.uni() < 0.01 ? r.bi() : 0.0) * std::exp(-t * 3.0);
        b[i] = body.lp * e * 1.3 + crack * 0.6 + low * 0.9 + rumble * 0.6 + debris * 0.4;
    }
    drive(b, 1.5);
    return b;
}

Buf sExplode() { return explosion(1.35, 611, 1.0); }

Buf squelch(double dur, int bursts, uint32_t seed) {
    Buf b = make(dur);
    Rng r(seed);
    for (int k = 0; k < bursts; ++k) {
        double t0 = k * dur * 0.13 + r.uni() * dur * 0.06;
        double fc = 380 + r.uni() * 600;
        Buf s = noise(0.14, F_BP, fc, 2.2, 28 + r.uni() * 20, seed + 10 + k);
        addAt(s, thump(0.12, 150 + r.uni() * 60, 55, 25, 30), 0.0, 0.5);
        addAt(b, s, t0, 1.0 - k * 0.12);
    }
    b.resize(make(dur).size());
    return b;
}

Buf sGib() { return squelch(0.58, 5, 621); }
Buf sSlop() { return squelch(0.45, 3, 631); }

// ---------------------------------------------------------------------------
// Shared helpers for the second wave of creatures

// Ring-modulated, band-limited voice: a sealed armour vocoder.
void armourVox(Buf& b, double carrier, double mix) {
    Osc c;
    SVF hp(220, 0.7), lp(1900, 1.1);
    double peak = 1e-9;
    for (double x : b) peak = std::max(peak, std::fabs(x));
    for (double& x : b) {
        double y = x / peak;
        y *= (1.0 - mix) + mix * c.sine(carrier);
        hp.run(y);
        lp.run(hp.hp);
        x = std::tanh(lp.lp * 2.6);
    }
}

// Servo whine sweeping f0 -> f1 with a slight warble.
Buf servo(double dur, double f0, double f1, double atk, double rel, uint32_t seed) {
    Buf b = make(dur);
    Osc o, o2;
    SmoothNoise wob(seed, 20);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / dur;
        double f = lerp(f0, f1, u) * (1.0 + 0.01 * wob.next());
        b[i] = (o.sine(f) * 0.7 + o2.tri(f * 2.0) * 0.3) * bump(t, 0.0, dur, atk, rel);
    }
    return b;
}

// Wing buzz: band-passed sawtooth with wing-beat flutter and a rising formant.
Buf buzz(double dur, double f0, double f1, double beat, double atk, double rel, uint32_t seed) {
    Buf b = make(dur);
    Osc o, o2, w;
    SVF bp(900, 1.3);
    SmoothNoise jit(seed, 30);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / dur;
        double f = lerp(f0, f1, u) * (1.0 + 0.02 * jit.next());
        double y = o.saw(f) * 0.7 + o2.square(f * 1.01, 0.3) * 0.3;
        y *= 0.55 + 0.45 * std::fabs(w.sine(beat));
        bp.set(900 + 1600 * u, 1.3);
        bp.run(y);
        b[i] = (bp.bp * 0.8 + y * 0.25) * bump(t, 0.0, dur, atk, rel);
    }
    return b;
}

// Random rising sine blips: bubbles in liquid.
Buf bubbles(double dur, int count, double fLo, double fHi, uint32_t seed) {
    Buf b = make(dur);
    Rng r(seed);
    for (int k = 0; k < count; ++k) {
        double t0 = r.uni() * dur * 0.85, f = fLo + r.uni() * (fHi - fLo), d = 0.03 + r.uni() * 0.05;
        Buf s = make(d);
        Osc o;
        for (size_t i = 0; i < s.size(); ++i) {
            double t = i / SR;
            s[i] = o.sine(f * (1.0 + 1.8 * t / d)) * std::exp(-t * 40.0) * std::min(t / 0.002, 1.0);
        }
        addAt(b, s, t0, 0.5 + 0.5 * r.uni());
    }
    b.resize(make(dur).size());
    return b;
}

// Wet, irregular amplitude modulation.
void gurgle(Buf& b, double rate, double depth, uint32_t seed) {
    SmoothNoise n(seed, rate);
    for (double& x : b) x *= 1.0 - depth * (0.5 + 0.5 * n.next());
}

// ---------------------------------------------------------------------------
// Gunner: heavily armoured soldier with a rotary arm-cannon

Buf sGunnerSight() {
    VoiceSpec v;
    v.dur = 0.85;
    v.f0 = [](double t) { return 92 + 18 * std::sin(PI * std::min(t / 0.7, 1.0)); };
    v.amp = [](double t) { return bump(t, 0.0, 0.8, 0.03, 0.25); };
    v.fa = {{520, 5, 1.0}, {900, 6, 0.7}, {2100, 8, 0.25}};
    v.fb = {{430, 5, 1.0}, {760, 6, 0.6}, {1900, 8, 0.2}};
    v.breath = 0.3;
    v.rough = 0.7;
    v.seed = 1101;
    Buf b = voice(v);
    armourVox(b, 61, 0.55);
    addAt(b, servo(0.55, 700, 1500, 0.05, 0.2, 1102), 0.25, 0.22);
    return b;
}

Buf sGunnerActive() {
    Buf b = make(0.75);
    Rng r(1111);
    SVF bp(900, 1.2);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        bp.set(t < 0.35 ? 700 + 600 * t : 1100 - 500 * (t - 0.35), 1.2);
        bp.run(r.bi());
        b[i] = bp.bp * (bump(t, 0.0, 0.32, 0.12, 0.12) * 0.8 + bump(t, 0.38, 0.75, 0.05, 0.25));  // respirator
    }
    addAt(b, servo(0.18, 900, 1300, 0.02, 0.06, 1112), 0.05, 0.3);
    addAt(b, servo(0.18, 1300, 900, 0.02, 0.06, 1113), 0.45, 0.3);
    return b;
}

Buf sGunnerPain() {
    VoiceSpec v;
    v.dur = 0.34;
    v.f0 = [](double t) { return 150 - 55 * (t / 0.34); };
    v.amp = [](double t) { return bump(t, 0.0, 0.34, 0.01, 0.15); };
    v.fa = {{560, 5, 1.0}, {980, 6, 0.6}};
    v.fb = {{470, 5, 1.0}, {820, 6, 0.5}};
    v.breath = 0.25;
    v.rough = 0.6;
    v.seed = 1121;
    Buf b = voice(v);
    armourVox(b, 61, 0.5);
    addAt(b, ring(0.3, {612, 1453, 2210}, 14.0), 0.0, 0.6);  // armour knock
    return b;
}

Buf sGunnerDeath() {
    VoiceSpec v;
    v.dur = 1.0;
    v.f0 = [](double t) { return 45 + 85 * std::exp(-t * 2.0); };
    v.amp = [](double t) { return bump(t, 0.0, 0.95, 0.02, 0.45); };
    v.fa = {{600, 5, 1.0}, {1000, 6, 0.7}, {2000, 8, 0.2}};
    v.fb = {{360, 5, 1.0}, {650, 6, 0.5}, {1700, 8, 0.1}};
    v.breath = 0.3;
    v.rough = 0.8;
    v.seed = 1131;
    Buf b = voice(v);
    armourVox(b, 61, 0.55);
    addAt(b, servo(1.0, 1500, 180, 0.01, 0.4, 1132), 0.05, 0.25);  // power-down
    Buf fall = thump(0.45, 120, 38, 22, 9);
    addAt(fall, ring(0.6, {311, 743, 1189, 1777}, 7.0), 0.0, 0.6);
    addAt(fall, noise(0.15, F_LP, 900, 0.8, 30, 1133), 0.0, 0.6);
    addAt(b, fall, 0.95, 0.8);
    return b;
}

// Short and percussive: fired every ~4 tics in bursts.
Buf sGunnerFire() {
    Buf b = make(0.22);
    Rng r(1141);
    SVF body;
    OnePole hp(2200);
    Osc o;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, n = r.bi();
        body.set(220 + 2600 * std::exp(-t * 30), 0.8);
        body.run(n);
        double crack = hp.hp(n) * std::exp(-t * 180);
        double boom = o.sine(42 + 140 * std::exp(-t * 60)) * std::exp(-t * 28);
        b[i] = body.lp * std::exp(-t * 26) * 1.2 + crack * 0.7 + boom * 1.1;
    }
    drive(b, 2.8);
    addAt(b, ring(0.08, {2140, 3310}, 45.0), 0.01, 0.12);  // barrel-spin tick
    b.resize(make(0.22).size());
    return b;
}

// ---------------------------------------------------------------------------
// Charger: large bony quadruped beast

Buf sChargerSight() {
    VoiceSpec v;
    v.dur = 1.15;
    v.f0 = [](double t) { return t < 0.55 ? 56 + 38 * (t / 0.55) : 94 - 40 * ((t - 0.55) / 0.6); };
    v.amp = [](double t) { return bump(t, 0.05, 1.15, 0.12, 0.4); };
    v.fa = {{320, 7, 1.0}, {1300, 6, 0.5}, {2500, 7, 0.15}};
    v.fb = {{480, 5, 1.0}, {1050, 6, 0.6}, {2300, 7, 0.15}};
    v.breath = 0.6;
    v.rough = 0.85;
    v.seed = 1201;
    Buf b = voice(v);
    drive(b, 2.0);
    lowpass(b, 2600);
    addAt(b, noise(0.12, F_BP, 700, 1.4, 22, 1202, 0.02), 0.0, 0.5);  // intake snort
    return b;
}

Buf sChargerActive() {
    Buf b = make(0.5);
    Rng r(1211);
    SVF bp(750, 1.8);
    Osc flut;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        bp.run(r.bi());
        double e = bump(t, 0.0, 0.16, 0.01, 0.1) + 0.8 * bump(t, 0.22, 0.46, 0.01, 0.15);
        b[i] = bp.bp * e * (0.6 + 0.4 * flut.sine(32));  // nostril flutter
    }
    return b;
}

Buf sChargerPain() {
    VoiceSpec v;
    v.dur = 0.36;
    v.f0 = [](double t) { return 165 - 70 * (t / 0.36); };
    v.amp = [](double t) { return bump(t, 0.0, 0.36, 0.01, 0.16); };
    v.fa = {{650, 5, 1.0}, {1250, 6, 0.5}};
    v.fb = {{520, 5, 1.0}, {1000, 6, 0.5}};
    v.breath = 0.45;
    v.rough = 0.8;
    v.seed = 1221;
    Buf b = voice(v);
    drive(b, 1.7);
    return b;
}

Buf sChargerDeath() {
    VoiceSpec v;
    v.dur = 1.3;
    v.f0 = [](double t) { return 30 + 62 * std::exp(-t * 1.4); };
    v.amp = [](double t) { return bump(t, 0.0, 1.25, 0.05, 0.6); };
    v.fa = {{450, 5, 1.0}, {950, 6, 0.7}, {2000, 7, 0.2}};
    v.fb = {{300, 5, 1.0}, {620, 6, 0.5}, {1500, 7, 0.1}};
    v.breath = 0.55;
    v.rough = 1.0;
    v.seed = 1231;
    Buf b = voice(v);
    drive(b, 2.0);
    lowpass(b, 2400);
    Buf fall = thump(0.5, 95, 30, 16, 7);
    addAt(fall, noise(0.25, F_LP, 500, 0.8, 14, 1232), 0.0, 0.8);
    addAt(b, fall, 1.0, 0.9);
    return b;
}

Buf sChargerRam() {
    VoiceSpec v;
    v.dur = 0.8;
    v.f0 = [](double t) { return 70 + 45 * std::min(t / 0.35, 1.0) + 8 * std::sin(TAU * 7 * t); };
    v.amp = [](double t) { return bump(t, 0.0, 0.8, 0.05, 0.3); };
    v.fa = {{420, 4, 1.0}, {850, 5, 0.8}, {1700, 6, 0.4}};
    v.fb = {{560, 4, 1.0}, {1100, 5, 0.8}, {2000, 6, 0.35}};
    v.breath = 0.5;
    v.rough = 1.0;
    v.seed = 1241;
    Buf b = voice(v);
    drive(b, 3.2);
    lowpass(b, 3000);
    for (int k = 0; k < 2; ++k) addAt(b, noise(0.09, F_LP, 400, 0.9, 35, 1242 + k), 0.05 + k * 0.18, 0.6);  // hooves
    return b;
}

Buf sChargerHit() {
    Buf b = thump(0.4, 125, 34, 26, 10);
    addAt(b, noise(0.18, F_LP, 650, 0.8, 26, 1251), 0.0, 1.0);
    addAt(b, noise(0.05, F_BP, 2100, 1.3, 70, 1252), 0.004, 0.45);  // bone crack
    drive(b, 1.6);
    return b;
}

// ---------------------------------------------------------------------------
// Leaper: skinny, agile creature

Buf sLeaperSight() {
    VoiceSpec v;
    v.dur = 0.6;
    v.f0 = [](double t) { return t < 0.25 ? 620 + 480 * (t / 0.25) : 1100 - 350 * ((t - 0.25) / 0.35); };
    v.amp = [](double t) { return bump(t, 0.0, 0.6, 0.01, 0.2); };
    v.fa = {{1500, 6, 1.0}, {3000, 8, 0.6}};
    v.fb = {{1800, 6, 1.0}, {3300, 8, 0.5}};
    v.breath = 0.35;
    v.rough = 0.5;
    v.seed = 1301;
    Buf b = voice(v);
    addAt(b, noise(0.5, F_HP, 3500, 0.7, 6, 1302, 0.03), 0.0, 0.25);  // hiss
    return b;
}

Buf sLeaperActive() {
    Buf b = make(0.45);
    Rng r(1311);
    double t0 = 0.0;
    uint32_t k = 0;
    while (t0 < 0.4) {
        addAt(b, noise(0.012, F_BP, 2600 + r.uni() * 1400, 3.0, 300, 1312 + k++), t0, 0.7 + 0.3 * r.uni());
        t0 += 0.018 + r.uni() * 0.03;
    }
    b.resize(make(0.45).size());
    drive(b, 1.8);
    return b;
}

Buf sLeaperPain() {
    VoiceSpec v;
    v.dur = 0.24;
    v.f0 = [](double t) { return 900 - 400 * (t / 0.24); };
    v.amp = [](double t) { return bump(t, 0.0, 0.24, 0.005, 0.1); };
    v.fa = {{1300, 6, 1.0}, {2700, 8, 0.5}};
    v.breath = 0.3;
    v.rough = 0.4;
    v.seed = 1321;
    return voice(v);
}

Buf sLeaperDeath() {
    VoiceSpec v;
    v.dur = 0.9;
    v.f0 = [](double t) { return 250 + 750 * std::exp(-t * 3.2); };
    v.amp = [](double t) { return bump(t, 0.0, 0.85, 0.01, 0.4) * (0.65 + 0.35 * std::sin(TAU * 24 * t)); };
    v.fa = {{1400, 6, 1.0}, {2900, 8, 0.5}};
    v.fb = {{700, 5, 1.0}, {1800, 7, 0.4}};
    v.breath = 0.4;
    v.rough = 0.6;
    v.seed = 1331;
    Buf b = voice(v);
    addAt(b, noise(0.7, F_HP, 2800, 0.7, 5, 1332, 0.05), 0.1, 0.2);
    return b;
}

Buf sLeaperJump() {
    Buf b = make(0.34);
    Rng r(1341);
    SVF bp;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / 0.34;
        bp.set(600 + 2800 * u, 1.4);
        bp.run(r.bi());
        b[i] = bp.bp * bump(t, 0.0, 0.34, 0.03, 0.18);  // whoosh
    }
    VoiceSpec v;
    v.dur = 0.18;
    v.f0 = [](double t) { return 700 - 200 * (t / 0.18); };
    v.amp = [](double t) { return bump(t, 0.0, 0.18, 0.005, 0.08); };
    v.fa = {{1700, 5, 1.0}, {3200, 7, 0.4}};
    v.breath = 0.7;
    v.rough = 0.3;
    v.seed = 1342;
    addAt(b, voice(v), 0.0, 0.6);
    return b;
}

// ---------------------------------------------------------------------------
// Swarmer: small flying bio-mechanical stinger

Buf sSwarmerSight() { return buzz(0.6, 170, 330, 45, 0.15, 0.12, 1401); }
Buf sSwarmerActive() { return buzz(0.32, 240, 205, 40, 0.04, 0.12, 1411); }

Buf sSwarmerDeath() {
    Buf b = thump(0.12, 650, 150, 40, 30);
    addAt(b, noise(0.05, F_HP, 1500, 0.8, 60, 1421), 0.0, 0.8);  // pop
    Rng r(1422);
    Buf cr = make(0.5);
    for (size_t i = 0; i < cr.size(); ++i) cr[i] = (r.uni() < 0.03 ? r.bi() : 0.0) * std::exp(-(i / SR) * 5.0);
    addAt(b, cr, 0.02, 0.7);                                       // crackle
    addAt(b, buzz(0.25, 260, 60, 30, 0.002, 0.15, 1423), 0.0, 0.35);  // wings fail
    return b;
}

Buf sSwarmerBite() {
    Buf b = noise(0.1, F_BP, 3800, 1.5, 45, 1431);
    Buf z = make(0.12);
    Osc o;
    for (size_t i = 0; i < z.size(); ++i) {
        double t = i / SR;
        z[i] = o.sine(3200 * std::exp(-t * 14) + 700) * std::exp(-t * 22);
    }
    addAt(b, z, 0.0, 0.7);
    return b;
}

// ---------------------------------------------------------------------------
// Spitter: bloated acid creature

Buf sSpitterSight() {
    VoiceSpec v;
    v.dur = 0.85;
    v.f0 = [](double t) { return 88 + 25 * std::sin(PI * std::min(t / 0.6, 1.0)); };
    v.amp = [](double t) { return bump(t, 0.0, 0.85, 0.04, 0.3); };
    v.fa = {{350, 6, 1.0}, {800, 7, 0.6}, {2200, 8, 0.15}};
    v.fb = {{420, 6, 1.0}, {900, 7, 0.6}};
    v.breath = 0.35;
    v.rough = 0.75;
    v.seed = 1501;
    Buf b = voice(v);
    gurgle(b, 22, 0.7, 1502);
    drive(b, 1.6);
    addAt(b, bubbles(0.8, 7, 300, 700, 1503), 0.05, 0.35);
    return b;
}

Buf sSpitterActive() {
    Buf b = bubbles(0.6, 12, 220, 900, 1511);
    addAt(b, noise(0.5, F_LP, 500, 1.0, 4, 1512, 0.1), 0.0, 0.25);
    return b;
}

Buf sSpitterPain() {
    VoiceSpec v;
    v.dur = 0.3;
    v.f0 = [](double t) { return 150 - 60 * (t / 0.3); };
    v.amp = [](double t) { return bump(t, 0.0, 0.3, 0.01, 0.12); };
    v.fa = {{420, 6, 1.0}, {950, 7, 0.5}};
    v.breath = 0.4;
    v.rough = 0.7;
    v.seed = 1521;
    Buf b = voice(v);
    gurgle(b, 30, 0.6, 1522);
    return b;
}

Buf sSpitterDeath() {
    Buf b = make(1.05);
    Buf pop = thump(0.3, 180, 45, 30, 12);
    addAt(pop, noise(0.25, F_BP, 650, 1.6, 14, 1531), 0.0, 1.0);
    addAt(b, pop, 0.0, 1.0);  // the sac bursts
    VoiceSpec v;
    v.dur = 0.8;
    v.f0 = [](double t) { return 40 + 70 * std::exp(-t * 2.5); };
    v.amp = [](double t) { return bump(t, 0.0, 0.8, 0.02, 0.4); };
    v.fa = {{380, 6, 1.0}, {850, 7, 0.5}};
    v.fb = {{260, 6, 1.0}, {600, 7, 0.4}};
    v.breath = 0.5;
    v.rough = 0.9;
    v.seed = 1532;
    Buf g = voice(v);
    gurgle(g, 18, 0.8, 1533);
    addAt(b, g, 0.08, 0.6);
    addAt(b, bubbles(0.9, 14, 200, 800, 1534), 0.1, 0.4);
    Rng r(1535);
    for (int k = 0; k < 5; ++k)
        addAt(b, noise(0.08, F_BP, 900 + r.uni() * 1400, 2.0, 40, 1536 + k), 0.2 + k * 0.12, 0.35);  // splatter
    b.resize(make(1.05).size());
    return b;
}

Buf sSpitterAttack() {
    Buf b = make(0.3);
    Rng r(1541);
    SVF bp;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / 0.3;
        bp.set(2600 * std::exp(-u * 3.0) + 500, 2.0);
        bp.run(r.bi());
        b[i] = bp.bp * bump(t, 0.0, 0.3, 0.004, 0.18);
    }
    addAt(b, thump(0.08, 300, 120, 50, 40), 0.0, 0.5);  // lip pop
    addAt(b, bubbles(0.2, 3, 500, 900, 1542), 0.05, 0.3);
    return b;
}

Buf sAcid() {
    Buf b = noise(0.12, F_BP, 1200, 1.2, 35, 1551);  // splash
    Buf s = make(0.7);
    Rng r(1552);
    OnePole hp(3000);
    for (size_t i = 0; i < s.size(); ++i) {
        double t = i / SR;
        double n = hp.hp(r.bi());
        double cr = r.uni() < 0.05 ? r.bi() : 0.0;
        s[i] = (n * 0.5 + cr * 0.6) * bump(t, 0.01, 0.7, 0.03, 0.4);  // sizzle
    }
    addAt(b, s, 0.02, 0.8);
    return b;
}

// ---------------------------------------------------------------------------
// Mortar: mechanical tripod launcher

Buf sMortarSight() {
    Buf b = make(0.95);
    Osc o;
    SVF lp(2200, 0.9);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double f = std::fmod(t, 0.36) < 0.18 ? 460 : 345;  // two-tone klaxon
        lp.run(o.square(f, 0.45));
        b[i] = lp.lp * bump(t, 0.0, 0.72, 0.01, 0.08);
    }
    addAt(b, servo(0.5, 300, 900, 0.05, 0.15, 1602), 0.45, 0.4);
    return b;
}

Buf sMortarActive() {
    Buf b = noise(0.12, F_HP, 2500, 0.7, 22, 1611);  // hydraulic hiss
    Buf thunk = thump(0.3, 150, 55, 35, 15);
    addAt(thunk, ring(0.3, {233, 571, 977}, 12.0), 0.0, 0.5);
    addAt(b, thunk, 0.08, 1.0);
    return b;
}

Buf sMortarPain() {
    Buf b = ring(0.35, {397, 1031, 1663, 2489}, 10.0);
    addAt(b, click(1800, 90, 1621, 0.05), 0.0, 0.5);
    addAt(b, thump(0.12, 200, 90, 40, 30), 0.0, 0.5);
    drive(b, 2.2);
    return b;
}

Buf sMortarDeath() {
    Buf b = explosion(1.1, 1631, 0.85);
    addAt(b, servo(0.9, 900, 120, 0.01, 0.4, 1632), 0.0, 0.15);
    Rng r(1633);
    for (int k = 0; k < 6; ++k) {
        double f = 250 + r.uni() * 500;
        addAt(b, ring(0.3, {f, f * 2.37, f * 3.91}, 12.0), 0.25 + k * 0.17 + r.uni() * 0.05, 0.35);  // scrap
    }
    return b;
}

Buf sMortarFire() {
    Buf b = make(0.5);
    Rng r(1641);
    SVF tube(180, 9.0);
    Osc o;
    OnePole puffHp(800);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, n = r.bi();
        tube.run(n * std::exp(-t * 20));
        double thoomp = o.sine(70 + 160 * std::exp(-t * 18)) * std::exp(-t * 9);
        double puff = puffHp.hp(n) * std::exp(-t * 25);
        b[i] = tube.bp * 2.5 + thoomp + puff * 0.35;
    }
    lowpass(b, 2500);
    addAt(b, click(1200, 100, 1642, 0.04), 0.0, 0.3);
    return b;
}

// ---------------------------------------------------------------------------
// Map mechanics

// Motor rumble: low saw + low-passed noise with a slight pitch drift.
Buf rumble(double dur, double f0, double f1, double atk, double rel, uint32_t seed) {
    Buf b = make(dur);
    Rng r(seed);
    SVF lp(260, 0.9), slp(500, 1.1);
    Osc s;
    SmoothNoise wob(seed + 3, 18);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / dur;
        lp.run(r.bi());
        slp.run(s.saw(lerp(f0, f1, u) * (1.0 + 0.03 * wob.next())));
        b[i] = (lp.lp * 1.6 + slp.lp * 0.7) * bump(t, 0.0, dur, atk, rel);
    }
    return b;
}

Buf clank(uint32_t seed, double weight) {
    Buf b = thump(0.4, 120 * weight, 45 * weight, 40, 13);
    addAt(b, ring(0.5, {523, 1187, 1873, 2640}, 9.0), 0.0, 0.55);
    addAt(b, noise(0.08, F_BP, 1500, 0.9, 50, seed), 0.0, 0.6);
    return b;
}

Buf sDoorOpen() {
    Buf b = rumble(1.0, 44, 56, 0.12, 0.2, 701);
    addAt(b, noise(0.5, F_HP, 1800, 0.7, 7.0, 702), 0.0, 0.45);  // pneumatic hiss
    addAt(b, click(1500, 80, 703, 0.06), 0.0, 0.4);
    return b;
}

Buf sDoorClose() {
    Buf b = rumble(0.85, 56, 44, 0.06, 0.1, 711);
    addAt(b, clank(712, 1.0), 0.78, 1.1);
    return b;
}

Buf sFastDoorOpen() {
    Buf b = rumble(0.55, 50, 70, 0.04, 0.15, 721);
    addAt(b, noise(0.35, F_HP, 2200, 0.7, 10.0, 722), 0.0, 0.55);
    return b;
}

Buf sFastDoorClose() {
    Buf b = rumble(0.34, 70, 50, 0.03, 0.05, 731);
    addAt(b, clank(732, 1.15), 0.30, 1.2);
    return b;
}

Buf sPlatStart() {
    Buf b = clank(741, 0.9);
    Buf m = make(0.55);
    Osc s;
    SVF lp(700, 1.3);
    for (size_t i = 0; i < m.size(); ++i) {
        double t = i / SR;
        lp.run(s.saw(70 + 30 * std::min(t / 0.3, 1.0)));
        m[i] = lp.lp * bump(t, 0.03, 0.55, 0.15, 0.2);
    }
    addAt(b, m, 0.0, 0.6);
    return b;
}

Buf sPlatStop() {
    Buf b = clank(751, 0.85);
    Buf m = make(0.45);
    Osc s;
    SVF lp(700, 1.3);
    for (size_t i = 0; i < m.size(); ++i) {
        double t = i / SR;
        lp.run(s.saw(100 - 45 * (t / 0.45)));
        m[i] = lp.lp * bump(t, 0.0, 0.45, 0.005, 0.35);
    }
    addAt(b, m, 0.0, 0.5);
    return b;
}

// Repeated by the engine every 8 tics while a plane moves: steady, soft edges.
Buf sStoneMove() {
    Buf b = make(0.25);
    Rng r(761);
    SVF lp(320, 0.9);
    Osc s;
    SmoothNoise grind(762, 40);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        lp.run(r.bi());
        double y = lp.lp * 1.5 * (0.7 + 0.3 * grind.next()) + s.saw(58) * 0.15;
        b[i] = y * bump(t, 0.0, 0.25, 0.015, 0.03);
    }
    return b;
}

Buf sSwitch() {
    Buf b = make(0.18);
    Buf c1 = click(2500, 200, 771, 0.03);
    addAt(c1, bell(0.04, 2200, 1.4, 0.8, 70, 40), 0.0, 0.5);
    Buf c2 = click(1300, 140, 772, 0.05);
    addAt(c2, thump(0.05, 600, 300, 50, 60), 0.0, 0.4);
    addAt(b, c1, 0.0, 1.0);
    addAt(b, c2, 0.055, 0.9);
    return b;
}

Buf sSwitchExit() {
    Buf b = sSwitch();
    Buf beep = make(0.42);
    Osc o;
    SVF lp(2500, 0.7);
    for (size_t i = 0; i < beep.size(); ++i) {
        double t = i / SR;
        double f = t < 0.13 ? 660 : 990;
        double e = t < 0.13 ? bump(t, 0.0, 0.13, 0.004, 0.02) : bump(t, 0.14, 0.42, 0.004, 0.15);
        lp.run(o.square(f, 0.5));
        beep[i] = lp.lp * e;
    }
    addAt(b, beep, 0.12, 0.55);
    return b;
}

Buf sItemUp() {
    Buf b = bell(0.08, 1046.5, 2.0, 0.6, 30, 30);
    addAt(b, bell(0.16, 1568.0, 2.0, 0.7, 22, 25), 0.055, 1.0);
    return b;
}

Buf sWeaponUp() {
    Buf b = make(0.6);
    Buf c = click(2600, 130, 781, 0.04);
    addAt(c, thump(0.04, 900, 400, 60, 80), 0.0, 0.3);
    addAt(b, c, 0.0, 0.8);
    addAt(b, c, 0.085, 0.9);
    addAt(b, bell(0.45, 880, 3.0, 1.2, 6.5, 8), 0.16, 0.55);
    addAt(b, bell(0.45, 1318.5, 3.0, 1.0, 6.5, 8), 0.16, 0.45);
    return b;
}

Buf sGetPow() {
    Buf b = make(0.95);
    const double notes[] = {523.25, 659.25, 783.99, 1046.5, 1318.5};
    for (int k = 0; k < 5; ++k) addAt(b, bell(0.5, notes[k], 2.0, 1.4, 6.0, 7.0), k * 0.08, 0.6);
    Buf sh = make(0.9);
    Rng r(791);
    OnePole hp(3500);
    for (size_t i = 0; i < sh.size(); ++i) sh[i] = hp.hp(r.bi()) * bump(i / SR, 0.0, 0.9, 0.2, 0.5);
    addAt(b, sh, 0.0, 0.12);
    return b;
}

Buf sNoWay() {
    VoiceSpec v;
    v.dur = 0.26;
    v.f0 = [](double t) { return 125 - 30 * (t / 0.26); };
    v.amp = [](double t) { return bump(t, 0.0, 0.26, 0.015, 0.1); };
    v.fa = {{280, 5, 1.0}, {2100, 6, 0.15}};  // nasal "mm"
    v.fb = {{260, 5, 1.0}, {1900, 6, 0.1}};
    v.breath = 0.25;
    v.rough = 0.3;
    v.seed = 801;
    return voice(v);
}

Buf sOof() {
    Buf b = thump(0.2, 95, 40, 30, 22);
    addAt(b, noise(0.1, F_LP, 600, 0.8, 40, 811), 0.0, 0.6);
    VoiceSpec v;
    v.dur = 0.22;
    v.f0 = [](double t) { return 150 - 50 * (t / 0.22); };
    v.amp = [](double t) { return bump(t, 0.0, 0.22, 0.01, 0.1); };
    v.fa = {{560, 5, 1.0}, {950, 6, 0.5}};
    v.breath = 0.3;
    v.rough = 0.3;
    v.seed = 812;
    addAt(b, voice(v), 0.02, 0.7);
    return b;
}

Buf sPlayerPain() {
    VoiceSpec v;
    v.dur = 0.42;
    v.f0 = [](double t) { return 185 - 60 * (t / 0.42); };
    v.amp = [](double t) { return bump(t, 0.0, 0.42, 0.012, 0.2); };
    v.fa = {{760, 6, 1.0}, {1230, 8, 0.6}, {2550, 10, 0.2}};
    v.fb = {{600, 6, 1.0}, {1000, 8, 0.5}, {2400, 10, 0.15}};
    v.breath = 0.2;
    v.rough = 0.25;
    v.seed = 821;
    return voice(v);
}

Buf sPlayerDeath() {
    VoiceSpec v;
    v.dur = 1.0;
    v.f0 = [](double t) { return 65 + 150 * std::exp(-t * 2.4); };
    v.amp = [](double t) { return bump(t, 0.0, 0.9, 0.015, 0.45); };
    v.fa = {{780, 6, 1.0}, {1250, 8, 0.6}, {2550, 10, 0.2}};
    v.fb = {{430, 5, 1.0}, {760, 7, 0.5}, {2300, 9, 0.1}};
    v.breath = 0.2;
    v.rough = 0.55;
    v.seed = 831;
    Buf b = voice(v);
    Buf thud = thump(0.3, 110, 40, 25, 15);
    addAt(thud, noise(0.15, F_LP, 700, 0.8, 30, 832), 0.0, 0.6);
    addAt(b, thud, 0.85, 0.7);
    return b;
}

Buf sTeleport() {
    Buf b = make(1.0);
    std::vector<Osc> o(6);
    Osc trem;
    Rng r(841);
    SVF bp;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        double y = 0;
        for (int k = 0; k < 6; ++k) {
            double f = 180.0 * (k + 1) * (1.0 + 2.2 * t) * (1.0 + 0.004 * k);
            y += o[k].sine(std::min(f, 5000.0)) / (k + 1);
        }
        y *= 0.7 + 0.3 * trem.sine(13);
        bp.set(500 + 2500 * t, 1.5);
        bp.run(r.bi());
        b[i] = (y * 0.6 + bp.bp * 0.6) * bump(t, 0.0, 1.0, 0.12, 0.5);
    }
    return b;
}

Buf sSecret() {
    Buf b = make(1.4);
    const double notes[] = {880.0, 1108.73, 1318.51, 1760.0};
    for (int k = 0; k < 4; ++k) addAt(b, bell(1.1, notes[k], 2.0, 1.1, 3.2, 3.5), k * 0.09, 0.55);
    addAt(b, bell(1.2, 440.0, 1.0, 0.6, 2.6, 2.0), 0.0, 0.35);
    return b;
}

// ---------------------------------------------------------------------------
// Shared helpers for the horror creatures

void reverseBuf(Buf& b) { std::reverse(b.begin(), b.end()); }

// Feedback echo through a low-pass: a cheap "large empty room" tail.
void echo(Buf& b, double delay, double fb, int taps, double lpHz) {
    size_t d = (size_t)std::lround(delay * SR);
    if (d == 0) return;
    b.resize(b.size() + d * (size_t)taps, 0.0);
    SVF f(lpHz, 0.7);
    for (size_t i = d; i < b.size(); ++i) {
        f.run(b[i - d]);
        b[i] += f.lp * fb;
    }
}

// Dense irregular clicks through a resonant band-pass: chitin, mandibles.
Buf chitter(double dur, double rate, double fc, double q, uint32_t seed, double atk, double rel) {
    Buf b = make(dur);
    Rng r(seed);
    SVF bp(fc, q);
    double next = 0;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, x = 0;
        if (t >= next) {
            x = r.bi() > 0 ? 1.0 : -1.0;
            next = t + (0.4 + 1.2 * r.uni()) / rate;
        }
        bp.run(x * 3.0 + r.bi() * 0.05);
        b[i] = bp.bp * bump(t, 0.0, dur, atk, rel);
    }
    return b;
}

// Breathy whisper: formant-filtered noise with syllable-like flutter.
Buf whisper(double dur, double rate, uint32_t seed) {
    Buf b = make(dur);
    Rng r(seed);
    SmoothNoise m1(seed + 1, rate), m2(seed + 2, rate * 0.7), env(seed + 3, rate * 1.6);
    SVF f1, f2;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, n = r.bi();
        f1.set(700 + 500 * m1.next(), 6);
        f2.set(2200 + 900 * m2.next(), 7);
        f1.run(n);
        f2.run(n);
        double e = 0.5 + 0.5 * env.next();
        b[i] = (f1.bp + f2.bp * 0.7) * e * e * bump(t, 0.0, dur, 0.08, 0.2);
    }
    return b;
}

// Detuned saw cluster through a sweeping low-pass: drones and swells.
Buf drone(double dur, double f, double spread, int voices, double cut0, double cut1, uint32_t seed, double atk,
          double rel) {
    Buf b = make(dur);
    std::vector<Osc> o;
    for (int k = 0; k < voices; ++k) o.emplace_back(0.17 * k);
    SVF lp;
    SmoothNoise wob(seed, 3);
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR, u = t / dur, y = 0, w = 1.0 + 0.003 * wob.next();
        for (int k = 0; k < voices; ++k) y += o[k].saw(f * (1.0 + (k - (voices - 1) * 0.5) * spread * 0.01) * w);
        lp.set(cut0 + (cut1 - cut0) * u, 1.2);
        lp.run(y / voices);
        b[i] = lp.lp * bump(t, 0.0, dur, atk, rel);
    }
    return b;
}

// Digital glitch: stutters and re-pitches random fragments of a buffer.
Buf glitch(const Buf& src, int pieces, uint32_t seed) {
    Rng r(seed);
    Buf out;
    size_t frag = std::max<size_t>(1, src.size() / pieces);
    for (int k = 0; k < pieces; ++k) {
        size_t start = (size_t)(r.uni() * (double)(src.size() - frag));
        int reps = 1 + (int)(r.uni() * 3);
        double step = r.uni() < 0.5 ? 1.0 : 2.0;
        for (int rp = 0; rp < reps; ++rp)
            for (double p = 0; p < frag; p += step) out.push_back(src[start + (size_t)p] * (1.0 - 0.2 * rp));
    }
    return out;
}

// Karplus-Strong plucked string.
Buf pluck(double dur, double f, double damp, uint32_t seed) {
    Buf b = make(dur);
    Rng r(seed);
    size_t n = std::max<size_t>(2, (size_t)std::lround(SR / f));
    std::vector<double> line(n);
    for (double& x : line) x = r.bi();
    size_t p = 0;
    double prev = 0;
    for (size_t i = 0; i < b.size(); ++i) {
        double cur = line[p];
        line[p] = (cur + prev) * 0.5 * damp;
        prev = cur;
        p = (p + 1) % n;
        b[i] = cur;
    }
    return b;
}

// Music-box tine: a bright, quickly decaying FM bell.
Buf tine(double dur, double f) { return bell(dur, f, 3.0, 1.1, 4.5, 7.0); }

// Band-passed noise sweep (swish / rake / whoosh) from f0 to f1.
Buf sweep(double dur, double f0, double f1, double q, uint32_t seed) {
    Buf b = make(dur);
    Rng r(seed);
    SVF bp;
    for (size_t i = 0; i < b.size(); ++i) {
        double t = i / SR;
        bp.set(lerp(f0, f1, t / dur), q);
        bp.run(r.bi());
        b[i] = bp.bp * bump(t, 0.0, dur, std::min(0.01, dur * 0.1), dur * 0.55);
    }
    return b;
}

// ---------------------------------------------------------------------------
// Wretch: emaciated crawler

Buf sWretchSight() {
    auto contour = [](double t) { return t < 0.25 ? 380 + 600 * t : 530 - 160 * (t - 0.25) / 0.65; };
    VoiceSpec v;
    v.dur = 0.9;
    v.f0 = contour;
    v.amp = [](double t) { return bump(t, 0.0, 0.88, 0.02, 0.35); };
    v.fa = {{320, 6, 0.8}, {2300, 9, 1.0}, {3100, 10, 0.6}};
    v.fb = {{420, 6, 0.8}, {2000, 9, 1.0}, {2900, 10, 0.5}};
    v.breath = 0.5;
    v.rough = 0.9;
    v.seed = 2101;
    Buf b = voice(v);
    VoiceSpec v2 = v;  // a second throat a little sharp: dissonant beating
    v2.f0 = [contour](double t) { return contour(t) * 1.06; };
    v2.seed = 2102;
    addAt(b, voice(v2), 0.0, 0.6);
    drive(b, 2.2);
    return b;
}

Buf sWretchActive() {
    Buf b = make(0.75);
    addAt(b, noise(0.28, F_BP, 1400, 1.2, 4, 2111, 0.2), 0.0, 0.5);  // wet inhale
    addAt(b, noise(0.3, F_BP, 900, 1.5, 9, 2112, 0.02), 0.33, 0.6);  // exhale
    for (int k = 0; k < 6; ++k) addAt(b, click(1800 + 300 * k, 260, 2113 + k, 0.02), 0.05 + k * 0.11, 0.5);
    addAt(b, bubbles(0.7, 6, 300, 900, 2120), 0.0, 0.25);
    gurgle(b, 18, 0.5, 2121);
    b.resize(make(0.75).size());
    return b;
}

Buf sWretchPain() {
    VoiceSpec v;
    v.dur = 0.3;
    v.f0 = [](double t) { return 620 - 300 * (t / 0.3); };
    v.amp = [](double t) { return bump(t, 0.0, 0.3, 0.005, 0.14); };
    v.fa = {{350, 6, 0.8}, {2400, 9, 1.0}};
    v.fb = {{450, 6, 0.8}, {1900, 9, 0.9}};
    v.breath = 0.5;
    v.rough = 1.0;
    v.seed = 2131;
    Buf b = voice(v);
    drive(b, 2.0);
    return b;
}

Buf sWretchDeath() {
    VoiceSpec v;
    v.dur = 1.0;
    v.f0 = [](double t) { return 120 + 480 * std::exp(-t * 3.0); };
    v.amp = [](double t) { return bump(t, 0.0, 0.95, 0.01, 0.5); };
    v.fa = {{380, 6, 0.8}, {2300, 9, 1.0}, {3000, 10, 0.5}};
    v.fb = {{300, 5, 1.0}, {900, 6, 0.6}, {2000, 8, 0.2}};
    v.breath = 0.6;
    v.rough = 1.0;
    v.seed = 2141;
    Buf b = voice(v);
    drive(b, 2.6);
    gurgle(b, 25, 0.6, 2142);
    for (int k = 0; k < 4; ++k) addAt(b, click(2500, 200, 2143 + k, 0.03), 0.55 + k * 0.07, 0.7);  // bones
    addAt(b, squelch(0.4, 3, 2150), 0.7, 0.6);
    return b;
}

Buf sWretchAttack() {
    Buf b = make(0.28);
    for (int k = 0; k < 2; ++k) {  // jaws snapping twice
        Buf s = click(3200, 320, 2161 + k, 0.03);
        addAt(s, thump(0.06, 900, 300, 80, 70), 0.0, 0.5);
        addAt(b, s, k * 0.09, 1.0);
    }
    addAt(b, noise(0.12, F_BP, 700, 1.6, 30, 2165), 0.1, 0.5);  // tearing
    b.resize(make(0.28).size());
    return b;
}

// ---------------------------------------------------------------------------
// Hollowman: tall faceless stalker

Buf sHollowSight() {
    Buf b = drone(1.4, 55, 1.6, 5, 120, 1400, 2201, 0.9, 0.35);
    addAt(b, drone(1.4, 77.8, 1.2, 3, 200, 1200, 2202, 1.0, 0.35), 0.0, 0.5);  // tritone above
    Buf sub = make(1.4);
    Osc o;
    for (size_t i = 0; i < sub.size(); ++i) sub[i] = o.sine(41) * bump(i / SR, 0.0, 1.4, 1.0, 0.3);
    addAt(b, sub, 0.0, 0.6);
    addAt(b, whisper(1.3, 6, 2203), 0.1, 0.25);
    drive(b, 1.6);
    return b;
}

Buf sHollowActive() {
    Buf b = whisper(0.85, 9, 2211);
    Rng r(2212);
    for (double& x : b)
        if (r.uni() < 0.01) x += r.bi() * 0.6;  // static crackle
    radio(b, 2213, 0.08);
    return b;
}

Buf sHollowPain() {
    Buf b = drone(0.36, 70, 3.0, 5, 2400, 600, 2221, 0.005, 0.2);
    addAt(b, noise(0.3, F_HP, 3000, 0.8, 12, 2222), 0.0, 0.5);
    drive(b, 2.2);
    return b;
}

Buf sHollowDeath() {
    Buf b = make(1.5);
    Buf sw = noise(0.7, F_BP, 1800, 1.2, 5, 2231);
    reverseBuf(sw);  // sucked in: swells up and stops dead
    addAt(b, sw, 0.0, 0.9);
    Buf col = make(0.8);
    Osc o1, o2;
    SVF lp;
    for (size_t i = 0; i < col.size(); ++i) {
        double t = i / SR, f = 90 * std::exp(-t * 3) + 25;
        lp.set(1500 * std::exp(-t * 3) + 100, 1.3);
        lp.run((o1.saw(f) + o2.saw(f * 1.47)) * 0.5);
        col[i] = lp.lp * bump(t, 0.0, 0.8, 0.005, 0.4);
    }
    addAt(b, col, 0.7, 1.0);
    return b;
}

Buf sHollowAttack() {
    Buf b = make(0.42);
    for (int k = 0; k < 3; ++k) addAt(b, sweep(0.14, 5200, 1700, 3.0, 2241 + k), k * 0.07, 1.0 - 0.15 * k);
    return b;
}

Buf sHollowBlink() {
    Buf b = make(0.5);
    Buf w = noise(0.3, F_BP, 2500, 0.9, 10, 2251);
    reverseBuf(w);  // reversed whoosh ending in a hard cut
    addAt(b, w, 0.0, 1.0);
    addAt(b, glitch(drone(0.2, 180, 4, 4, 3000, 3000, 2252, 0.001, 0.001), 6, 2253), 0.3, 0.6);
    b.resize(make(0.5).size());
    return b;
}

// ---------------------------------------------------------------------------
// Marionette: possessed porcelain puppet

Buf sPuppetSight() {
    Buf b = make(1.3);
    const double notes[] = {1318.5, 1046.5, 987.8, 1046.5, 1396.9, 1244.5};  // the last two are wrong
    for (int k = 0; k < 6; ++k) {
        double sag = 1.0 - 0.0036 * k * k;  // spring winding down: tune and tempo drag
        addAt(b, tine(0.6, notes[k] * sag), k * 0.13 * (1.0 + 0.08 * k), 0.6);
    }
    VoiceSpec v;  // giggle
    v.dur = 0.55;
    v.f0 = [](double t) { return 520 + 90 * std::sin(TAU * 3 * t); };
    v.amp = [](double t) {
        double g = 0.5 + 0.5 * std::sin(TAU * 9.0 * t);
        return g * g * bump(t, 0.0, 0.55, 0.02, 0.2);
    };
    v.fa = {{400, 7, 1.0}, {2600, 10, 0.8}};
    v.fb = {{350, 7, 1.0}, {2300, 10, 0.7}};
    v.breath = 0.25;
    v.rough = 0.2;
    v.seed = 2301;
    addAt(b, voice(v), 0.72, 0.8);
    return b;
}

Buf sPuppetActive() {
    Buf b = make(0.75);
    Rng r(2311);
    SVF bp(420, 9);
    double next = 0;
    for (size_t i = 0; i < b.size(); ++i) {  // wooden creak: friction pulses through a resonator
        double t = i / SR, x = 0;
        if (t >= next) {
            x = 1.0;
            next = t + 1.0 / (30 + 40 * t);
        }
        bp.set(420 + 120 * std::sin(TAU * 1.3 * t), 9);
        bp.run(x * 2.0 + r.bi() * 0.05);
        b[i] = bp.bp * bump(t, 0.0, 0.45, 0.05, 0.15);
    }
    addAt(b, pluck(0.35, 196, 0.996, 2312), 0.4, 0.6);  // string twang
    b.resize(make(0.75).size());
    return b;
}

Buf sPuppetPain() {
    Buf b = make(0.35);
    addAt(b, click(5000, 400, 2321, 0.02), 0.003, 1.0);
    addAt(b, ring(0.3, {3170, 4420, 5130, 2650}, 22.0), 0.003, 0.8);
    for (int k = 0; k < 5; ++k) addAt(b, click(4200, 500, 2322 + k, 0.015), 0.02 + 0.025 * k, 0.4);
    b.resize(make(0.35).size());
    return b;
}

Buf sPuppetDeath() {
    Buf b = make(1.25);
    addAt(b, click(4500, 300, 2331, 0.03), 0.0, 1.0);
    Rng r(2332);
    for (int k = 0; k < 18; ++k) {  // porcelain shards
        double t0 = 0.02 + r.uni() * 0.6, f = 2200 + r.uni() * 3000;
        addAt(b, ring(0.25, {f, f * 1.37, f * 1.83}, 18 + r.uni() * 20), t0, 0.25 + 0.3 * r.uni());
    }
    for (int k = 0; k < 5; ++k) {  // wooden limbs clattering down
        Buf c = click(900, 120, 2340 + k, 0.05);
        addAt(c, thump(0.06, 400, 200, 40, 60), 0.0, 0.6);
        addAt(b, c, 0.55 + k * 0.1 + r.uni() * 0.04, 0.6);
    }
    addAt(b, tine(0.5, 880 * 0.94), 0.75, 0.4);  // a last flat chime
    b.resize(make(1.25).size());
    return b;
}

Buf sPuppetAttack() {
    Buf b = make(0.36);
    for (int k = 0; k < 3; ++k) addAt(b, sweep(0.12, 2500, 5200, 4.0, 2351 + k), k * 0.06, 1.0 - 0.1 * k);
    return b;
}

Buf sNeedle() {
    Buf b = click(6000, 600, 2361, 0.02);
    addAt(b, ring(0.08, {5000, 5250}, 60.0), 0.0, 0.5);
    return b;
}

// ---------------------------------------------------------------------------
// Broodmother: giant arachnid

Buf sBroodmotherSight() {
    VoiceSpec v;
    v.dur = 1.2;
    v.f0 = [](double t) { return 62 + 30 * std::sin(PI * std::min(t, 1.0)); };
    v.amp = [](double t) { return bump(t, 0.0, 1.15, 0.08, 0.4); };
    v.fa = {{380, 6, 1.0}, {1100, 7, 0.6}, {2700, 9, 0.3}};
    v.fb = {{300, 6, 1.0}, {900, 7, 0.5}, {2400, 9, 0.2}};
    v.breath = 0.6;
    v.rough = 1.0;
    v.seed = 2401;
    Buf b = voice(v);
    drive(b, 2.2);
    addAt(b, chitter(1.2, 45, 3200, 6, 2402, 0.1, 0.3), 0.0, 0.7);
    return b;
}

Buf sBroodmotherActive() {
    Buf b = make(0.6);
    Rng r(2411);
    for (int k = 0; k < 8; ++k) {  // leg tips on stone
        Buf s = click(1600 + r.uni() * 900, 180, 2412 + k, 0.04);
        addAt(s, ring(0.05, {900 + r.uni() * 400}, 60), 0.0, 0.4);
        addAt(b, s, k * 0.07 + r.uni() * 0.02, 0.6 + 0.3 * r.uni());
    }
    b.resize(make(0.6).size());
    return b;
}

Buf sBroodmotherPain() {
    Buf b = noise(0.4, F_BP, 2600, 1.0, 9, 2421, 0.01);
    addAt(b, chitter(0.35, 70, 3500, 6, 2422, 0.005, 0.15), 0.0, 0.8);
    VoiceSpec v;
    v.dur = 0.35;
    v.f0 = [](double t) { return 140 - 60 * t / 0.35; };
    v.amp = [](double t) { return bump(t, 0.0, 0.35, 0.01, 0.15); };
    v.fa = {{500, 5, 1.0}, {1300, 6, 0.6}};
    v.breath = 0.5;
    v.rough = 1.0;
    v.seed = 2423;
    addAt(b, voice(v), 0.0, 0.8);
    drive(b, 2.0);
    return b;
}

Buf sBroodmotherDeath() {
    VoiceSpec v;
    v.dur = 1.4;
    v.f0 = [](double t) { return 30 + 80 * std::exp(-t * 1.8); };
    v.amp = [](double t) { return bump(t, 0.0, 1.35, 0.03, 0.6); };
    v.fa = {{420, 5, 1.0}, {1000, 6, 0.6}, {2500, 8, 0.2}};
    v.fb = {{280, 5, 1.0}, {650, 6, 0.4}, {2000, 8, 0.1}};
    v.breath = 0.6;
    v.rough = 1.0;
    v.seed = 2431;
    Buf b = voice(v);
    drive(b, 2.0);
    addAt(b, squelch(0.8, 6, 2432), 0.1, 0.9);
    addAt(b, chitter(0.9, 40, 3000, 6, 2433, 0.01, 0.6), 0.0, 0.5);
    return b;
}

Buf sBroodmotherAttack() {
    Buf b = noise(0.25, F_BP, 1100, 1.8, 16, 2441, 0.03);  // hock
    addAt(b, noise(0.2, F_HP, 2500, 0.9, 20, 2442), 0.08, 0.6);  // spray
    addAt(b, bubbles(0.32, 5, 250, 800, 2443), 0.05, 0.4);
    return b;
}

Buf sBroodmotherSpawn() {
    Buf b = squelch(0.7, 4, 2451);
    Buf str = noise(0.6, F_BP, 500, 2.0, 2, 2452, 0.2);  // stretching membrane
    gurgle(str, 9, 0.7, 2453);
    addAt(b, str, 0.0, 0.6);
    addAt(b, chitter(0.3, 60, 4200, 8, 2454, 0.01, 0.1), 0.6, 0.6);  // first chirps
    return b;
}

// ---------------------------------------------------------------------------
// Brood: spiderling

Buf sBroodSight() {
    Buf b = chitter(0.4, 80, 4200, 8, 2501, 0.01, 0.15);
    addAt(b, servo(0.25, 2500, 4200, 0.02, 0.1, 2502), 0.05, 0.25);
    return b;
}

Buf sBroodActive() {
    Buf b = make(0.3);
    Rng r(2511);
    for (int k = 0; k < 6; ++k) addAt(b, click(3800 + r.uni() * 900, 400, 2512 + k, 0.015), k * 0.045 + r.uni() * 0.01, 0.5);
    b.resize(make(0.3).size());
    return b;
}

Buf sBroodDeath() {
    Buf b = squelch(0.25, 2, 2521);
    addAt(b, click(2500, 250, 2522, 0.03), 0.0, 0.9);
    addAt(b, thump(0.06, 700, 260, 80, 60), 0.0, 0.6);  // pop
    return b;
}

Buf sBroodBite() {
    Buf b = make(0.12);
    addAt(b, click(5000, 500, 2531, 0.02), 0.003, 1.0);
    addAt(b, click(4200, 500, 2532, 0.02), 0.05, 0.8);
    b.resize(make(0.12).size());
    return b;
}

// ---------------------------------------------------------------------------
// Shroud: wraith

Buf wail(double dur, std::function<double(double)> f0, double vib, uint32_t seed) {
    VoiceSpec v;
    v.dur = dur;
    v.f0 = [f0, vib](double t) { return f0(t) * (1.0 + vib * std::sin(TAU * 5.2 * t)); };
    v.amp = [dur](double t) { return bump(t, 0.0, dur, dur * 0.25, dur * 0.4); };
    v.fa = {{330, 9, 1.0}, {800, 10, 0.4}};  // "ooo"
    v.fb = {{300, 9, 1.0}, {650, 10, 0.3}};
    v.breath = 0.45;
    v.rough = 0.05;
    v.seed = seed;
    Buf b = voice(v);
    echo(b, 0.11, 0.45, 5, 1800);
    return b;
}

Buf sShroudSight() {
    return wail(1.3, [](double t) { return 480 + 330 * std::sin(PI * std::min(t / 0.8, 1.0)) - 120 * std::max(0.0, t - 0.8); },
                0.018, 2601);
}

Buf sShroudActive() {
    Buf b = whisper(0.9, 2.5, 2611);
    lowpass(b, 1400);
    VoiceSpec v;
    v.dur = 0.9;
    v.f0 = [](double t) { return 210 - 40 * t; };
    v.amp = [](double t) { return bump(t, 0.0, 0.9, 0.3, 0.4); };
    v.fa = {{300, 8, 1.0}, {700, 9, 0.3}};
    v.breath = 0.9;
    v.rough = 0.05;
    v.seed = 2612;
    addAt(b, voice(v), 0.0, 0.5);
    return b;
}

Buf sShroudPain() { return wail(0.35, [](double t) { return 700 - 300 * t / 0.35; }, 0.03, 2621); }

Buf sShroudDeath() {
    Buf b = wail(1.5, [](double t) { return t < 0.4 ? 500 + 700 * t : 780 * std::exp(-(t - 0.4) * 1.6) + 90; }, 0.025, 2631);
    Buf w = make(1.4);  // dissolving into a closing wash of noise
    Rng r(2632);
    SVF lp;
    for (size_t i = 0; i < w.size(); ++i) {
        double t = i / SR;
        lp.set(4000 * std::exp(-t * 2.2) + 150, 0.9);
        lp.run(r.bi());
        w[i] = lp.lp * bump(t, 0.2, 1.4, 0.3, 0.8);
    }
    addAt(b, w, 0.0, 0.6);
    return b;
}

Buf sShroudAttack() {
    Buf b = noise(0.45, F_BP, 1200, 1.2, 6, 2641, 0.15);
    Buf tone = make(0.45);
    Osc c, m;
    for (size_t i = 0; i < tone.size(); ++i) {
        double t = i / SR, f = 300 + 700 * t;
        double mod = 2.0 * std::sin(TAU * m.adv(f * 1.5));
        tone[i] = std::sin(TAU * c.adv(f) + mod) * bump(t, 0.0, 0.45, 0.05, 0.2);
    }
    addAt(b, tone, 0.0, 0.3);
    return b;
}

Buf sSoul() {
    Buf b = noise(0.6, F_HP, 2000, 0.8, 7, 2651);  // hiss
    addAt(b, bell(0.6, 1567, 1.41, 1.5, 5.0, 4.0), 0.0, 0.3);
    addAt(b, thump(0.15, 220, 80, 40, 30), 0.0, 0.5);
    return b;
}

// ---------------------------------------------------------------------------
// Abomination: fused-flesh boss

// Three throats an octave-and-a-bit apart roaring together.
Buf multiRoar(double dur, double scale, uint32_t seed, std::function<double(double)> contour) {
    Buf b = make(dur);
    const double base[3] = {44, 67, 101};
    for (int k = 0; k < 3; ++k) {
        VoiceSpec v;
        v.dur = dur;
        double bf = base[k] * scale;
        v.f0 = [contour, bf](double t) { return bf * contour(t); };
        v.amp = [dur](double t) { return bump(t, 0.0, dur, 0.05, dur * 0.4); };
        v.fa = {{300.0 + 120 * k, 5, 1.0}, {800.0 + 250 * k, 6, 0.6}, {2200, 8, 0.2}};
        v.fb = {{260.0 + 100 * k, 5, 1.0}, {650.0 + 200 * k, 6, 0.5}, {1900, 8, 0.15}};
        v.breath = 0.5;
        v.rough = 1.0;
        v.seed = seed + (uint32_t)k;
        addAt(b, voice(v), 0.01 * k, 1.0 - 0.2 * k);
    }
    drive(b, 2.4);
    lowpass(b, 2800);
    return b;
}

Buf sAbomSight() {
    Buf b = multiRoar(1.6, 1.0, 2701, [](double t) { return 1.0 + 0.35 * std::sin(PI * std::min(t / 1.2, 1.0)); });
    gurgle(b, 7, 0.35, 2704);
    return b;
}

Buf sAbomActive() {
    Buf b = multiRoar(1.0, 0.8, 2711, [](double t) { return 1.0 - 0.15 * t; });
    gurgle(b, 11, 0.6, 2714);
    addAt(b, bubbles(1.0, 10, 120, 500, 2715), 0.0, 0.5);
    return b;
}

Buf sAbomPain() { return multiRoar(0.5, 1.5, 2721, [](double t) { return 1.0 - 0.4 * t / 0.5; }); }

Buf sAbomDeath() {
    Buf b = multiRoar(2.0, 1.1, 2731, [](double t) { return 0.45 + 0.8 * std::exp(-t * 1.2); });
    addAt(b, squelch(1.0, 7, 2734), 0.4, 0.7);
    Buf fall = thump(0.8, 80, 26, 10, 4.5);
    addAt(fall, noise(0.5, F_LP, 400, 0.8, 7, 2735), 0.0, 0.8);
    addAt(b, fall, 1.85, 1.0);
    return b;
}

Buf sAbomAttack() {
    VoiceSpec v;
    v.dur = 0.5;
    v.f0 = [](double t) { return 90 - 40 * t; };
    v.amp = [](double t) { return bump(t, 0.0, 0.5, 0.02, 0.2); };
    v.fa = {{450, 4, 1.0}, {900, 5, 0.6}};
    v.breath = 0.7;
    v.rough = 1.0;
    v.seed = 2741;
    Buf b = voice(v);
    drive(b, 2.0);
    addAt(b, noise(0.35, F_BP, 800, 1.5, 10, 2742, 0.02), 0.12, 0.9);  // bile gush
    addAt(b, bubbles(0.5, 8, 150, 600, 2743), 0.15, 0.5);
    return b;
}

Buf sAbomStomp() {
    Buf b = thump(1.6, 75, 22, 6, 2.6);  // huge low boom
    addAt(b, explosion(1.2, 2751, 0.8), 0.0, 0.6);
    Rng r(2752);
    for (int k = 0; k < 14; ++k)  // debris raining down
        addAt(b, click(1200 + r.uni() * 2500, 120 + r.uni() * 120, 2760 + k, 0.05), 0.15 + r.uni() * 1.0,
              0.25 + 0.3 * r.uni());
    return b;
}

// ---------------------------------------------------------------------------
// Encoding

std::vector<uint8_t> toDMX(Buf b, double peakTarget) {
    // DC removal + gentle fades
    OnePole dc(18);
    for (double& x : b) x = dc.hp(x);
    double peak = 1e-9;
    for (double x : b) peak = std::max(peak, std::fabs(x));
    // trim trailing near-silence
    size_t n = b.size();
    while (n > 64 && std::fabs(b[n - 1]) < peak * 0.004) --n;
    b.resize(n);
    size_t fin = std::min<size_t>(11, b.size()), fout = std::min<size_t>(88, b.size());
    for (size_t i = 0; i < fin; ++i) b[i] *= (double)i / fin;
    for (size_t i = 0; i < fout; ++i) b[b.size() - 1 - i] *= (double)i / fout;
    double g = peakTarget / peak;

    ByteWriter w;
    w.s16(3);
    w.s16((int)SR);
    w.s32((int32_t)(b.size() + 32));
    for (int i = 0; i < 16; ++i) w.u8(128);
    for (double x : b) w.u8(std::clamp((int)std::lround(128.0 + x * g * 127.0), 0, 255));
    for (int i = 0; i < 16; ++i) w.u8(128);
    return w.d;
}

}  // namespace

void genSounds(WadWriter& w) {
    struct Def {
        const char* name;
        std::function<Buf()> fn;
        double peak;
    };
    const Def defs[] = {
        // map mechanics (engine)
        {"DSDOROPN", sDoorOpen, 0.80},
        {"DSDORCLS", sDoorClose, 0.85},
        {"DSBDOPN", sFastDoorOpen, 0.80},
        {"DSBDCLS", sFastDoorClose, 0.85},
        {"DSPSTART", sPlatStart, 0.75},
        {"DSPSTOP", sPlatStop, 0.75},
        {"DSSTNMOV", sStoneMove, 0.60},
        {"DSSWTCHN", sSwitch, 0.80},
        {"DSSWTCHX", sSwitchExit, 0.80},
        {"DSITEMUP", sItemUp, 0.70},
        {"DSWPNUP", sWeaponUp, 0.80},
        {"DSGETPOW", sGetPow, 0.75},
        {"DSNOWAY", sNoWay, 0.70},
        {"DSOOF", sOof, 0.75},
        {"DSPLPAIN", sPlayerPain, 0.85},
        {"DSPLDETH", sPlayerDeath, 0.90},
        {"DSTELEPT", sTeleport, 0.80},
        {"DSSLOP", sSlop, 0.85},
        {"DSSECRET", sSecret, 0.80},
        // weapons
        {"DSPISTOL", sPistol, 0.95},
        {"DSSHOTGN", sShotgun, 0.98},
        {"DSSCTPMP", sScatterPump, 0.85},
        {"DSPULSE", sPulse, 0.85},
        {"DSBATON", sBaton, 0.70},
        {"DSPUNCH", sPunch, 0.90},
        // Trooper
        {"DSTRSIT", sTrooperSight, 0.85},
        {"DSTRACT", sTrooperActive, 0.60},
        {"DSTRPAIN", sTrooperPain, 0.85},
        {"DSTRDTH", sTrooperDeath, 0.90},
        // Husk
        {"DSHKSIT", sHuskSight, 0.90},
        {"DSHKACT", sHuskActive, 0.70},
        {"DSHKPAIN", sHuskPain, 0.85},
        {"DSHKDTH", sHuskDeath, 0.90},
        {"DSHKATK", sHuskAttack, 0.85},
        // Drone
        {"DSDRSIT", sDroneSight, 0.70},
        {"DSDRACT", sDroneActive, 0.60},
        {"DSDRPAIN", sDronePain, 0.70},
        {"DSDRDTH", sDroneDeath, 0.90},
        {"DSDRATK", sDroneAttack, 0.80},
        // Warden
        {"DSWDSIT", sWardenSight, 0.95},
        {"DSWDACT", sWardenActive, 0.75},
        {"DSWDPAIN", sWardenPain, 0.90},
        {"DSWDDTH", sWardenDeath, 0.95},
        {"DSWDATK", sWardenAttack, 0.85},
        // impacts
        {"DSPLASMA", sPlasma, 0.85},
        {"DSEXPLOD", sExplode, 0.98},
        {"DSGIB", sGib, 0.90},
        // Gunner
        {"DSGNSIT", sGunnerSight, 0.85},
        {"DSGNACT", sGunnerActive, 0.60},
        {"DSGNPAIN", sGunnerPain, 0.85},
        {"DSGNDTH", sGunnerDeath, 0.90},
        {"DSGNFIRE", sGunnerFire, 0.92},
        // Charger
        {"DSCHSIT", sChargerSight, 0.90},
        {"DSCHACT", sChargerActive, 0.65},
        {"DSCHPAIN", sChargerPain, 0.85},
        {"DSCHDTH", sChargerDeath, 0.90},
        {"DSCHRAM", sChargerRam, 0.92},
        {"DSCHHIT", sChargerHit, 0.95},
        // Leaper
        {"DSLPSIT", sLeaperSight, 0.80},
        {"DSLPACT", sLeaperActive, 0.60},
        {"DSLPPAIN", sLeaperPain, 0.80},
        {"DSLPDTH", sLeaperDeath, 0.85},
        {"DSLPJMP", sLeaperJump, 0.75},
        // Swarmer
        {"DSSWSIT", sSwarmerSight, 0.70},
        {"DSSWACT", sSwarmerActive, 0.55},
        {"DSSWDTH", sSwarmerDeath, 0.80},
        {"DSSWBIT", sSwarmerBite, 0.75},
        // Spitter
        {"DSSPSIT", sSpitterSight, 0.85},
        {"DSSPACT", sSpitterActive, 0.60},
        {"DSSPPAIN", sSpitterPain, 0.85},
        {"DSSPDTH", sSpitterDeath, 0.90},
        {"DSSPATK", sSpitterAttack, 0.80},
        {"DSACID", sAcid, 0.80},
        // Mortar
        {"DSMRSIT", sMortarSight, 0.75},
        {"DSMRACT", sMortarActive, 0.70},
        {"DSMRPAIN", sMortarPain, 0.80},
        {"DSMRDTH", sMortarDeath, 0.95},
        {"DSMRFIR", sMortarFire, 0.92},
        // Wretch
        {"DSWRSIT", sWretchSight, 0.82},
        {"DSWRACT", sWretchActive, 0.60},
        {"DSWRPAIN", sWretchPain, 0.85},
        {"DSWRDTH", sWretchDeath, 0.90},
        {"DSWRATK", sWretchAttack, 0.85},
        // Hollowman
        {"DSHLSIT", sHollowSight, 0.85},
        {"DSHLACT", sHollowActive, 0.50},
        {"DSHLPAIN", sHollowPain, 0.80},
        {"DSHLDTH", sHollowDeath, 0.90},
        {"DSHLATK", sHollowAttack, 0.80},
        {"DSHLBLNK", sHollowBlink, 0.85},
        // Marionette
        {"DSPPSIT", sPuppetSight, 0.75},
        {"DSPPACT", sPuppetActive, 0.60},
        {"DSPPPAIN", sPuppetPain, 0.80},
        {"DSPPDTH", sPuppetDeath, 0.85},
        {"DSPPATK", sPuppetAttack, 0.75},
        {"DSNEEDLE", sNeedle, 0.70},
        // Broodmother
        {"DSBMSIT", sBroodmotherSight, 0.90},
        {"DSBMACT", sBroodmotherActive, 0.65},
        {"DSBMPAIN", sBroodmotherPain, 0.85},
        {"DSBMDTH", sBroodmotherDeath, 0.92},
        {"DSBMATK", sBroodmotherAttack, 0.80},
        {"DSBMSPWN", sBroodmotherSpawn, 0.80},
        // Brood
        {"DSBRSIT", sBroodSight, 0.70},
        {"DSBRACT", sBroodActive, 0.65},
        {"DSBRDTH", sBroodDeath, 0.75},
        {"DSBRBITE", sBroodBite, 0.70},
        // Shroud
        {"DSSHSIT", sShroudSight, 0.80},
        {"DSSHACT", sShroudActive, 0.55},
        {"DSSHPAIN", sShroudPain, 0.80},
        {"DSSHDTH", sShroudDeath, 0.85},
        {"DSSHATK", sShroudAttack, 0.80},
        {"DSSOUL", sSoul, 0.80},
        // Abomination
        {"DSABSIT", sAbomSight, 0.95},
        {"DSABACT", sAbomActive, 0.70},
        {"DSABPAIN", sAbomPain, 0.90},
        {"DSABDTH", sAbomDeath, 0.95},
        {"DSABATK", sAbomAttack, 0.85},
        {"DSABSTMP", sAbomStomp, 0.98},
    };
    for (const Def& d : defs) w.add(d.name, toDMX(d.fn(), d.peak));
}
