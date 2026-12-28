// musrender: offline test tool for the music synthesizer and sound lumps.
//
//   musrender <wad> <LUMP> <out.wav> [seconds]   render a MUS lump (looped) or dump a DS* sound
//   musrender <wad> ALL                          statistics for every sound and music lump
//   musrender <wad> PATCHES                      loudness of every GM program (balance check)
//
// Prints peak / RMS per window and flags NaNs, clipping and long silences.
// Never plays audio.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../src/common/wad.h"
#include "../../src/engine/music.h"

namespace {

const int RATE = 44100;

bool writeWav(const std::string& path, const std::vector<int16_t>& s, int channels, int rate) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    uint32_t bytes = (uint32_t)(s.size() * 2);
    fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16((uint16_t)channels);
    u32((uint32_t)rate);
    u32((uint32_t)(rate * channels * 2));
    u16((uint16_t)(channels * 2));
    u16(16);
    fwrite("data", 1, 4, f);
    u32(bytes);
    fwrite(s.data(), 2, s.size(), f);
    fclose(f);
    return true;
}

struct MusInfo {
    bool ok = false;
    std::string error;
    uint32_t ticks = 0;
    int events[8] = {0};
    int channelsUsed = 0;
    int primary = 0, instruments = 0;
    size_t scoreLen = 0;
    int maxPolyphony = 0;
};

// Independent MUS parser used to validate generated lumps.
MusInfo parseMus(const std::vector<uint8_t>& d) {
    MusInfo mi;
    if (d.size() < 16 || memcmp(d.data(), "MUS\x1A", 4) != 0) {
        mi.error = "bad header";
        return mi;
    }
    size_t len = rdu16(&d[4]), st = rdu16(&d[6]);
    mi.primary = rdu16(&d[8]);
    mi.instruments = rdu16(&d[12]);
    mi.scoreLen = len;
    if (st != 16 + 2 * (size_t)mi.instruments) {
        mi.error = "scoreStart mismatch";
        return mi;
    }
    if (st + len > d.size()) {
        mi.error = "score runs past lump end";
        return mi;
    }
    size_t p = st, e = st + len;
    unsigned used = 0;
    int on[16][128];
    memset(on, 0, sizeof(on));
    int poly = 0;
    bool ended = false;
    while (p < e) {
        uint8_t b = d[p++];
        int type = (b >> 4) & 7, ch = b & 15;
        used |= 1u << ch;
        mi.events[type]++;
        auto need = [&](size_t n) {
            if (p + n > e) {
                mi.error = "truncated event";
                return false;
            }
            return true;
        };
        switch (type) {
            case 0:
                if (!need(1)) return mi;
                if (on[ch][d[p] & 127]) {
                    on[ch][d[p] & 127]--;
                    poly--;
                }
                p++;
                break;
            case 1: {
                if (!need(1)) return mi;
                uint8_t n = d[p++];
                if (n & 0x80) {
                    if (!need(1)) return mi;
                    p++;
                }
                on[ch][n & 127]++;
                poly++;
                if (poly > mi.maxPolyphony) mi.maxPolyphony = poly;
                break;
            }
            case 2:
            case 3:
                if (!need(1)) return mi;
                p++;
                break;
            case 4:
                if (!need(2)) return mi;
                p += 2;
                break;
            case 5:
                break;
            case 6:
                ended = true;
                break;
            default:
                mi.error = "unknown event type 7";
                return mi;
        }
        if (ended) break;
        if (b & 0x80) {
            uint32_t delay = 0;
            uint8_t x;
            do {
                if (!need(1)) return mi;
                x = d[p++];
                delay = (delay << 7) | (x & 0x7F);
            } while (x & 0x80);
            mi.ticks += delay;
        }
    }
    if (!ended) {
        mi.error = "no score-end event";
        return mi;
    }
    if (p != e) {
        mi.error = "data after score end";
        return mi;
    }
    for (int c = 0; c < 16; ++c)
        if (used & (1u << c)) mi.channelsUsed++;
    int hanging = 0;
    for (auto& c : on)
        for (int n : c) hanging += n;
    if (hanging) {
        mi.error = std::to_string(hanging) + " notes never released";
        return mi;
    }
    mi.ok = true;
    return mi;
}

struct Stats {
    double peak = 0, rms = 0;
    bool nan = false;
    double longestSilence = 0;
    int clipped = 0;
};

// Renders `seconds` of a song; optionally prints per-window statistics.
Stats renderSong(const std::vector<uint8_t>& mus, double seconds, std::vector<int16_t>* pcm, bool verbose,
                 float volume = 0.6f) {
    MusicSynth s(RATE);
    s.setVolume(volume);
    Stats st;
    if (!s.play(mus, true)) {
        printf("  synth rejected the lump\n");
        st.nan = true;
        return st;
    }
    const int block = 512;
    const int window = RATE * 5;
    std::vector<float> buf(block * 2);
    long total = (long)(seconds * RATE), done = 0;
    double wPeak = 0, wSum = 0, sum = 0;
    long wCount = 0, silentRun = 0;
    while (done < total) {
        int n = (int)std::min<long>(block, total - done);
        std::fill(buf.begin(), buf.end(), 0.0f);
        s.render(buf.data(), n);
        for (int i = 0; i < n * 2; ++i) {
            float x = buf[i];
            if (!std::isfinite(x)) {
                st.nan = true;
                x = 0;
            }
            double a = std::fabs(x);
            if (a > 1.0) st.clipped++;
            st.peak = std::max(st.peak, a);
            wPeak = std::max(wPeak, a);
            wSum += x * x;
            sum += x * x;
            if (pcm) pcm->push_back((int16_t)std::lround(std::max(-1.0f, std::min(1.0f, x)) * 32767.0f));
        }
        for (int i = 0; i < n; ++i) {
            if (std::fabs(buf[2 * i]) < 1e-3 && std::fabs(buf[2 * i + 1]) < 1e-3) {
                ++silentRun;
                st.longestSilence = std::max(st.longestSilence, silentRun / (double)RATE);
            } else {
                silentRun = 0;
            }
        }
        wCount += n;
        done += n;
        if (wCount >= window || done == total) {
            if (verbose)
                printf("  %6.1fs  peak %.3f  rms %.3f\n", done / (double)RATE, wPeak, std::sqrt(wSum / (2.0 * wCount)));
            wPeak = wSum = 0;
            wCount = 0;
        }
    }
    st.rms = std::sqrt(sum / (2.0 * std::max(1L, total)));
    return st;
}

bool isSound(const std::vector<uint8_t>& d) { return d.size() >= 8 && rdu16(&d[0]) == 3; }

void soundStats(const std::string& name, const std::vector<uint8_t>& d, std::vector<int16_t>* pcm, int* rateOut) {
    int rate = rdu16(&d[2]);
    uint32_t count = (uint32_t)rd32(&d[4]);
    bool sizeOk = count + 8 == d.size();
    bool padOk = true;
    if (count >= 32) {
        for (int i = 0; i < 16; ++i) padOk &= d[8 + i] == 128 && d[8 + count - 1 - i] == 128;
    }
    size_t first = count >= 32 ? 24 : 8, last = count >= 32 ? 8 + count - 16 : 8 + count;
    double peak = 0, sum = 0;
    for (size_t i = first; i < last && i < d.size(); ++i) {
        double x = (d[i] - 128) / 127.0;
        peak = std::max(peak, std::fabs(x));
        sum += x * x;
        if (pcm) pcm->push_back((int16_t)std::lround(x * 32767.0));
    }
    size_t n = last > first ? last - first : 0;
    printf("%-9s %5d Hz %6.3f s  peak %.2f  rms %.3f  %s%s\n", name.c_str(), rate, n / (double)rate, peak,
           std::sqrt(sum / std::max<size_t>(1, n)), sizeOk ? "" : "[SIZE MISMATCH] ", padOk ? "" : "[BAD PAD]");
    if (rateOut) *rateOut = rate;
}

// Builds a tiny MUS lump that plays one note on `program` (or a drum note).
std::vector<uint8_t> testNote(int program, int note, bool drum, int ticks) {
    std::vector<uint8_t> s;
    int ch = drum ? 15 : 0;
    s.push_back((uint8_t)(0x40 | ch));  // controller
    s.push_back(0);
    s.push_back((uint8_t)program);
    s.push_back((uint8_t)(0x40 | ch));
    s.push_back(3);
    s.push_back(127);
    s.push_back((uint8_t)(0x80 | 0x10 | ch));  // play note, last
    s.push_back((uint8_t)(0x80 | note));
    s.push_back(110);
    s.push_back((uint8_t)(0x80 | (ticks >> 7)));
    s.push_back((uint8_t)(ticks & 0x7F));
    s.push_back((uint8_t)(0x80 | 0x00 | ch));  // release, last
    s.push_back((uint8_t)note);
    s.push_back(70);  // let the tail ring for 0.5 s
    s.push_back(0x60);  // score end
    std::vector<uint8_t> d = {'M', 'U', 'S', 0x1A};
    auto u16 = [&](int v) {
        d.push_back((uint8_t)(v & 0xFF));
        d.push_back((uint8_t)(v >> 8));
    };
    u16((int)s.size());
    u16(16);
    u16(1);
    u16(0);
    u16(0);
    u16(0);
    d.insert(d.end(), s.begin(), s.end());
    return d;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr,
                "usage: musrender <wad> <LUMP> <out.wav> [seconds]\n"
                "       musrender <wad> ALL\n"
                "       musrender <wad> PATCHES\n");
        return 1;
    }
    WadSystem wad;
    std::string err;
    if (!wad.addFile(argv[1], err)) {
        fprintf(stderr, "musrender: %s\n", err.c_str());
        return 1;
    }
    std::string lump = toLumpName(argv[2]);

    if (lump == "PATCHES") {
        printf("program  peak   rms (C4, 1 s note at velocity 110, volume 1.0)\n");
        for (int p = 0; p < 128; ++p) {
            Stats st = renderSong(testNote(p, 60, false, 140), 1.5, nullptr, false, 1.0f);
            printf("%3d     %.3f  %.3f%s\n", p, st.peak, st.rms, st.nan ? "  NaN!" : "");
        }
        const int drums[] = {36, 37, 38, 39, 41, 42, 45, 46, 49, 51, 56, 70};
        for (int n : drums) {
            Stats st = renderSong(testNote(0, n, true, 70), 1.5, nullptr, false, 1.0f);
            printf("drum %2d %.3f  %.3f%s\n", n, st.peak, st.rms, st.nan ? "  NaN!" : "");
        }
        return 0;
    }

    if (lump == "PITCH") {  // tuning check: autocorrelation pitch of single notes
        const int progs[] = {0, 4, 11, 19, 24, 30, 33, 35, 38, 48, 52, 73, 81, 89};
        const int notes[] = {40, 57, 69};
        printf("program  note  expected Hz  measured Hz  cents\n");
        for (int p : progs)
            for (int n : notes) {
                std::vector<int16_t> pcm;
                renderSong(testNote(p, n, false, 140), 0.6, &pcm, false, 1.0f);
                // mono, analysis window 0.15 .. 0.45 s
                size_t a0 = (size_t)(0.15 * RATE), a1 = (size_t)(0.45 * RATE);
                std::vector<double> x;
                for (size_t i = a0; i < a1 && 2 * i < pcm.size(); ++i) x.push_back(pcm[2 * i] + pcm[2 * i + 1]);
                double expect = 440.0 * std::pow(2.0, (n - 69) / 12.0);
                int lo = (int)(RATE / (expect * 1.3)), hi = (int)(RATE / (expect / 1.3));
                double best = -1e30;
                int bestLag = lo;
                std::vector<double> r(hi + 2, 0.0);
                for (int lag = lo - 1; lag <= hi + 1; ++lag) {
                    double acc = 0;
                    for (size_t i = 0; i + lag < x.size(); ++i) acc += x[i] * x[i + lag];
                    r[lag] = acc;
                }
                for (int lag = lo; lag <= hi; ++lag)
                    if (r[lag] > best) { best = r[lag]; bestLag = lag; }
                double y0 = r[bestLag - 1], y1 = r[bestLag], y2 = r[bestLag + 1];
                double den = y0 - 2 * y1 + y2;
                double frac = den != 0 ? 0.5 * (y0 - y2) / den : 0.0;
                double f = RATE / (bestLag + frac);
                printf("%3d      %3d   %9.2f    %9.2f   %+6.1f\n", p, n, expect, f, 1200.0 * std::log2(f / expect));
            }
        return 0;
    }

    if (lump == "ALL") {
        int bad = 0;
        for (int i = 0; i < wad.count(); ++i) {
            const std::string& n = wad.name(i);
            std::vector<uint8_t> d = wad.read(i);
            if (n.compare(0, 2, "DS") == 0 && isSound(d)) {
                soundStats(n, d, nullptr, nullptr);
            } else if (n.compare(0, 2, "D_") == 0) {
                MusInfo mi = parseMus(d);
                if (!mi.ok) {
                    printf("%-9s INVALID MUS: %s\n", n.c_str(), mi.error.c_str());
                    ++bad;
                    continue;
                }
                double dur = mi.ticks / 140.0;
                Stats st = renderSong(d, dur * 1.2 + 2.0, nullptr, false);
                printf("%-9s %6.1f s  %5zu bytes  %2d ch  poly %2d  events on/off/ctl/bend %d/%d/%d/%d  "
                       "peak %.3f rms %.3f  silence %.2fs%s%s\n",
                       n.c_str(), dur, d.size(), mi.channelsUsed, mi.maxPolyphony, mi.events[1], mi.events[0],
                       mi.events[4], mi.events[2], st.peak, st.rms, st.longestSilence, st.nan ? "  NaN!" : "",
                       st.clipped ? "  CLIPPED" : "");
                if (st.nan || st.clipped) ++bad;
            }
        }
        return bad ? 2 : 0;
    }

    if (argc < 4) {
        fprintf(stderr, "musrender: need an output .wav path\n");
        return 1;
    }
    int idx = wad.find(lump);
    if (idx < 0) {
        fprintf(stderr, "musrender: lump %s not found\n", lump.c_str());
        return 1;
    }
    std::vector<uint8_t> d = wad.read(idx);
    std::vector<int16_t> pcm;
    if (d.size() >= 4 && memcmp(d.data(), "MUS\x1A", 4) == 0) {
        MusInfo mi = parseMus(d);
        if (!mi.ok) {
            printf("%s: INVALID MUS: %s\n", lump.c_str(), mi.error.c_str());
            return 2;
        }
        double dur = mi.ticks / 140.0;
        double seconds = argc > 4 ? atof(argv[4]) : dur * 1.5 + 2.0;
        printf("%s: %.1f s song, %zu bytes, %d channels (primary %d), %d instruments, max polyphony %d\n",
               lump.c_str(), dur, d.size(), mi.channelsUsed, mi.primary, mi.instruments, mi.maxPolyphony);
        printf("events: release %d, play %d, bend %d, system %d, controller %d, measure %d\n", mi.events[0],
               mi.events[1], mi.events[2], mi.events[3], mi.events[4], mi.events[5]);
        printf("rendering %.1f s (loops after %.1f s):\n", seconds, dur);
        Stats st = renderSong(d, seconds, &pcm, true);
        printf("overall: peak %.3f  rms %.3f  longest silence %.2f s  %s%s\n", st.peak, st.rms, st.longestSilence,
               st.nan ? "NaN DETECTED" : "no NaN", st.clipped ? "  CLIPPED" : "");
        if (!writeWav(argv[3], pcm, 2, RATE)) return 1;
        return st.nan ? 2 : 0;
    }
    if (isSound(d)) {
        int rate = 11025;
        soundStats(lump, d, &pcm, &rate);
        return writeWav(argv[3], pcm, 1, rate) ? 0 : 1;
    }
    fprintf(stderr, "musrender: %s is neither MUS nor a DMX sound\n", lump.c_str());
    return 1;
}
