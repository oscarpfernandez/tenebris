// Original music for the demo WAD, composed in code and written as MUS lumps.
//
// MUS format (DMX): header "MUS\x1A", u16 scoreLen, u16 scoreStart,
// u16 primaryChannels, u16 secondaryChannels, u16 instrCnt, u16 0,
// u16 instruments[instrCnt]; then events. Each event starts with a byte
// [last:1][type:3][channel:4]; if `last` is set a variable-length delay (in
// 1/140 s ticks) follows the event data. Channel 15 is percussion.
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "gen.h"

namespace {

enum MusEvent { EV_RELEASE = 0, EV_PLAY = 1, EV_BEND = 2, EV_SYSTEM = 3, EV_CONTROLLER = 4, EV_SCOREEND = 6 };
enum MusCtrl { C_PROGRAM = 0, C_MOD = 2, C_VOLUME = 3, C_PAN = 4, C_EXPR = 5, C_REVERB = 6 };
constexpr int DRUMS = 15;

class MusWriter {
public:
    explicit MusWriter(double songVolume = 1.0) : volScale(songVolume) {}
    double volScale;
    void noteOn(int ch, uint32_t t, int note, int vel) { add(t, 3, EV_PLAY, ch, note, vel, true); }
    void noteOff(int ch, uint32_t t, int note) { add(t, 0, EV_RELEASE, ch, note, 0, false); }
    // Plays a note for `dur` ticks.
    void note(int ch, uint32_t t, uint32_t dur, int n, int vel) {
        if (dur < 1) dur = 1;
        noteOn(ch, t, n, vel);
        noteOff(ch, t + dur, n);
    }
    void ctrl(int ch, uint32_t t, int c, int v) { add(t, 1, EV_CONTROLLER, ch, c, v, true); }
    void bend(int ch, uint32_t t, int v) { add(t, 2, EV_BEND, ch, v, 0, false); }
    void setup(int ch, int program, int volume, int pan, int reverb) {
        if (ch != DRUMS) ctrl(ch, 0, C_PROGRAM, program);
        ctrl(ch, 0, C_VOLUME, std::min(127, (int)(volume * volScale + 0.5)));
        ctrl(ch, 0, C_PAN, pan);
        ctrl(ch, 0, C_REVERB, reverb);
    }

    std::vector<uint8_t> build(uint32_t endTick) {
        std::stable_sort(ev_.begin(), ev_.end(), [](const Ev& a, const Ev& b) {
            if (a.t != b.t) return a.t < b.t;
            return a.order < b.order;
        });
        std::set<int> programs, drumNotes;
        int maxCh = 0;
        int lastVel[16];
        for (int& v : lastVel) v = -1;
        std::vector<uint8_t> score;
        for (size_t i = 0; i < ev_.size(); ++i) {
            const Ev& e = ev_[i];
            if (e.ch != DRUMS) maxCh = std::max(maxCh, e.ch + 1);
            size_t descPos = score.size();
            score.push_back((uint8_t)((e.type << 4) | e.ch));
            switch (e.type) {
                case EV_PLAY:
                    if (e.b != lastVel[e.ch]) {
                        score.push_back((uint8_t)(0x80 | (e.a & 0x7F)));
                        score.push_back((uint8_t)(e.b & 0x7F));
                        lastVel[e.ch] = e.b;
                    } else {
                        score.push_back((uint8_t)(e.a & 0x7F));
                    }
                    if (e.ch == DRUMS) drumNotes.insert(e.a);
                    break;
                case EV_RELEASE:
                case EV_BEND:
                    score.push_back((uint8_t)e.a);
                    break;
                case EV_CONTROLLER:
                    score.push_back((uint8_t)e.a);
                    score.push_back((uint8_t)e.b);
                    if (e.a == C_PROGRAM) programs.insert(e.b);
                    break;
                default:
                    break;
            }
            uint32_t next = (i + 1 < ev_.size()) ? ev_[i + 1].t : std::max(endTick, e.t);
            if (next > e.t) {
                score[descPos] |= 0x80;
                writeVar(score, next - e.t);
            }
        }
        score.push_back((uint8_t)(EV_SCOREEND << 4));

        std::vector<uint16_t> instr(programs.begin(), programs.end());
        for (int n : drumNotes) instr.push_back((uint16_t)(n + 100));
        ByteWriter w;
        w.bytes("MUS\x1A", 4);
        w.s16((int)score.size());
        w.s16(16 + 2 * (int)instr.size());
        w.s16(maxCh);
        w.s16(0);
        w.s16((int)instr.size());
        w.s16(0);
        for (uint16_t i : instr) w.s16(i);
        w.bytes(score.data(), score.size());
        return w.d;
    }

private:
    struct Ev {
        uint32_t t;
        int order;  // releases before controllers before bends before notes at the same tick
        int type, ch, a, b;
    };
    std::vector<Ev> ev_;
    void add(uint32_t t, int order, int type, int ch, int a, int b, bool) {
        ev_.push_back({t, order, type, ch, a, b});
    }
    static void writeVar(std::vector<uint8_t>& o, uint32_t v) {
        uint8_t buf[5];
        int n = 0;
        buf[n++] = (uint8_t)(v & 0x7F);
        while (v >>= 7) buf[n++] = (uint8_t)(0x80 | (v & 0x7F));
        while (n) o.push_back(buf[--n]);
    }
};

// GM drum notes
enum Drum {
    KICK = 36, RIM = 37, SNARE = 38, CLAP = 39, TOM_FLOOR = 41, HAT = 42, TOM_LOW = 45, HAT_OPEN = 46,
    TOM_MID = 47, TOM_HI = 48, CRASH = 49, TOM_TOP = 50, RIDE = 51, SHAKER = 70, TOM_FLOOR2 = 43
};

// ---------------------------------------------------------------------------
// D_MAP01 — driving metal in E minor, 140 BPM (16th = 15 ticks, bar = 240).

std::vector<uint8_t> songMap01() {
    MusWriter m(0.86);
    const uint32_t S = 15, BAR = 16 * S;
    enum { GTR_L = 0, GTR_R = 1, BASS = 2, LEAD = 3, PAD = 4, HARM = 5 };
    m.setup(GTR_L, 30, 98, 28, 30);
    m.setup(GTR_R, 30, 92, 100, 30);
    m.setup(BASS, 33, 112, 64, 15);
    m.setup(LEAD, 81, 96, 64, 70);
    m.setup(PAD, 48, 84, 64, 90);
    m.setup(HARM, 81, 74, 84, 70);
    m.setup(DRUMS, 0, 110, 64, 35);

    const int R = 99, H = 98, X = 100;  // rest, hold, muted chug
    using Riff = std::vector<int>;
    const Riff riffA = {X, X, R, X, X, R, 3, H, X, X, R, 6, 5, H, 3, H};
    const Riff riffA2 = {X, X, R, X, X, R, 3, H, X, X, R, 7, H, 8, 7, H};
    const Riff riffT = {X, X, X, X, 3, H, X, X, 5, H, X, X, 6, H, 7, H};
    const int E = 40, C = 36, D = 38, B = 35;

    auto riff = [&](uint32_t bar, const Riff& r, int root, bool both, bool bass) {
        uint32_t t0 = bar * BAR;
        for (int s = 0; s < 16; ++s) {
            int v = r[s];
            if (v == R || v == H) continue;
            int len = 1;
            while (s + len < 16 && r[s + len] == H) ++len;
            uint32_t t = t0 + s * S;
            std::vector<std::pair<int, int>> gtrs = {{GTR_L, 0}};
            if (both) gtrs.push_back({GTR_R, 1});  // 1 tick late: double-tracked width
            for (auto [ch, off] : gtrs) {
                if (v == X) {
                    m.note(ch, t + off, 9, root, 86);
                    m.note(ch, t + off, 9, root + 7, 80);
                } else {
                    uint32_t d = len * S - 2;
                    m.note(ch, t + off, d, root + v, 116);
                    m.note(ch, t + off, d, root + v + 7, 108);
                    m.note(ch, t + off, d, root + v + 12, 96);
                }
            }
            if (bass) {
                if (v == X) m.note(BASS, t, 11, root - 12, 104);
                else m.note(BASS, t, len * S - 2, root - 12 + v, 118);
            }
        }
    };
    auto drumsRock = [&](uint32_t bar, const Riff& r, bool ride, bool crash, bool doubleKick) {
        uint32_t t0 = bar * BAR;
        for (int s = 0; s < 16; ++s) {
            uint32_t t = t0 + s * S;
            if (doubleKick) m.note(DRUMS, t, 5, KICK, s % 4 == 0 ? 112 : 88);
            else if (s == 0 || r[s] == X) m.note(DRUMS, t, 5, KICK, 108);
            if (s == 4 || s == 12) m.note(DRUMS, t, 5, SNARE, 118);
            if (s % 2 == 0) m.note(DRUMS, t, 5, ride ? RIDE : HAT, s % 4 == 0 ? 92 : 70);
        }
        if (crash) m.note(DRUMS, t0, 5, CRASH, 112);
    };
    auto fill = [&](uint32_t bar, bool toms) {
        uint32_t t0 = bar * BAR + 8 * S;
        const int tomSeq[8] = {TOM_TOP, TOM_TOP, TOM_HI, TOM_HI, TOM_MID, TOM_LOW, TOM_FLOOR2, TOM_FLOOR};
        for (int k = 0; k < 8; ++k) {
            if (toms) m.note(DRUMS, t0 + k * S, 5, tomSeq[k], 96 + k * 3);
            else m.note(DRUMS, t0 + k * S, 5, SNARE, 70 + k * 6);
            if (k % 2 == 0) m.note(DRUMS, t0 + k * S, 5, KICK, 100);
        }
    };

    // Melody (MIDI note, length in 16ths); 0 = rest.
    using Mel = std::vector<std::pair<int, int>>;
    const std::vector<Mel> melody = {
        {{71, 4}, {69, 2}, {67, 2}, {66, 4}, {64, 4}},
        {{67, 6}, {69, 2}, {71, 8}},
        {{72, 4}, {71, 2}, {69, 2}, {67, 4}, {69, 4}},
        {{71, 12}, {0, 4}},
        {{76, 4}, {74, 2}, {72, 2}, {71, 4}, {69, 4}},
        {{72, 6}, {71, 2}, {69, 8}},
        {{67, 4}, {69, 2}, {71, 2}, {72, 4}, {74, 4}},
        {{76, 12}, {0, 4}},
    };
    // E natural minor, used to harmonise a diatonic third below.
    auto thirdBelow = [](int n) {
        const int scale[7] = {4, 6, 7, 9, 11, 0, 2};  // E F# G A B C D (pitch classes)
        for (int d = 1; d <= 5; ++d) {
            int c = n - d;
            int pc = c % 12;
            int idx = -1;
            for (int k = 0; k < 7; ++k)
                if (scale[k] == pc) idx = k;
            if (idx < 0) continue;
            // count scale steps between c and n
            int steps = 0;
            for (int x = c + 1; x <= n; ++x)
                for (int k = 0; k < 7; ++k)
                    if (scale[k] == x % 12) ++steps;
            if (steps == 2) return c;
        }
        return n - 3;
    };
    auto playMelody = [&](uint32_t firstBar, int ch, int transpose, int vel, bool harmony) {
        for (size_t b = 0; b < melody.size(); ++b) {
            uint32_t t = (firstBar + (uint32_t)b) * BAR;
            for (auto [n, len] : melody[b]) {
                if (n) {
                    int note = harmony ? thirdBelow(n) : n;
                    m.note(ch, t, len * S - 3, note + transpose, vel);
                }
                t += len * S;
            }
        }
    };

    const int rootsA[8] = {E, E, E, E, C, C, D, D};
    const Riff* riffsA[8] = {&riffA, &riffA, &riffA, &riffA2, &riffA, &riffA, &riffA, &riffT};
    uint32_t bar = 0;

    // Intro (4 bars): guitar alone, then the band.
    for (int i = 0; i < 4; ++i) {
        const Riff& r = (i == 3) ? riffA2 : riffA;
        riff(bar + i, r, E, i >= 2, i >= 2);
        if (i < 2) {
            for (int s = 0; s < 16; s += 2) m.note(DRUMS, (bar + i) * BAR + s * S, 5, HAT, s % 4 == 0 ? 80 : 58);
        } else {
            drumsRock(bar + i, r, false, false, false);
        }
    }
    fill(bar + 3, false);
    bar += 4;

    // A (8 bars)
    for (int i = 0; i < 8; ++i) {
        riff(bar + i, *riffsA[i], rootsA[i], true, true);
        drumsRock(bar + i, *riffsA[i], false, i % 4 == 0, false);
    }
    fill(bar + 7, true);
    bar += 8;

    // B (8 bars): lead melody over the riff.
    for (int i = 0; i < 8; ++i) {
        riff(bar + i, *riffsA[i], rootsA[i], true, true);
        drumsRock(bar + i, *riffsA[i], true, i % 4 == 0, false);
    }
    playMelody(bar, LEAD, 0, 104, false);
    fill(bar + 7, false);
    bar += 8;

    // C (8 bars): half-time breakdown with strings.
    {
        const int roots[4] = {E, C, D, B};
        const int chords[4][3] = {{64, 67, 71}, {60, 64, 67}, {62, 66, 69}, {59, 63, 66}};
        const int leadNotes[4] = {71, 72, 69, 75};
        for (int k = 0; k < 4; ++k) {
            uint32_t t = (bar + k * 2) * BAR;
            int root = roots[k] < 38 ? roots[k] + 12 : roots[k];
            m.note(GTR_L, t, 2 * BAR - 6, root, 110);
            m.note(GTR_L, t, 2 * BAR - 6, root + 7, 104);
            m.note(GTR_R, t + 1, 2 * BAR - 6, root + 12, 96);
            m.note(GTR_R, t + 1, 2 * BAR - 6, root + 7, 96);
            m.note(BASS, t, 2 * BAR - 6, roots[k] - 12, 110);
            for (int n : chords[k]) m.note(PAD, t, 2 * BAR - 4, n, 92);
            m.note(LEAD, t + BAR / 2, BAR + BAR / 2 - 6, leadNotes[k], 88);
            for (int bb = 0; bb < 2; ++bb) {
                uint32_t t1 = t + bb * BAR;
                m.note(DRUMS, t1, 5, KICK, 110);
                m.note(DRUMS, t1 + 10 * S, 5, KICK, 96);
                m.note(DRUMS, t1 + 8 * S, 5, SNARE, 120);
                for (int s = 0; s < 16; s += 4) m.note(DRUMS, t1 + s * S, 5, HAT_OPEN, s == 0 ? 80 : 62);
            }
            m.note(DRUMS, t, 5, CRASH, 100);
        }
        // little bend on the last lead note for tension
        uint32_t tb = (bar + 7) * BAR;
        m.bend(LEAD, tb, 128);
        for (int k = 1; k <= 6; ++k) m.bend(LEAD, tb + k * 10, 128 + k * 10);
        m.bend(LEAD, tb + BAR - 4, 128);
        fill(bar + 7, true);
    }
    bar += 8;

    // A' (8 bars): double kick in the second half.
    for (int i = 0; i < 8; ++i) {
        riff(bar + i, *riffsA[i], rootsA[i], true, true);
        drumsRock(bar + i, *riffsA[i], false, i % 4 == 0, i >= 4);
    }
    fill(bar + 7, true);
    bar += 8;

    // B' (8 bars): melody an octave up with harmony.
    for (int i = 0; i < 8; ++i) {
        riff(bar + i, *riffsA[i], rootsA[i], true, true);
        drumsRock(bar + i, *riffsA[i], true, i % 2 == 0, false);
    }
    playMelody(bar, LEAD, 0, 108, false);
    playMelody(bar, HARM, 0, 96, true);
    bar += 8;

    // Turnaround (4 bars) back into the intro.
    for (int i = 0; i < 2; ++i) {
        riff(bar + i, riffA, E, true, true);
        drumsRock(bar + i, riffA, false, true, false);
    }
    riff(bar + 2, riffT, C, true, true);
    drumsRock(bar + 2, riffT, false, true, false);
    {
        uint32_t t = (bar + 3) * BAR;
        m.note(GTR_L, t, BAR - 6, D, 112);
        m.note(GTR_L, t, BAR - 6, D + 7, 104);
        m.note(GTR_R, t + 1, BAR - 6, D + 12, 98);
        m.note(BASS, t, BAR - 6, D - 12, 112);
        m.note(DRUMS, t, 5, CRASH, 110);
        for (int s = 0; s < 16; ++s) m.note(DRUMS, t + s * S, 4, SNARE, 60 + s * 4);
    }
    bar += 4;
    return m.build(bar * BAR);
}

// ---------------------------------------------------------------------------
// D_MAP02 — dark synth groove in D minor, 100 BPM (16th = 21, bar = 336).

std::vector<uint8_t> songMap02() {
    MusWriter m(1.10);
    const uint32_t S = 21, BAR = 16 * S;
    enum { BASS = 0, PAD = 1, ARP = 2, CHOIR = 3, STR = 4 };
    m.setup(BASS, 38, 108, 64, 20);
    m.setup(PAD, 89, 88, 64, 100);
    m.setup(ARP, 11, 82, 38, 80);
    m.setup(CHOIR, 52, 96, 86, 100);
    m.setup(STR, 50, 84, 70, 90);
    m.setup(DRUMS, 0, 104, 64, 40);

    struct Chord {
        int root;
        int tones[3];
    };
    const Chord Dm = {38, {62, 65, 69}}, Bb = {34, {58, 62, 65}}, Gm = {31, {55, 58, 62}},
                A = {33, {57, 61, 64}}, Cc = {36, {60, 64, 67}};
    const Chord prog[4] = {Dm, Bb, Gm, A};
    const Chord progC[8] = {Bb, Cc, Dm, Dm, Gm, A, Dm, A};

    auto pad = [&](uint32_t bar, const Chord& c) {
        for (int n : c.tones) m.note(PAD, bar * BAR, BAR - 4, n, 84);
    };
    auto arp = [&](uint32_t bar, const Chord& c) {
        const int seq[16] = {0, 1, 2, 3, 2, 1, 0, 1, 2, 3, 4, 3, 2, 1, 2, 3};
        int tones[5] = {c.tones[0] + 12, c.tones[1] + 12, c.tones[2] + 12, c.tones[0] + 24, c.tones[1] + 24};
        for (int s = 0; s < 16; ++s)
            m.note(ARP, bar * BAR + s * S, S * 2, tones[seq[s]], s % 4 == 0 ? 86 : 66);
    };
    auto bass = [&](uint32_t bar, const Chord& c) {
        const int steps[7] = {0, 3, 6, 8, 10, 12, 14};
        for (int s : steps) {
            int n = c.root + ((s == 6 || s == 14) ? 12 : 0);
            m.note(BASS, bar * BAR + s * S, s == 8 ? S * 2 - 2 : S - 3, n, s == 0 ? 120 : 100);
        }
    };
    auto drumsA = [&](uint32_t bar, bool crash) {
        uint32_t t0 = bar * BAR;
        for (int s = 0; s < 16; ++s) {
            uint32_t t = t0 + s * S;
            if (s == 0 || s == 7 || s == 10) m.note(DRUMS, t, 5, KICK, 112);
            if (s == 4 || s == 12) {
                m.note(DRUMS, t, 5, CLAP, 104);
                m.note(DRUMS, t, 5, SNARE, 64);
            }
            if (s == 14) m.note(DRUMS, t, 5, HAT_OPEN, 70);
            else m.note(DRUMS, t, 5, HAT, s % 4 == 0 ? 70 : (s % 2 ? 40 : 54));
        }
        if (crash) m.note(DRUMS, t0, 5, CRASH, 96);
    };
    auto drumsC = [&](uint32_t bar) {
        uint32_t t0 = bar * BAR;
        for (int s = 0; s < 16; ++s) {
            uint32_t t = t0 + s * S;
            if (s == 0 || s == 8) m.note(DRUMS, t, 5, KICK, 114);
            if (s == 3 || s == 11) m.note(DRUMS, t, 5, TOM_FLOOR, 100);
            if (s == 6 || s == 14) m.note(DRUMS, t, 5, TOM_LOW, 92);
            if (s == 4 || s == 12) m.note(DRUMS, t, 5, CLAP, 100);
            m.note(DRUMS, t, 5, SHAKER, s % 2 ? 40 : 58);
        }
    };

    using Mel = std::vector<std::pair<int, int>>;
    const std::vector<Mel> choir = {
        {{69, 8}, {70, 4}, {69, 4}}, {{65, 12}, {62, 4}}, {{67, 8}, {69, 4}, {70, 4}}, {{69, 16}},
        {{74, 8}, {72, 4}, {70, 4}}, {{69, 8}, {65, 8}}, {{67, 6}, {65, 2}, {64, 8}}, {{61, 16}},
    };
    const int strLine[8] = {74, 76, 77, 74, 70, 73, 74, 73};

    uint32_t bar = 0;
    // Intro (4): pad + arp
    for (int i = 0; i < 4; ++i) {
        pad(bar + i, prog[i % 4]);
        arp(bar + i, prog[i % 4]);
    }
    m.note(DRUMS, 0, 5, CRASH, 70);
    bar += 4;
    // A (8): + bass + drums
    for (int i = 0; i < 8; ++i) {
        pad(bar + i, prog[i % 4]);
        arp(bar + i, prog[i % 4]);
        bass(bar + i, prog[i % 4]);
        drumsA(bar + i, i == 0);
    }
    bar += 8;
    // B (8): + choir melody
    for (int i = 0; i < 8; ++i) {
        pad(bar + i, prog[i % 4]);
        arp(bar + i, prog[i % 4]);
        bass(bar + i, prog[i % 4]);
        drumsA(bar + i, i == 0 || i == 4);
        uint32_t t = (bar + i) * BAR;
        for (auto [n, len] : choir[i]) {
            m.note(CHOIR, t, len * S - 4, n, 100);
            t += len * S;
        }
    }
    bar += 8;
    // C (8): new progression, toms, strings line
    for (int i = 0; i < 8; ++i) {
        pad(bar + i, progC[i]);
        arp(bar + i, progC[i]);
        bass(bar + i, progC[i]);
        drumsC(bar + i);
        m.note(STR, (bar + i) * BAR, BAR - 6, strLine[i], 96);
        m.note(STR, (bar + i) * BAR, BAR - 6, strLine[i] - 12, 80);
    }
    m.note(DRUMS, bar * BAR, 5, CRASH, 100);
    bar += 8;
    // A' (4): groove, thinning out into the loop.
    for (int i = 0; i < 4; ++i) {
        pad(bar + i, prog[i % 4]);
        arp(bar + i, prog[i % 4]);
        bass(bar + i, prog[i % 4]);
        drumsA(bar + i, i == 0);
    }
    bar += 4;
    return m.build(bar * BAR);
}

// ---------------------------------------------------------------------------
// D_MAP03 — horror theme in A minor / Phrygian, 84 BPM (16th = 25, bar = 400).
// Intro (drone, warped music box, distant hits) -> build (heartbeat, tremolo
// strings, timpani) -> driving middle (tritone bass ostinato, guitar stabs,
// drums) -> breakdown back to the drone, which loops into the intro.

std::vector<uint8_t> songMap03() {
    MusWriter m(1.05);
    const uint32_t S = 25, BAR = 16 * S;
    enum { DRONE = 0, STR = 1, MBOX = 2, CHOIR = 3, BASS = 4, GTR = 5, TIMP = 6, TREM = 7 };
    m.setup(DRONE, 89, 100, 64, 110);
    m.setup(STR, 49, 84, 44, 100);
    m.setup(MBOX, 10, 92, 84, 115);
    m.setup(CHOIR, 53, 86, 72, 120);
    m.setup(BASS, 38, 104, 64, 30);
    m.setup(GTR, 30, 82, 40, 40);
    m.setup(TIMP, 47, 108, 64, 80);
    m.setup(TREM, 44, 80, 90, 100);
    m.setup(DRUMS, 0, 106, 64, 60);
    const int CHINA = 52, SPLASH = 55;

    struct Chord {
        int root;       // bass register
        int tones[4];   // voicing (0 = unused)
    };
    const Chord Am = {33, {57, 60, 64, 0}}, Bb = {34, {58, 62, 65, 0}}, Fsd = {30, {54, 57, 60, 63}},
                E9 = {28, {56, 59, 62, 65}}, Eb = {39, {55, 58, 63, 0}};
    const Chord* slow[4] = {&Am, &Bb, &Fsd, &E9};  // 2 bars each
    const Chord* drive[8] = {&Am, &Am, &Bb, &Bb, &Am, &Am, &Eb, &E9};

    auto chordNotes = [&](int ch, uint32_t t, uint32_t dur, const Chord& c, int vel, int shift) {
        for (int n : c.tones)
            if (n) m.note(ch, t, dur, n + shift, vel);
    };
    auto heavyHit = [&](uint32_t t, int vel) {
        m.note(DRUMS, t, 5, KICK, vel);
        m.note(DRUMS, t, 5, TOM_FLOOR, vel);
        m.note(DRUMS, t, 5, CHINA, vel - 10);
    };
    auto heartbeat = [&](uint32_t bar, int vel) {
        for (int beat : {0, 2}) {
            uint32_t t = bar * BAR + beat * 4 * S;
            m.note(DRUMS, t, 5, KICK, vel);
            m.note(DRUMS, t + 2 * S, 5, KICK, vel - 26);
        }
    };
    // Music-box motif (MIDI note, length in 8ths): two bars.
    using Mel = std::vector<std::pair<int, int>>;
    const Mel motif = {{88, 2}, {84, 2}, {81, 2}, {83, 1}, {84, 1}, {87, 2}, {88, 2}, {84, 2}, {83, 1}, {80, 1}};
    // wrongness: 0 = in tune, 1 = wobbling, 2 = wrong notes + winding-down sag
    auto musicBox = [&](uint32_t bar, int wrong, int vel, int octave) {
        uint32_t t = bar * BAR;
        for (size_t i = 0; i < motif.size(); ++i) {
            int n = motif[i].first + octave * 12;
            if (wrong == 2 && (i == 1 || i == 7)) n += 1;  // a semitone off
            uint32_t len = motif[i].second * 2 * S;
            m.note(MBOX, t, len - 6, n, vel - (int)i);
            if (wrong == 1) m.bend(MBOX, t, (i % 2) ? 124 : 132);
            t += len;
        }
        if (wrong == 2) {  // pitch sags like a spring running out
            for (int k = 0; k <= 16; ++k) m.bend(MBOX, bar * BAR + k * 2 * S, 128 - k);
        }
        m.bend(MBOX, (bar + 2) * BAR - 2, 128);
    };
    const int bassPat[16] = {0, 0, 12, 0, 1, 0, 7, 0, 0, 0, 12, 0, 6, 0, 7, 1};  // b2 and tritone colours

    uint32_t bar = 0;
    // --- Intro (8 bars) ---
    for (int i = 0; i < 4; ++i) {
        const Chord& c = *slow[i];
        uint32_t t = (bar + i * 2) * BAR;
        m.note(DRONE, t, 2 * BAR - 8, c.root + 12, 96);
        m.note(DRONE, t, 2 * BAR - 8, c.root + 19, 84);
        if (i >= 1) chordNotes(CHOIR, t, 2 * BAR - 20, c, 72, 0);
    }
    heavyHit(0, 112);
    heavyHit(4 * BAR, 100);
    for (int k = 0; k < 8; ++k) m.note(TIMP, 6 * BAR + 12 * S + k * 12, 10, 40, 50 + k * 8);  // roll into the build
    musicBox(2, 0, 96, 0);
    musicBox(4, 1, 92, 0);
    musicBox(6, 2, 90, 0);
    bar += 8;

    // --- Build (8 bars) ---
    for (int i = 0; i < 4; ++i) {
        const Chord& c = *slow[i];
        uint32_t t = (bar + i * 2) * BAR;
        m.note(DRONE, t, 2 * BAR - 8, c.root + 12, 100);
        chordNotes(TREM, t, 2 * BAR - 10, c, 84, 0);
        chordNotes(CHOIR, t, 2 * BAR - 20, c, 80, 12);
        for (int b = 0; b < 2; ++b) {
            heartbeat(bar + i * 2 + b, 92 + i * 4);
            m.note(TIMP, (bar + i * 2 + b) * BAR, 2 * S, c.root + 12, 100);
        }
    }
    musicBox(bar + 2, 1, 84, -1);
    musicBox(bar + 4, 2, 82, -1);
    {  // crescendo into the driving section: snare roll and toms
        uint32_t t = (bar + 7) * BAR;
        for (int s = 0; s < 16; ++s) m.note(DRUMS, t + s * S, 5, SNARE, 50 + s * 4);
        const int toms[4] = {TOM_HI, TOM_MID, TOM_LOW, TOM_FLOOR};
        for (int k = 0; k < 4; ++k) m.note(DRUMS, t + (12 + k) * S, 5, toms[k], 104);
    }
    bar += 8;

    // --- Driving middle (12 bars) ---
    for (int i = 0; i < 12; ++i) {
        const Chord& c = *drive[i % 8];
        uint32_t t0 = (bar + i) * BAR;
        for (int s = 0; s < 16; ++s) {
            int n = c.root + bassPat[s];
            m.note(BASS, t0 + s * S, S - 4, n, s % 4 == 0 ? 118 : 96);
        }
        // guitar: power-chord stabs on 1 and the "and" of 2, a held chord on beat 4
        for (int s : {0, 6}) {
            m.note(GTR, t0 + s * S, 2 * S - 4, c.root + 12, 110);
            m.note(GTR, t0 + s * S, 2 * S - 4, c.root + 19, 104);
        }
        m.note(GTR, t0 + 12 * S, 4 * S - 6, c.root + 13, 96);  // b2 rub
        m.note(GTR, t0 + 12 * S, 4 * S - 6, c.root + 19, 90);
        chordNotes(STR, t0, BAR - 10, c, 84, 0);
        if (i % 2 == 0) m.note(CHOIR, t0, 2 * BAR - 20, c.tones[2] + 12, 88);
        // drums: syncopated kick, backbeat, eighth hats, fills every 4 bars
        for (int s = 0; s < 16; ++s) {
            uint32_t t = t0 + s * S;
            if (s == 0 || s == 6 || s == 8 || s == 14) m.note(DRUMS, t, 5, KICK, 112);
            if (s == 4 || s == 12) m.note(DRUMS, t, 5, SNARE, 116);
            if (s % 2 == 0) m.note(DRUMS, t, 5, s % 4 == 0 ? RIDE : HAT, s % 4 == 0 ? 84 : 64);
        }
        if (i % 4 == 0) m.note(DRUMS, t0, 5, CRASH, 108);
        if (i % 4 == 3) {
            const int toms[6] = {TOM_HI, TOM_HI, TOM_MID, TOM_MID, TOM_LOW, TOM_FLOOR};
            for (int k = 0; k < 6; ++k) m.note(DRUMS, t0 + (10 + k) * S, 5, toms[k], 98 + k * 3);
        }
    }
    musicBox(bar + 8, 1, 78, 1);  // eerie, high, over the last four bars
    musicBox(bar + 10, 2, 78, 1);
    bar += 12;

    // --- Breakdown (8 bars): back to the drone, the heartbeat fading out ---
    heavyHit(bar * BAR, 116);
    m.note(DRUMS, bar * BAR, 5, SPLASH, 90);
    for (int i = 0; i < 4; ++i) {
        const Chord& c = *slow[i];
        uint32_t t = (bar + i * 2) * BAR;
        m.note(DRONE, t, 2 * BAR - 8, c.root + 12, 96);
        m.note(DRONE, t, 2 * BAR - 8, c.root + 19, 80);
        chordNotes(CHOIR, t, 2 * BAR - 20, c, 70 - i * 6, 0);
        if (i < 3) {
            heartbeat(bar + i * 2, 84 - i * 14);
            heartbeat(bar + i * 2 + 1, 78 - i * 14);
        }
    }
    musicBox(bar + 2, 2, 86, 0);
    musicBox(bar + 4, 2, 76, 0);
    m.note(TIMP, (bar + 7) * BAR, 4 * S, 40, 90);
    bar += 8;
    return m.build(bar * BAR);
}

// ---------------------------------------------------------------------------
// D_INTRO — moody title theme in C minor, 70 BPM (beat = 120, bar = 480).

std::vector<uint8_t> songIntro() {
    MusWriter m(1.10);
    const uint32_t Q = 120, BAR = 4 * Q;
    enum { PAD = 0, BELL = 1, DRONE = 2, STR = 3, TIMP = 4 };
    m.setup(PAD, 89, 96, 64, 110);
    m.setup(BELL, 14, 80, 44, 110);
    m.setup(DRONE, 43, 100, 64, 70);
    m.setup(STR, 49, 88, 86, 100);
    m.setup(TIMP, 47, 104, 64, 60);
    m.setup(DRUMS, 0, 90, 64, 90);

    struct Chord {
        int bass, timp;
        int tones[3];
    };
    const Chord Cm = {36, 36, {60, 63, 67}}, Ab = {32, 44, {56, 60, 63}}, Fm = {29, 41, {53, 56, 60}},
                G = {31, 43, {55, 59, 62}}, Gs = {31, 43, {55, 60, 62}};
    const Chord prog[12] = {Cm, Cm, Ab, Ab, Fm, Fm, G, G, Cm, Ab, Fm, G};
    // bell melody: (bar, beat, note, beats)
    struct N {
        int bar, beat, note, len;
    };
    const N bells[] = {{0, 0, 79, 2}, {0, 2, 75, 2}, {1, 0, 74, 4}, {2, 0, 72, 2}, {2, 2, 75, 2},
                       {3, 0, 67, 4}, {4, 0, 77, 2}, {4, 2, 80, 2}, {5, 0, 79, 4}, {6, 0, 74, 2},
                       {6, 2, 71, 2}, {7, 0, 67, 4}, {8, 0, 84, 2}, {8, 2, 79, 2}, {9, 0, 80, 4},
                       {10, 0, 77, 4}, {11, 0, 74, 2}, {11, 2, 71, 2}};
    const int strLine[12] = {0, 0, 0, 0, 72, 68, 71, 74, 75, 72, 68, 71};

    for (int b = 0; b < 12; ++b) {
        const Chord& c = (b == 11) ? Gs : prog[b];
        uint32_t t = b * BAR;
        for (int n : c.tones) m.note(PAD, t, BAR - 4, n, 90);
        if (b == 11) {  // suspension resolves to the leading tone
            m.note(PAD, t + 2 * Q, 2 * Q - 4, 59, 86);
        }
        if (b % 2 == 0 || b >= 8) m.note(DRONE, t, (b >= 8 ? BAR : 2 * BAR) - 6, c.bass, 100);
        if (strLine[b]) m.note(STR, t, BAR - 6, strLine[b], 92);
        if (b % 2 == 0) m.note(TIMP, t, Q, c.timp, 110);
    }
    for (const N& n : bells) m.note(BELL, n.bar * BAR + n.beat * Q, n.len * Q - 10, n.note, 96);
    // timpani rolls leading into the phrase starts
    for (int rb : {7, 11}) {
        uint32_t t = rb * BAR + 3 * Q;
        for (int k = 0; k < 8; ++k) m.note(TIMP, t + k * 15, 12, 43, 60 + k * 7);
    }
    for (int b : {0, 4, 8}) m.note(DRUMS, b * BAR, 5, CRASH, 64);
    m.note(DRUMS, 3 * BAR + 3 * Q, 5, TOM_FLOOR, 84);
    m.note(DRUMS, 9 * BAR + 3 * Q, 5, TOM_FLOOR, 84);
    return m.build(12 * BAR);
}

// ---------------------------------------------------------------------------
// D_INTER — calm intermission loop in F major, 84 BPM (16th = 25, bar = 400).

std::vector<uint8_t> songInter() {
    MusWriter m(1.12);
    const uint32_t S = 25, BAR = 16 * S;
    enum { EP = 0, BASS = 1, FLUTE = 2 };
    m.setup(EP, 4, 92, 50, 80);
    m.setup(BASS, 35, 104, 64, 40);
    m.setup(FLUTE, 73, 90, 82, 100);
    m.setup(DRUMS, 0, 84, 64, 50);

    struct Chord {
        int root;
        int tones[3];
    };
    const Chord prog[8] = {{41, {57, 60, 64}}, {40, {55, 59, 62}}, {38, {53, 57, 60}}, {36, {52, 55, 59}},
                           {34, {57, 62, 65}}, {33, {55, 60, 64}}, {31, {53, 58, 62}}, {36, {58, 60, 65}}};
    // F major scale membership for passing notes
    auto inKey = [](int n) {
        const bool k[12] = {true, false, true, false, true, true, false, true, false, true, true, false};
        return k[((n % 12) + 12) % 12];  // C D E F G A Bb -> pcs 0 2 4 5 7 9 10
    };
    using Mel = std::vector<std::pair<int, int>>;
    const std::vector<Mel> flute = {
        {{0, 4}, {72, 4}, {76, 4}, {77, 4}}, {{79, 8}, {76, 4}, {74, 4}}, {{77, 6}, {76, 2}, {74, 4}, {72, 4}},
        {{76, 12}, {0, 4}},                  {{74, 4}, {77, 4}, {81, 8}}, {{79, 6}, {77, 2}, {76, 8}},
        {{74, 4}, {77, 4}, {82, 4}, {81, 4}}, {{79, 12}, {0, 4}},
    };

    for (int b = 0; b < 8; ++b) {
        const Chord& c = prog[b];
        const Chord& nx = prog[(b + 1) % 8];
        uint32_t t = b * BAR;
        // electric piano comping: beat 1 and the "and" of 2
        for (int n : c.tones) {
            m.note(EP, t, 6 * S, n, 84);
            m.note(EP, t + 6 * S, 9 * S, n, 74);
        }
        // bass: root, fifth, approach note into the next root
        m.note(BASS, t, 8 * S - 3, c.root, 104);
        m.note(BASS, t + 8 * S, 4 * S - 3, c.root + 7, 92);
        int ap = nx.root + 1;
        if (!inKey(ap)) ap = nx.root + 2;
        m.note(BASS, t + 12 * S, 4 * S - 3, ap, 88);
        // flute
        uint32_t tf = t;
        for (auto [n, len] : flute[b]) {
            if (n) m.note(FLUTE, tf, len * S - 4, n, 92);
            tf += len * S;
        }
        // light drums
        for (int s = 0; s < 16; ++s) {
            uint32_t td = t + s * S;
            if (s == 0 || s == 10) m.note(DRUMS, td, 5, KICK, 82);
            if (s == 4 || s == 12) m.note(DRUMS, td, 5, RIM, 76);
            if (s % 2 == 0) m.note(DRUMS, td, 5, HAT, s % 4 == 0 ? 52 : 40);
            else m.note(DRUMS, td, 5, SHAKER, 30);
        }
    }
    return m.build(8 * BAR);
}

}  // namespace

void genMusic(WadWriter& w) {
    w.add("D_INTRO", songIntro());
    w.add("D_MAP01", songMap01());
    w.add("D_MAP02", songMap02());
    w.add("D_MAP03", songMap03());
    w.add("D_INTER", songInter());
}
