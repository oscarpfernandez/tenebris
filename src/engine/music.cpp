// MUS sequencer and software synthesizer.
//
// Sequencer: MUS events at 140 ticks/s (note on/off, pitch bend +-2 semitones,
// controllers, system events, measure end, score end; optional looping).
//
// Synth: a pool of voices, each built from one of a few engines chosen by the
// channel's General MIDI program:
//   Sub    - subtractive: band-limited saw/square/triangle oscillators, sub
//            oscillator, noise, resonant low-pass with envelope, saturation
//   FM     - two-operator FM (pianos, electric piano, bells, mallets)
//   Organ  - additive drawbar organ
//   Pluck  - Karplus-Strong string (guitars, plucked bass, harp), optionally
//            overdriven through a cabinet filter (distortion guitar)
//   Choir  - sawtooths through two formant band-passes
//   Perc   - synthesized drum engine (tone sweep + filtered noise + metallic
//            square cluster + click); used for MUS channel 15 and tuned
//            percussion programs such as timpani
// A small stereo reverb and a peak limiter finish the mix.
#include "music.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int MAX_VOICES = 32;
constexpr int KS_SIZE = 4096;  // power of two
constexpr int KS_MASK = KS_SIZE - 1;
constexpr int BLOCK = 64;
constexpr float PI_F = 3.14159265358979f;
constexpr float TWO_PI_F = 6.28318530717959f;
constexpr int PERCUSSION = 15;

enum class Kind : uint8_t { Sub, FM, Organ, Pluck, Choir, Perc };
enum Wave : uint8_t { W_SAW, W_SQUARE, W_TRI, W_SINE };
enum NoiseMode : uint8_t { N_LP, N_BP, N_HP };

struct Patch {
    Kind kind = Kind::Sub;
    Wave wave = W_SAW, wave2 = W_SAW;
    float attack = 0.005f, decay = 0.4f, sustain = 0.8f, release = 0.2f;
    float detune = 0.0f;   // cents for oscillator 2
    float osc2mix = 0.0f;  // 0..1
    float subMix = 0.0f;   // square one octave down
    float noise = 0.0f;
    float cutoff = 6000.0f, keytrack = 0.0f, fenv = 0.0f, fdecay = 0.3f, reso = 0.707f;
    float drive = 0.0f;
    float fmRatio = 1.0f, fmIndex = 0.0f, fmDecay = 1.0f, fmSus = 0.15f;
    float ksT60 = 2.0f, ksDamp = 0.4f, ksBright = 0.7f;  // pluck
    float formant1 = 700.0f, formant2 = 1150.0f;        // choir
    float vibDepth = 0.0f, vibRate = 5.5f, vibDelay = 0.3f;
    float tremolo = 0.0f, tremRate = 5.0f;
    float gain = 0.5f;
    float reverb = 1.0f;
    int octave = 0;
    // derived (per sample rate)
    float attackInc = 0, decayCoef = 0, releaseCoef = 0, fdecayCoef = 0, detuneMul = 1, centerMul = 1;
};

struct DrumParams {
    float toneStart = 0, toneEnd = 0, pitchTime = 0.05f, toneDecay = 0.1f, toneLevel = 0;
    NoiseMode noiseMode = N_BP;
    float noiseFc = 2000, noiseQ = 0.7f, noiseDecay = 0.1f, noiseLevel = 0;
    float metalLevel = 0, metalDecay = 0.1f, metalFc = 7000, metalScale = 1.0f;
    float clickLevel = 0;
    float length = 0.5f;
    float pan = 0.5f;
    float gain = 1.0f;
    int choke = 0;
    bool clap = false;
};

struct Rng {
    uint32_t s = 0x2545F491u;
    float bi() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (float)(int32_t)s * (1.0f / 2147483648.0f);
    }
};

// Zavalishin TPT state-variable filter.
struct SVF {
    float ic1 = 0, ic2 = 0, a1 = 1, a2 = 0, a3 = 0, k = 1.414f;
    float lp = 0, bp = 0, hp = 0;
    void set(float fc, float q, float isr) {
        float x = std::min(fc * isr, 0.45f);
        float g = std::tan(PI_F * std::max(x, 0.0002f));
        k = 1.0f / std::max(q, 0.05f);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void run(float x) {
        float v3 = x - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        lp = v2;
        bp = v1;
        hp = x - k * v1 - v2;
    }
    void reset() { ic1 = ic2 = lp = bp = hp = 0; }
    bool finite() const { return std::isfinite(ic1) && std::isfinite(ic2); }
};

inline float blep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

inline float wave(Wave w, float ph, float dt) {
    switch (w) {
        case W_SAW:
            return 2.0f * ph - 1.0f - blep(ph, dt);
        case W_SQUARE: {
            float v = ph < 0.5f ? 1.0f : -1.0f;
            v += blep(ph, dt);
            float q = ph + 0.5f;
            if (q >= 1.0f) q -= 1.0f;
            return v - blep(q, dt);
        }
        case W_TRI:
            return 1.0f - 4.0f * std::fabs(ph - 0.5f);
        default:
            return std::sin(TWO_PI_F * ph);
    }
}

inline void adv(float& ph, float dt) {
    ph += dt;
    if (ph >= 1.0f) ph -= std::floor(ph);
}

// Rational tanh approximation (accurate to ~1% in [-3, 3], clamps outside).
inline float sat(float x) {
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float sq(float x) { return x * x; }

struct Voice {
    bool active = false, released = false, sustained = false, drum = false, killing = false;
    int ch = 0, note = 0;
    uint32_t age = 0;
    const Patch* p = nullptr;
    float amp = 0, vel = 0, freq = 440, t = 0;
    int stage = 0;
    float env = 0, fenv = 1, kill = 1;
    float ph1 = 0, ph2 = 0, ph3 = 0, phm = 0, vibPh = 0, tremPh = 0;
    SVF f1, f2;
    // Karplus-Strong
    float* ks = nullptr;
    int ksW = 0;
    float ksT60 = 2.0f;
    // drum engine
    DrumParams dp;
    float dph = 0, pEnv = 1, pCoef = 0, tEnv = 1, tCoef = 0, nEnv = 1, nCoef = 0, mEnv = 1, mCoef = 0;
    float mph[6] = {0, 0, 0, 0, 0, 0};
    SVF nf, mf;
};

const float kMetalFreqs[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};

DrumParams drumFor(int note) {
    DrumParams d;
    switch (note) {
        case 35:
        case 36:  // kick
            d.toneStart = 165; d.toneEnd = 48; d.pitchTime = 0.03f; d.toneDecay = 0.22f; d.toneLevel = 1.0f;
            d.noiseMode = N_LP; d.noiseFc = 900; d.noiseDecay = 0.012f; d.noiseLevel = 0.35f;
            d.clickLevel = 0.35f; d.length = 0.7f; d.gain = 1.15f;
            break;
        case 37:  // side stick
            d.toneStart = d.toneEnd = 1750; d.toneDecay = 0.02f; d.toneLevel = 0.5f;
            d.noiseFc = 2600; d.noiseQ = 2.0f; d.noiseDecay = 0.015f; d.noiseLevel = 0.7f;
            d.length = 0.12f; d.gain = 0.75f;
            break;
        case 38:
        case 40:  // snares
            d.toneStart = 210; d.toneEnd = 175; d.pitchTime = 0.03f; d.toneDecay = 0.08f; d.toneLevel = 0.55f;
            d.noiseFc = note == 38 ? 3200.0f : 4500.0f; d.noiseQ = 0.6f;
            d.noiseDecay = note == 38 ? 0.15f : 0.12f; d.noiseLevel = 0.9f;
            d.clickLevel = 0.2f; d.length = 0.45f; d.pan = 0.47f; d.gain = 1.0f;
            break;
        case 39:  // clap
            d.noiseFc = 1300; d.noiseQ = 1.4f; d.noiseDecay = 0.13f; d.noiseLevel = 1.0f; d.clap = true;
            d.length = 0.4f; d.gain = 0.8f; d.pan = 0.53f;
            break;
        case 41: case 43: case 45: case 47: case 48: case 50: {  // toms
            float f = note == 41 ? 82.0f : note == 43 ? 98.0f : note == 45 ? 116.0f
                    : note == 47 ? 138.0f : note == 48 ? 164.0f : 196.0f;
            d.toneStart = f * 1.6f; d.toneEnd = f; d.pitchTime = 0.06f; d.toneLevel = 1.0f;
            d.toneDecay = 0.42f - (f - 82.0f) * 0.0012f;
            d.noiseMode = N_LP; d.noiseFc = 1500; d.noiseDecay = 0.03f; d.noiseLevel = 0.25f;
            d.clickLevel = 0.15f; d.length = 1.0f; d.gain = 0.9f;
            d.pan = 0.68f - (f - 82.0f) / 114.0f * 0.34f;
            break;
        }
        case 42:
        case 44:  // closed / pedal hi-hat
            d.metalLevel = 0.7f; d.metalDecay = note == 42 ? 0.035f : 0.028f; d.metalFc = 7500;
            d.noiseMode = N_HP; d.noiseFc = 8000; d.noiseDecay = 0.03f; d.noiseLevel = 0.35f;
            d.choke = 1; d.length = 0.2f; d.pan = 0.6f; d.gain = 1.5f;
            break;
        case 46:  // open hi-hat
            d.metalLevel = 0.7f; d.metalDecay = 0.32f; d.metalFc = 7500;
            d.noiseMode = N_HP; d.noiseFc = 8000; d.noiseDecay = 0.28f; d.noiseLevel = 0.35f;
            d.choke = 1; d.length = 0.9f; d.pan = 0.6f; d.gain = 1.3f;
            break;
        case 49: case 57: case 52: case 55: {  // crash, chinese, splash
            float dec = note == 55 ? 0.4f : note == 52 ? 0.7f : 1.1f;
            d.noiseMode = N_HP; d.noiseFc = note == 52 ? 3000.0f : 4500.0f; d.noiseDecay = dec; d.noiseLevel = 0.65f;
            d.metalLevel = 0.55f; d.metalDecay = dec * 0.8f; d.metalFc = 3500; d.metalScale = note == 52 ? 0.8f : 0.9f;
            d.clickLevel = 0.1f; d.length = dec * 2.4f; d.pan = note == 57 ? 0.62f : 0.38f; d.gain = 0.75f;
            break;
        }
        case 51:
        case 59:  // ride
            d.metalLevel = 0.5f; d.metalDecay = 0.7f; d.metalFc = 3000; d.metalScale = 1.1f;
            d.toneStart = d.toneEnd = 2950; d.toneDecay = 0.12f; d.toneLevel = 0.15f;
            d.noiseMode = N_HP; d.noiseFc = 6500; d.noiseDecay = 0.35f; d.noiseLevel = 0.2f;
            d.length = 1.8f; d.pan = 0.62f; d.gain = 1.3f;
            break;
        case 53:  // ride bell
            d.metalLevel = 0.5f; d.metalDecay = 0.5f; d.metalFc = 2000; d.metalScale = 1.4f;
            d.toneStart = d.toneEnd = 2400; d.toneDecay = 0.35f; d.toneLevel = 0.35f;
            d.length = 1.4f; d.pan = 0.62f; d.gain = 0.5f;
            break;
        case 54:  // tambourine
            d.noiseMode = N_HP; d.noiseFc = 7000; d.noiseDecay = 0.14f; d.noiseLevel = 0.6f;
            d.metalLevel = 0.4f; d.metalDecay = 0.12f; d.metalFc = 6000; d.metalScale = 1.6f;
            d.length = 0.4f; d.gain = 0.5f; d.pan = 0.4f;
            break;
        case 56:  // cowbell
            d.metalLevel = 0.8f; d.metalDecay = 0.09f; d.metalFc = 700; d.metalScale = 1.7f;
            d.toneStart = d.toneEnd = 800; d.toneDecay = 0.08f; d.toneLevel = 0.4f;
            d.length = 0.4f; d.gain = 0.5f;
            break;
        case 58:  // vibraslap
            d.noiseFc = 2500; d.noiseQ = 3.0f; d.noiseDecay = 0.5f; d.noiseLevel = 0.5f; d.length = 1.0f;
            break;
        case 60: case 61: case 62: case 63: case 64: {  // bongos, congas
            const float fr[5] = {420, 310, 300, 260, 200};
            float f = fr[note - 60];
            d.toneStart = f * 1.15f; d.toneEnd = f; d.pitchTime = 0.02f; d.toneDecay = 0.12f + (420 - f) * 0.0004f;
            d.toneLevel = 1.0f; d.noiseFc = 1500; d.noiseDecay = 0.02f; d.noiseLevel = 0.2f;
            d.length = 0.5f; d.gain = 0.7f; d.pan = 0.35f + (note - 60) * 0.07f;
            break;
        }
        case 65:
        case 66:  // timbales
            d.toneStart = d.toneEnd = note == 65 ? 380.0f : 290.0f; d.toneDecay = 0.2f; d.toneLevel = 0.9f;
            d.metalLevel = 0.2f; d.metalDecay = 0.1f; d.metalFc = 2500;
            d.length = 0.5f; d.gain = 0.6f;
            break;
        case 67:
        case 68:  // agogo
            d.toneStart = d.toneEnd = note == 67 ? 900.0f : 680.0f; d.toneDecay = 0.12f; d.toneLevel = 0.7f;
            d.length = 0.3f; d.gain = 0.6f;
            break;
        case 69:
        case 70:  // cabasa, maracas
            d.noiseMode = N_HP; d.noiseFc = 6500; d.noiseDecay = note == 69 ? 0.05f : 0.04f; d.noiseLevel = 0.6f;
            d.length = 0.15f; d.gain = 1.3f; d.pan = 0.66f;
            break;
        case 71:
        case 72:  // whistles
            d.toneStart = d.toneEnd = 2100; d.toneDecay = note == 71 ? 0.2f : 0.5f; d.toneLevel = 0.4f;
            d.length = 1.0f; d.gain = 0.5f;
            break;
        case 73:
        case 74:  // guiro
            d.noiseFc = 3500; d.noiseQ = 2.0f; d.noiseDecay = note == 73 ? 0.08f : 0.3f; d.noiseLevel = 0.6f;
            d.clap = true; d.length = 0.6f; d.gain = 0.5f;
            break;
        case 75:  // claves
            d.toneStart = d.toneEnd = 2500; d.toneDecay = 0.045f; d.toneLevel = 0.8f; d.length = 0.15f; d.gain = 0.6f;
            break;
        case 76:
        case 77:  // wood blocks
            d.toneStart = d.toneEnd = note == 76 ? 1100.0f : 850.0f; d.toneDecay = 0.05f; d.toneLevel = 0.8f;
            d.noiseFc = 2000; d.noiseDecay = 0.01f; d.noiseLevel = 0.3f; d.length = 0.15f; d.gain = 0.6f;
            break;
        case 78:
        case 79:  // cuica
            d.toneStart = note == 78 ? 420.0f : 520.0f; d.toneEnd = d.toneStart * 1.5f; d.pitchTime = 0.08f;
            d.toneDecay = 0.2f; d.toneLevel = 0.6f; d.length = 0.5f; d.gain = 0.5f;
            break;
        case 80:
        case 81:  // triangle
            d.toneStart = d.toneEnd = 4400; d.toneDecay = note == 80 ? 0.15f : 0.9f; d.toneLevel = 0.3f;
            d.length = 1.5f; d.gain = 0.5f; d.pan = 0.7f;
            break;
        default:
            d.noiseFc = 1200; d.noiseQ = 1.0f; d.noiseDecay = 0.1f; d.noiseLevel = 0.5f; d.length = 0.3f; d.gain = 0.5f;
            break;
    }
    return d;
}

// Tuned percussion programs (timpani, taiko, toms ...) reuse the drum engine.
DrumParams tunedPerc(int program, float f) {
    DrumParams d;
    d.toneEnd = f;
    d.toneLevel = 1.0f;
    switch (program) {
        case 47:  // timpani
            d.toneStart = f * 1.04f; d.pitchTime = 0.15f; d.toneDecay = 1.3f;
            d.noiseMode = N_LP; d.noiseFc = 400; d.noiseDecay = 0.05f; d.noiseLevel = 0.3f;
            d.length = 3.0f;
            break;
        case 115:  // wood block
            d.toneStart = f; d.toneDecay = 0.05f; d.noiseFc = 2000; d.noiseDecay = 0.01f; d.noiseLevel = 0.3f;
            d.length = 0.2f;
            break;
        case 116:  // taiko
            d.toneStart = f * 1.3f; d.pitchTime = 0.05f; d.toneDecay = 0.6f;
            d.noiseMode = N_LP; d.noiseFc = 700; d.noiseDecay = 0.06f; d.noiseLevel = 0.4f; d.clickLevel = 0.2f;
            d.length = 1.5f;
            break;
        default:  // melodic tom, synth drum, reverse cymbal ...
            d.toneStart = f * 1.5f; d.pitchTime = 0.08f; d.toneDecay = 0.4f;
            d.noiseMode = N_LP; d.noiseFc = 1200; d.noiseDecay = 0.03f; d.noiseLevel = 0.2f;
            d.length = 1.2f;
            break;
    }
    return d;
}

void buildPatches(Patch* P) {
    for (int prog = 0; prog < 128; ++prog) {
        Patch p;
        switch (prog / 8) {
            case 0:  // pianos
                p.kind = Kind::FM; p.fmRatio = 1.0f; p.fmIndex = 2.2f; p.fmDecay = 0.35f; p.fmSus = 0.1f;
                p.attack = 0.002f; p.decay = 1.4f; p.sustain = 0.0f; p.release = 0.35f; p.gain = 0.55f;
                if (prog == 4 || prog == 5) { p.fmIndex = 1.5f; p.fmDecay = 0.6f; p.decay = 2.2f; p.release = 0.4f; p.gain = 0.6f; }
                if (prog == 6) { p.kind = Kind::Pluck; p.ksT60 = 1.2f; p.ksDamp = 0.15f; p.ksBright = 0.9f; p.gain = 1.2f; p.sustain = 1.0f; }
                if (prog == 7) { p.kind = Kind::Pluck; p.ksT60 = 0.8f; p.ksDamp = 0.12f; p.ksBright = 0.95f; p.gain = 1.2f; p.sustain = 1.0f; }
                break;
            case 1:  // chromatic percussion
                p.kind = Kind::FM; p.fmRatio = 3.5f; p.fmIndex = 2.0f; p.fmDecay = 0.4f; p.fmSus = 0.05f;
                p.attack = 0.001f; p.decay = 1.5f; p.sustain = 0.0f; p.release = 0.5f; p.gain = 0.5f; p.reverb = 1.3f;
                if (prog == 8) { p.fmRatio = 4.0f; p.fmIndex = 1.2f; p.decay = 1.0f; }
                if (prog == 9) { p.fmRatio = 3.5f; p.fmIndex = 1.5f; p.decay = 1.2f; }
                if (prog == 10) { p.fmRatio = 5.0f; p.fmIndex = 1.0f; p.decay = 1.2f; }
                if (prog == 11) { p.fmRatio = 4.0f; p.fmIndex = 1.0f; p.fmDecay = 0.25f; p.decay = 2.0f; p.release = 0.6f; p.tremolo = 0.25f; p.tremRate = 5.5f; }
                if (prog == 12) { p.fmRatio = 4.0f; p.fmIndex = 1.2f; p.fmDecay = 0.05f; p.decay = 0.5f; }
                if (prog == 13) { p.fmRatio = 3.0f; p.fmIndex = 1.6f; p.fmDecay = 0.03f; p.decay = 0.35f; }
                if (prog == 14) { p.fmRatio = 3.5f; p.fmIndex = 2.5f; p.fmDecay = 0.8f; p.decay = 3.5f; p.release = 1.2f; p.gain = 0.45f; }
                if (prog == 15) { p.kind = Kind::Pluck; p.ksT60 = 1.8f; p.ksDamp = 0.25f; p.gain = 1.2f; p.sustain = 1.0f; }
                break;
            case 2:  // organs, accordion, harmonica
                p.kind = Kind::Organ; p.attack = 0.008f; p.decay = 0.1f; p.sustain = 1.0f; p.release = 0.08f;
                p.gain = 0.5f; p.tremolo = 0.08f; p.tremRate = 6.5f;
                if (prog == 19) { p.attack = 0.05f; p.release = 0.3f; p.gain = 0.6f; p.reverb = 1.6f; }
                if (prog >= 21) {
                    p.kind = Kind::Sub; p.wave = W_SQUARE; p.wave2 = W_SAW; p.osc2mix = 0.3f; p.detune = 8;
                    p.cutoff = 1800; p.keytrack = 1.0f; p.attack = 0.03f; p.vibDepth = 0.08f; p.gain = 0.35f;
                }
                break;
            case 3:  // guitars
                p.kind = Kind::Pluck; p.ksT60 = 2.5f; p.ksDamp = 0.35f; p.ksBright = 0.7f;
                p.attack = 0.001f; p.decay = 1.0f; p.sustain = 1.0f; p.release = 0.12f; p.gain = 2.5f; p.cutoff = 6000;
                if (prog == 24) { p.ksDamp = 0.45f; p.ksBright = 0.5f; }
                if (prog == 25) { p.ksDamp = 0.25f; p.ksBright = 0.85f; }
                if (prog == 26) { p.ksDamp = 0.5f; p.ksT60 = 1.5f; }
                if (prog == 28) { p.ksT60 = 0.25f; p.ksDamp = 0.45f; }
                if (prog == 29) { p.drive = 3.0f; p.ksT60 = 3.0f; p.ksDamp = 0.25f; p.ksBright = 0.85f; p.cutoff = 3500; p.gain = 1.1f; }
                if (prog == 30) { p.drive = 7.0f; p.ksT60 = 4.0f; p.ksDamp = 0.2f; p.ksBright = 0.9f; p.cutoff = 3800; p.gain = 0.75f; p.reso = 1.1f; }
                if (prog == 31) { p.ksDamp = 0.08f; p.ksBright = 1.0f; }
                break;
            case 4:  // basses
                p.kind = Kind::Sub; p.wave = W_SAW; p.wave2 = W_SQUARE; p.osc2mix = 0.5f; p.subMix = 0.25f;
                p.cutoff = 250; p.keytrack = 1.2f; p.fenv = 900; p.fdecay = 0.15f; p.reso = 0.9f;
                p.attack = 0.003f; p.decay = 0.6f; p.sustain = 0.55f; p.release = 0.08f; p.gain = 0.7f; p.reverb = 0.4f;
                if (prog == 32) { p.kind = Kind::Pluck; p.ksT60 = 1.2f; p.ksDamp = 0.5f; p.ksBright = 0.5f; p.sustain = 1.0f; p.gain = 1.6f; }
                if (prog == 34) { p.fenv = 1500; p.fdecay = 0.1f; }
                if (prog == 35) { p.wave = W_TRI; p.wave2 = W_SAW; p.osc2mix = 0.3f; p.cutoff = 300; p.fenv = 300; p.vibDepth = 0.08f; p.vibDelay = 0.2f; p.sustain = 0.7f; p.decay = 1.0f; p.gain = 0.75f; }
                if (prog == 36 || prog == 37) { p.fenv = 3000; p.fdecay = 0.06f; p.reso = 1.5f; }
                if (prog == 38) { p.subMix = 0.5f; p.osc2mix = 0.0f; p.reso = 3.0f; p.cutoff = 180; p.fenv = 2600; p.fdecay = 0.12f; p.drive = 1.5f; p.gain = 0.7f; }
                if (prog == 39) { p.wave = W_SQUARE; p.osc2mix = 0.0f; p.reso = 2.2f; p.fenv = 1800; p.fdecay = 0.15f; p.gain = 0.7f; }
                break;
            case 5:  // solo strings, pizzicato, harp, timpani
                p.kind = Kind::Sub; p.wave = W_SAW; p.wave2 = W_SAW; p.osc2mix = 0.5f; p.detune = 12;
                p.cutoff = 1600; p.keytrack = 1.0f; p.attack = 0.2f; p.decay = 0.5f; p.sustain = 0.9f; p.release = 0.35f;
                p.vibDepth = 0.1f; p.vibDelay = 0.2f; p.vibRate = 5.0f; p.gain = 0.7f; p.reverb = 1.3f;
                if (prog == 45) { p.kind = Kind::Pluck; p.ksT60 = 0.35f; p.ksDamp = 0.4f; p.sustain = 1.0f; p.gain = 1.4f; }
                if (prog == 46) { p.kind = Kind::Pluck; p.ksT60 = 2.0f; p.ksDamp = 0.3f; p.sustain = 1.0f; p.gain = 1.3f; p.reverb = 1.5f; }
                if (prog == 47) { p.kind = Kind::Perc; p.gain = 0.9f; p.reverb = 1.5f; }
                break;
            case 6:  // ensembles and choirs
                p.kind = Kind::Sub; p.wave = W_SAW; p.wave2 = W_SAW; p.osc2mix = 0.5f; p.detune = 14;
                p.cutoff = 1700; p.keytrack = 0.9f; p.attack = 0.25f; p.decay = 0.5f; p.sustain = 0.9f; p.release = 0.5f;
                p.vibDepth = 0.07f; p.vibDelay = 0.3f; p.gain = 0.68f; p.reverb = 1.5f;
                if (prog == 49) { p.attack = 0.6f; p.release = 0.8f; }
                if (prog == 50) { p.detune = 18; p.cutoff = 2200; p.attack = 0.15f; p.release = 0.5f; p.gain = 0.6f; }
                if (prog == 51) { p.attack = 0.3f; p.cutoff = 1300; }
                if (prog >= 52 && prog <= 54) {
                    p.kind = Kind::Choir; p.attack = 0.3f; p.release = 0.6f; p.vibDepth = 0.12f; p.vibDelay = 0.15f;
                    p.vibRate = 5.2f; p.gain = 0.22f; p.reverb = 1.7f;
                    if (prog == 53) { p.formant1 = 400; p.formant2 = 800; }
                    if (prog == 54) { p.formant1 = 550; p.formant2 = 1000; }
                }
                if (prog == 55) { p.attack = 0.002f; p.decay = 0.4f; p.sustain = 0.0f; p.detune = 20; p.cutoff = 3000; p.gain = 0.6f; }
                break;
            case 7:  // brass
                p.kind = Kind::Sub; p.wave = W_SAW; p.wave2 = W_SAW; p.osc2mix = 0.5f; p.detune = 6;
                p.cutoff = 500; p.keytrack = 1.5f; p.fenv = 2500; p.fdecay = 0.12f; p.reso = 1.0f;
                p.attack = 0.03f; p.decay = 0.3f; p.sustain = 0.8f; p.release = 0.15f; p.vibDepth = 0.08f; p.gain = 0.75f;
                break;
            case 8:  // reeds
                p.kind = Kind::Sub; p.wave = W_SQUARE; p.wave2 = W_SAW; p.osc2mix = prog < 68 ? 0.4f : 0.0f;
                p.cutoff = 1400; p.keytrack = 1.0f; p.reso = 1.2f; p.attack = 0.03f; p.sustain = 0.9f; p.release = 0.1f;
                p.vibDepth = 0.1f; p.gain = 0.6f;
                break;
            case 9:  // pipes (flute etc.)
                p.kind = Kind::Sub; p.wave = W_TRI; p.wave2 = W_SINE; p.osc2mix = 0.4f; p.noise = 0.06f;
                p.cutoff = 3000; p.attack = 0.06f; p.sustain = 0.9f; p.release = 0.15f;
                p.vibDepth = 0.12f; p.vibDelay = 0.25f; p.vibRate = 5.0f; p.gain = 1.1f; p.reverb = 1.4f;
                break;
            case 10:  // synth leads
                p.kind = Kind::Sub; p.wave = W_SQUARE; p.wave2 = W_SAW; p.osc2mix = 0.3f; p.detune = 5;
                p.cutoff = 2500; p.keytrack = 2.0f; p.fenv = 1200; p.fdecay = 0.3f; p.reso = 1.0f;
                p.attack = 0.01f; p.decay = 0.3f; p.sustain = 0.85f; p.release = 0.15f;
                p.vibDepth = 0.15f; p.vibDelay = 0.3f; p.gain = 0.38f;
                if (prog == 81) { p.wave = W_SAW; p.osc2mix = 0.5f; p.detune = 8; p.gain = 0.7f; }
                if (prog == 82) { p.wave = W_TRI; p.wave2 = W_TRI; p.gain = 0.6f; }
                if (prog == 84) { p.wave = W_SAW; p.drive = 2.0f; }
                if (prog == 85) { p.kind = Kind::Choir; p.attack = 0.05f; p.gain = 0.2f; }
                if (prog == 86) { p.wave = W_SAW; p.wave2 = W_SAW; p.detune = 702; p.osc2mix = 0.4f; }
                if (prog == 87) { p.wave = W_SAW; p.subMix = 0.4f; }
                break;
            case 11:  // pads
                p.kind = Kind::Sub; p.wave = W_SAW; p.wave2 = W_TRI; p.osc2mix = 0.5f; p.detune = 10;
                p.cutoff = 900; p.keytrack = 0.5f; p.reso = 0.8f; p.attack = 0.6f; p.decay = 1.0f; p.sustain = 0.9f;
                p.release = 1.2f; p.vibDepth = 0.05f; p.gain = 0.6f; p.reverb = 1.6f;
                if (prog == 88) { p.wave = W_TRI; p.wave2 = W_SINE; p.cutoff = 2000; p.gain = 0.6f; }
                if (prog == 90) { p.wave2 = W_SAW; p.detune = 12; p.cutoff = 1500; p.fenv = 1500; p.fdecay = 0.4f; p.attack = 0.05f; }
                if (prog == 91) { p.kind = Kind::Choir; p.attack = 0.6f; p.gain = 0.2f; }
                if (prog == 92) { p.attack = 0.4f; }
                if (prog == 93) { p.kind = Kind::FM; p.fmRatio = 3.5f; p.fmIndex = 1.0f; p.fmSus = 0.6f; p.attack = 0.4f; p.sustain = 0.9f; p.gain = 0.4f; }
                if (prog == 94) { p.kind = Kind::Choir; p.formant1 = 500; p.formant2 = 1500; p.attack = 0.5f; p.gain = 0.2f; }
                if (prog == 95) { p.cutoff = 300; p.fenv = 3000; p.fdecay = 2.0f; p.attack = 0.5f; }
                break;
            case 12:  // synth effects
                p.kind = Kind::Sub; p.wave = W_SAW; p.wave2 = W_TRI; p.osc2mix = 0.5f; p.detune = 15;
                p.cutoff = 1200; p.attack = 0.3f; p.sustain = 0.9f; p.release = 1.0f; p.gain = 0.38f; p.reverb = 1.8f;
                if (prog == 96 || prog == 98) { p.kind = Kind::FM; p.fmRatio = 5.0f; p.fmIndex = 1.3f; p.attack = 0.002f; p.decay = 2.0f; p.sustain = 0.0f; p.gain = 0.45f; }
                if (prog == 103) { p.kind = Kind::FM; p.fmRatio = 1.41f; p.fmIndex = 3.0f; p.fmSus = 0.5f; p.gain = 0.4f; }
                break;
            case 13:  // ethnic
                p.kind = Kind::Pluck; p.ksT60 = 1.2f; p.ksDamp = 0.2f; p.ksBright = 0.85f; p.sustain = 1.0f;
                p.release = 0.12f; p.gain = 1.3f;
                if (prog == 108) { p.kind = Kind::FM; p.fmRatio = 5.0f; p.fmIndex = 1.0f; p.attack = 0.001f; p.decay = 0.7f; p.sustain = 0.0f; p.gain = 0.5f; }
                if (prog == 109 || prog == 111) { p.kind = Kind::Sub; p.wave = W_SQUARE; p.cutoff = 2000; p.attack = 0.03f; p.sustain = 0.9f; p.gain = 0.35f; }
                if (prog == 110) { p.kind = Kind::Sub; p.wave = W_SAW; p.cutoff = 2200; p.attack = 0.08f; p.vibDepth = 0.12f; p.sustain = 0.9f; p.gain = 0.4f; }
                break;
            case 14:  // percussive
                p.kind = Kind::FM; p.fmRatio = 2.7f; p.fmIndex = 1.5f; p.fmDecay = 0.1f; p.attack = 0.001f;
                p.decay = 0.6f; p.sustain = 0.0f; p.release = 0.3f; p.gain = 0.5f;
                if (prog == 114) { p.fmRatio = 1.5f; p.decay = 0.8f; }
                if (prog >= 115 && prog <= 118) { p.kind = Kind::Perc; p.gain = 0.9f; }
                if (prog == 119) { p.kind = Kind::Sub; p.noise = 1.0f; p.osc2mix = 0; p.cutoff = 6000; p.attack = 1.0f; p.sustain = 1.0f; p.release = 0.05f; p.gain = 0.3f; }
                break;
            default:  // sound effects: noisy textures
                p.kind = Kind::Sub; p.wave = W_SAW; p.noise = 0.8f; p.cutoff = 1500; p.keytrack = 1.0f;
                p.attack = 0.05f; p.sustain = 0.8f; p.release = 0.4f; p.gain = 0.3f;
                break;
        }
        P[prog] = p;
    }
}

}  // namespace

// ---------------------------------------------------------------------------

struct MusicSynth::Impl {
    int sr;
    float isr;
    double samplesPerTick;

    std::vector<uint8_t> song;
    size_t start = 0, end = 0, pos = 0;
    bool playing = false, looping = false;
    double toNext = 0;
    float volume = 0.6f;

    struct Channel {
        int program = 0;
        float vol = 100, pan = 64, expr = 127, reverb = 40, mod = 0, bend = 0;
        int lastVel = 100;
        bool sustain = false;
    };
    Channel ch[16];
    Voice v[MAX_VOICES];
    Patch patches[128];
    std::vector<float> ksPool;
    uint32_t ageCounter = 0;
    Rng rng;

    // reverb
    struct Delay {
        float* buf = nullptr;
        int len = 1, pos = 0;
        float store = 0;
    };
    Delay combL[4], combR[4], apL[2], apR[2];
    std::vector<float> revPool;

    float bufL[BLOCK], bufR[BLOCK], bufRev[BLOCK];
    float limEnv = 0, limRel = 0;

    explicit Impl(int rate) {
        sr = std::max(rate, 8000);
        isr = 1.0f / sr;
        samplesPerTick = sr / 140.0;
        buildPatches(patches);
        for (Patch& p : patches) {
            p.attackInc = 1.0f / (std::max(p.attack, 0.001f) * sr);
            p.decayCoef = std::exp(-1.0f / (std::max(p.decay, 0.005f) * sr));
            p.releaseCoef = std::exp(-1.0f / (std::max(p.release, 0.005f) * sr));
            p.fdecayCoef = std::exp(-1.0f / (std::max(p.fdecay, 0.005f) * sr));
            // small detunes are centred on the true pitch; large ones (fifths) keep osc 1 in tune
            if (p.detune > 0 && p.detune < 50) {
                p.detuneMul = std::pow(2.0f, p.detune / 2400.0f);
                p.centerMul = 1.0f / p.detuneMul;
            } else {
                p.detuneMul = std::pow(2.0f, p.detune / 1200.0f);
            }
        }
        ksPool.assign((size_t)MAX_VOICES * KS_SIZE, 0.0f);
        for (int i = 0; i < MAX_VOICES; ++i) v[i].ks = ksPool.data() + (size_t)i * KS_SIZE;

        const int combLen[4] = {1116, 1188, 1277, 1356};
        const int apLen[2] = {556, 441};
        float scale = sr / 44100.0f;
        size_t total = 0;
        for (int i = 0; i < 4; ++i) total += 2 * (size_t)(combLen[i] * scale + 30);
        for (int i = 0; i < 2; ++i) total += 2 * (size_t)(apLen[i] * scale + 30);
        revPool.assign(total, 0.0f);
        float* p = revPool.data();
        auto setup = [&](Delay& d, int len) {
            d.len = std::max(1, (int)(len * scale));
            d.buf = p;
            p += d.len;
        };
        for (int i = 0; i < 4; ++i) {
            setup(combL[i], combLen[i]);
            setup(combR[i], combLen[i] + 23);
        }
        for (int i = 0; i < 2; ++i) {
            setup(apL[i], apLen[i]);
            setup(apR[i], apLen[i] + 23);
        }
        limRel = std::exp(-1.0f / (0.25f * sr));
    }

    void resetChannels() {
        for (Channel& c : ch) c = Channel();
    }

    // ---- voices ---------------------------------------------------------

    Voice* allocVoice() {
        for (Voice& x : v)
            if (!x.active) return &x;
        Voice* best = &v[0];
        float bestScore = 1e30f;
        for (Voice& x : v) {
            float s = x.env * x.amp * (x.released ? 0.25f : 1.0f) + (x.drum ? x.tEnv + x.nEnv + x.mEnv : 0.0f) * x.amp;
            s += (float)(ageCounter - x.age) * -1e-6f;  // prefer older on ties
            if (s < bestScore) {
                bestScore = s;
                best = &x;
            }
        }
        return best;
    }

    void startDrum(Voice& x, const DrumParams& d) {
        x.drum = true;
        x.dp = d;
        x.t = 0;
        x.dph = 0;
        x.pEnv = 1;
        x.tEnv = x.nEnv = x.mEnv = 1;
        x.pCoef = std::exp(-1.0f / (std::max(d.pitchTime, 0.001f) * sr));
        x.tCoef = std::exp(-1.0f / (std::max(d.toneDecay, 0.001f) * sr));
        x.nCoef = std::exp(-1.0f / (std::max(d.noiseDecay, 0.001f) * sr));
        x.mCoef = std::exp(-1.0f / (std::max(d.metalDecay, 0.001f) * sr));
        x.nf.reset();
        x.mf.reset();
        x.nf.set(d.noiseFc, d.noiseQ, isr);
        x.mf.set(d.metalFc, 0.7f, isr);
        for (int k = 0; k < 6; ++k) x.mph[k] = (float)k * 0.17f;
    }

    void exciteString(Voice& x, bool retrigger) {
        const Patch& p = *x.p;
        float D = sr / std::max(x.freq, 20.0f) - p.ksDamp;
        int len = std::min((int)D + 3, KS_SIZE - 2);
        float bright = std::clamp(p.ksBright * (0.55f + 0.45f * x.vel), 0.05f, 1.0f);
        float lp = 0, mean = 0;
        float tmp[KS_SIZE];
        for (int k = 0; k < len; ++k) {
            lp += bright * (rng.bi() - lp);
            tmp[k] = lp;
            mean += lp;
        }
        mean /= len;
        float norm = 0;
        for (int k = 0; k < len; ++k) norm = std::max(norm, std::fabs(tmp[k] - mean));
        float g = norm > 0 ? 0.9f / norm : 0.0f;
        for (int k = 0; k < len; ++k) {
            float& s = x.ks[(x.ksW - 1 - k) & KS_MASK];
            s = (retrigger ? s * 0.3f : 0.0f) + (tmp[k] - mean) * g;
        }
        x.ksT60 = p.ksT60;
    }

    void noteOn(int c, int note, int vel) {
        if (vel <= 0) {
            noteOff(c, note);
            return;
        }
        float velN = vel / 127.0f;
        if (c == PERCUSSION) {
            DrumParams d = drumFor(note);
            if (d.choke) {
                for (Voice& x : v)
                    if (x.active && x.drum && x.ch == PERCUSSION && x.dp.choke == d.choke) x.killing = true;
            }
            Voice* x = allocVoice();
            *x = resetVoice(*x);
            x->active = true;
            x->ch = c;
            x->note = note;
            x->age = ++ageCounter;
            x->p = nullptr;
            x->vel = velN;
            x->amp = sq(velN) * d.gain;
            startDrum(*x, d);
            return;
        }
        const Patch& p = patches[ch[c].program & 127];
        Voice* x = nullptr;
        bool retrigger = false;
        for (Voice& y : v)
            if (y.active && !y.drum && y.ch == c && y.note == note) {
                x = &y;
                retrigger = true;
                break;
            }
        if (!x) {
            x = allocVoice();
            *x = resetVoice(*x);
        }
        x->active = true;
        x->released = x->sustained = x->killing = false;
        x->kill = 1;
        x->ch = c;
        x->note = note;
        x->age = ++ageCounter;
        x->p = &p;
        x->vel = velN;
        x->amp = sq(velN) * p.gain;
        x->freq = 440.0f * std::pow(2.0f, (note + p.octave * 12 - 69) / 12.0f);
        x->t = 0;
        x->stage = 0;
        x->fenv = 1;
        if (!retrigger) {
            x->env = 0;
            x->ph1 = 0;
            x->ph2 = 0.37f;
            x->ph3 = 0;
            x->phm = 0;
            x->vibPh = 0;
            x->tremPh = 0;
            x->f1.reset();
            x->f2.reset();
        }
        x->drum = false;
        if (p.kind == Kind::Pluck) exciteString(*x, retrigger);
        if (p.kind == Kind::Perc) {
            startDrum(*x, tunedPerc(ch[c].program, x->freq));
            x->amp = sq(velN) * p.gain;
        }
        if (p.kind == Kind::Choir) {
            x->f1.set(p.formant1, 4.0f, isr);
            x->f2.set(p.formant2, 5.0f, isr);
        }
        if (p.kind == Kind::Pluck) x->f1.set(p.cutoff, p.reso, isr);
    }

    static Voice resetVoice(const Voice& old) {
        Voice n;
        n.ks = old.ks;
        n.ksW = old.ksW;
        if (n.ks) std::memset(n.ks, 0, sizeof(float) * KS_SIZE);
        return n;
    }

    void release(Voice& x) {
        if (x.drum) return;  // one-shot
        x.released = true;
        x.stage = 2;
        if (x.p && x.p->kind == Kind::Pluck) x.ksT60 = std::min(x.ksT60, std::max(x.p->release, 0.03f));
    }

    void noteOff(int c, int note) {
        for (Voice& x : v)
            if (x.active && x.ch == c && x.note == note && !x.released && !x.drum) {
                if (ch[c].sustain) x.sustained = true;
                else release(x);
            }
    }

    void releaseAll() {
        for (Voice& x : v)
            if (x.active) release(x);
    }

    void killChannel(int c) {
        for (Voice& x : v)
            if (x.active && x.ch == c) x.killing = true;
    }

    void controller(int c, int cc, int val) {
        Channel& k = ch[c];
        switch (cc) {
            case 0: k.program = val & 127; break;
            case 2: k.mod = (float)val; break;
            case 3: k.vol = (float)std::min(val, 127); break;
            case 4: k.pan = (float)std::min(val, 127); break;
            case 5: k.expr = (float)std::min(val, 127); break;
            case 6: k.reverb = (float)std::min(val, 127); break;
            case 8:
                k.sustain = val >= 64;
                if (!k.sustain)
                    for (Voice& x : v)
                        if (x.active && x.ch == c && x.sustained) {
                            x.sustained = false;
                            release(x);
                        }
                break;
            default: break;  // bank select, chorus, soft pedal: ignored
        }
    }

    void systemEvent(int c, int e) {
        switch (e) {
            case 10: killChannel(c); break;
            case 11:
                for (Voice& x : v)
                    if (x.active && x.ch == c) release(x);
                break;
            case 14:
                ch[c].mod = 0;
                ch[c].bend = 0;
                ch[c].expr = 127;
                ch[c].sustain = false;
                break;
            default: break;  // mono / poly
        }
    }

    // ---- sequencer --------------------------------------------------------

    bool endOfSong() {
        releaseAll();
        if (looping) {
            pos = start;
            return true;
        }
        playing = false;
        return false;
    }

    void step() {
        int guard = 0;
        while (playing) {
            if (pos >= end) {
                if (!endOfSong()) return;
                if (++guard > 100000) { playing = false; return; }
                continue;
            }
            uint8_t b = song[pos++];
            int type = (b >> 4) & 7, c = b & 15;
            bool last = (b & 0x80) != 0;
            auto rd = [&]() -> int { return pos < end ? song[pos++] : 0; };
            switch (type) {
                case 0: noteOff(c, rd() & 127); break;
                case 1: {
                    int n = rd();
                    if (n & 0x80) ch[c].lastVel = rd() & 127;
                    noteOn(c, n & 127, ch[c].lastVel);
                    break;
                }
                case 2: ch[c].bend = (rd() - 128) / 64.0f; break;
                case 3: systemEvent(c, rd()); break;
                case 4: {
                    int cc = rd();
                    int val = rd();
                    controller(c, cc, val);
                    break;
                }
                case 5: break;  // measure end
                case 6:         // score end
                    if (!endOfSong()) return;
                    last = false;
                    break;
                default: break;
            }
            if (last) {
                uint32_t d = 0;
                int nb = 0;
                uint8_t x;
                do {
                    x = pos < end ? song[pos++] : 0;
                    d = (d << 7) | (x & 0x7F);
                } while ((x & 0x80) && ++nb < 5);
                if (d > 0) {
                    toNext += d * samplesPerTick;
                    return;
                }
            }
            if (++guard > 100000) {  // malformed song without delays
                playing = false;
                return;
            }
        }
    }

    // ---- rendering ----------------------------------------------------------

    void renderDrum(Voice& x, int n, float gl, float gr, float send, float chGain) {
        const DrumParams& d = x.dp;
        float a = x.amp * chGain;
        for (int i = 0; i < n; ++i) {
            float y = 0;
            if (d.toneLevel > 0) {
                float f = d.toneEnd + (d.toneStart - d.toneEnd) * x.pEnv;
                adv(x.dph, f * isr);
                y += std::sin(TWO_PI_F * x.dph) * x.tEnv * d.toneLevel;
                x.pEnv *= x.pCoef;
                x.tEnv *= x.tCoef;
            }
            if (d.noiseLevel > 0) {
                x.nf.run(rng.bi());
                float s = d.noiseMode == N_LP ? x.nf.lp : d.noiseMode == N_BP ? x.nf.bp : x.nf.hp;
                float e = x.nEnv;
                if (d.clap && x.t < 0.032f) e = (std::fmod(x.t, 0.0105f) < 0.004f) ? 1.0f : 0.15f;
                y += s * e * d.noiseLevel * (d.noiseMode == N_BP ? 2.0f : 1.0f);
                x.nEnv *= x.nCoef;
            }
            if (d.metalLevel > 0) {
                float m = 0;
                for (int k = 0; k < 6; ++k) {
                    adv(x.mph[k], kMetalFreqs[k] * d.metalScale * isr);
                    m += x.mph[k] < 0.5f ? 1.0f : -1.0f;
                }
                x.mf.run(m * (1.0f / 6.0f));
                y += x.mf.hp * x.mEnv * d.metalLevel * 1.6f;
                x.mEnv *= x.mCoef;
            }
            if (d.clickLevel > 0 && x.t < 0.002f) y += rng.bi() * d.clickLevel * (1.0f - x.t / 0.002f);
            if (x.killing) {
                x.kill -= 200.0f * isr;
                if (x.kill <= 0) {
                    x.active = false;
                    return;
                }
                y *= x.kill;
            }
            y *= a;
            bufL[i] += y * gl;
            bufR[i] += y * gr;
            bufRev[i] += y * send;
            x.t += isr;
        }
        float level = x.tEnv * d.toneLevel + x.nEnv * d.noiseLevel + x.mEnv * d.metalLevel;
        if (x.t > d.length || (x.t > 0.01f && level < 1e-4f) || !x.nf.finite() || !x.mf.finite()) x.active = false;
    }

    void renderVoice(Voice& x, int n) {
        const Channel& c = ch[x.ch];
        float chGain = sq(c.vol / 127.0f) * sq(c.expr / 127.0f);
        float pan = c.pan / 127.0f;
        if (x.drum && !x.p) pan = std::clamp(pan + x.dp.pan - 0.5f, 0.0f, 1.0f);
        float gl = std::cos(pan * PI_F * 0.5f), gr = std::sin(pan * PI_F * 0.5f);
        float send = c.reverb / 127.0f * (x.p ? x.p->reverb : 0.7f);
        if (x.drum) {
            renderDrum(x, n, gl, gr, send, chGain);
            return;
        }
        const Patch& p = *x.p;

        // per-block pitch, filter and modulation
        float vib = p.vibDepth * std::clamp((x.t - p.vibDelay) / 0.3f, 0.0f, 1.0f) + c.mod / 127.0f * 0.6f;
        adv(x.vibPh, p.vibRate * n * isr);
        float semis = c.bend + vib * std::sin(TWO_PI_F * x.vibPh);
        float f = x.freq * std::exp2(semis / 12.0f);
        float dt1 = std::min(f * p.centerMul * isr, 0.49f);
        float dt2 = std::min(f * p.detuneMul * isr, 0.49f);
        float dt3 = dt1 * 0.5f;
        float dtm = std::min(f * p.fmRatio * isr, 0.49f);
        float trem = 1.0f;
        if (p.tremolo > 0) {
            adv(x.tremPh, p.tremRate * n * isr);
            trem = 1.0f - p.tremolo * 0.5f * (1.0f + std::sin(TWO_PI_F * x.tremPh));
        }
        if (p.kind == Kind::Sub) {
            float cutoff = p.cutoff + p.keytrack * f + p.fenv * x.fenv;
            x.f1.set(std::clamp(cutoff, 30.0f, 0.45f * sr), p.reso, isr);
        }
        float idx = 0;
        if (p.kind == Kind::FM)
            idx = p.fmIndex * (p.fmSus + (1.0f - p.fmSus) * std::exp(-x.t / p.fmDecay)) * (0.55f + 0.45f * x.vel);
        float ksD = 0, ksG = 0, ksS = p.ksDamp;
        if (p.kind == Kind::Pluck) {
            ksD = std::clamp(sr / std::max(f, 20.0f) - ksS, 2.0f, (float)KS_SIZE - 4.0f);
            ksG = std::pow(0.001f, 1.0f / (std::max(x.ksT60, 0.01f) * std::max(f, 20.0f)));
        }
        float driveNorm = p.drive > 0 ? 1.0f / sat(std::min(p.drive, 3.0f)) : 1.0f;
        float a = x.amp * chGain * trem;

        for (int i = 0; i < n; ++i) {
            float s;
            switch (p.kind) {
                case Kind::Sub: {
                    float o = wave(p.wave, x.ph1, dt1) * (1.0f - p.osc2mix);
                    if (p.osc2mix > 0) o += wave(p.wave2, x.ph2, dt2) * p.osc2mix;
                    if (p.subMix > 0) o += (x.ph3 < 0.5f ? 1.0f : -1.0f) * p.subMix;
                    if (p.noise > 0) o += rng.bi() * p.noise;
                    adv(x.ph1, dt1);
                    adv(x.ph2, dt2);
                    adv(x.ph3, dt3);
                    x.f1.run(o);
                    s = x.f1.lp;
                    if (p.drive > 0) s = sat(s * p.drive) * driveNorm;
                    break;
                }
                case Kind::FM: {
                    float mod = std::sin(TWO_PI_F * x.phm) * idx;
                    s = std::sin(TWO_PI_F * x.ph1 + mod);
                    adv(x.ph1, dt1);
                    adv(x.phm, dtm);
                    break;
                }
                case Kind::Organ: {
                    float w = TWO_PI_F * x.ph1;
                    s = (std::sin(w) + 0.5f * std::sin(2 * w) + 0.33f * std::sin(3 * w) + 0.25f * std::sin(4 * w)) * 0.48f;
                    adv(x.ph1, dt1);
                    break;
                }
                case Kind::Pluck: {
                    int di = (int)ksD;
                    float fr = ksD - di;
                    int w = x.ksW;
                    float a0 = x.ks[(w - di) & KS_MASK], a1 = x.ks[(w - di - 1) & KS_MASK], a2 = x.ks[(w - di - 2) & KS_MASK];
                    float r0 = a0 + (a1 - a0) * fr;
                    float r1 = a1 + (a2 - a1) * fr;
                    float y = ksG * ((1.0f - ksS) * r0 + ksS * r1);
                    x.ks[w & KS_MASK] = y;
                    x.ksW = (w + 1) & KS_MASK;
                    s = y;
                    if (p.drive > 0) {
                        s = sat(s * p.drive);
                        x.f1.run(s);
                        s = x.f1.lp;
                    }
                    break;
                }
                case Kind::Choir: {
                    float o = wave(W_SAW, x.ph1, dt1) + wave(W_SAW, x.ph2, dt2);
                    adv(x.ph1, dt1);
                    adv(x.ph2, dt2);
                    x.f1.run(o);
                    x.f2.run(o);
                    s = x.f1.bp * 0.9f + x.f2.bp * 0.55f + o * 0.04f;
                    break;
                }
                default:
                    s = 0;
                    break;
            }
            // amplitude envelope
            switch (x.stage) {
                case 0:
                    x.env += p.attackInc;
                    if (x.env >= 1.0f) {
                        x.env = 1.0f;
                        x.stage = 1;
                    }
                    break;
                case 1:
                    x.env = p.sustain + (x.env - p.sustain) * p.decayCoef;
                    break;
                default:
                    x.env *= p.releaseCoef;
                    break;
            }
            float e = x.env;
            if (x.killing) {
                x.kill -= 200.0f * isr;
                if (x.kill <= 0) {
                    x.active = false;
                    return;
                }
                e *= x.kill;
            }
            float y = s * e * a;
            bufL[i] += y * gl;
            bufR[i] += y * gr;
            bufRev[i] += y * send;
        }
        x.fenv *= std::pow(p.fdecayCoef, (float)n);
        x.t += n * isr;
        bool dead = (x.stage == 2 && x.env < 1e-4f) || (x.stage == 1 && p.sustain <= 0.0f && x.env < 1e-4f);
        if (!x.f1.finite() || !x.f2.finite() || !std::isfinite(x.env)) dead = true;
        if (dead) x.active = false;
    }

    static float comb(Delay& d, float in, float fb, float damp) {
        float y = d.buf[d.pos];
        d.store = y * (1.0f - damp) + d.store * damp;
        d.buf[d.pos] = in + d.store * fb;
        if (++d.pos >= d.len) d.pos = 0;
        return y;
    }
    static float allpass(Delay& d, float in) {
        float b = d.buf[d.pos];
        float y = b - in;
        d.buf[d.pos] = in + b * 0.5f;
        if (++d.pos >= d.len) d.pos = 0;
        return y;
    }

    void render(float* out, int frames) {
        const float master = 0.6f;
        const float thresh = 0.89f;
        int done = 0;
        while (done < frames) {
            while (playing && toNext <= 0) step();
            int n = std::min(BLOCK, frames - done);
            if (playing) {
                int until = (int)std::ceil(toNext);
                if (until < n) n = std::max(1, until);
            }
            std::memset(bufL, 0, sizeof(float) * n);
            std::memset(bufR, 0, sizeof(float) * n);
            std::memset(bufRev, 0, sizeof(float) * n);
            for (Voice& x : v)
                if (x.active) renderVoice(x, n);
            for (int i = 0; i < n; ++i) {
                float in = bufRev[i] * 0.06f;
                float l = 0, r = 0;
                for (int k = 0; k < 4; ++k) {
                    l += comb(combL[k], in, 0.80f, 0.3f);
                    r += comb(combR[k], in, 0.80f, 0.3f);
                }
                for (int k = 0; k < 2; ++k) {
                    l = allpass(apL[k], l);
                    r = allpass(apR[k], r);
                }
                float L = (bufL[i] + l * 0.6f) * master * volume;
                float R = (bufR[i] + r * 0.6f) * master * volume;
                if (!std::isfinite(L) || !std::isfinite(R)) L = R = 0;
                float pk = std::max(std::fabs(L), std::fabs(R));
                limEnv = pk > limEnv ? pk : limEnv * limRel + pk * (1.0f - limRel);
                float g = limEnv > thresh ? thresh / limEnv : 1.0f;
                out[2 * (done + i)] += L * g;
                out[2 * (done + i) + 1] += R * g;
            }
            if (playing) toNext -= n;
            done += n;
        }
    }

    bool load(const std::vector<uint8_t>& mus) {
        if (mus.size() < 16 || std::memcmp(mus.data(), "MUS\x1A", 4) != 0) return false;
        size_t len = mus[4] | (mus[5] << 8);
        size_t st = mus[6] | (mus[7] << 8);
        if (st >= mus.size()) return false;
        song = mus;
        start = st;
        end = std::min(mus.size(), st + len);
        if (len == 0) end = mus.size();
        pos = start;
        return true;
    }
};

// ---------------------------------------------------------------------------

MusicSynth::MusicSynth(int sampleRate) : impl_(new Impl(sampleRate)) {}

MusicSynth::~MusicSynth() { delete impl_; }

bool MusicSynth::play(const std::vector<uint8_t>& mus, bool loop) {
    Impl& m = *impl_;
    for (Voice& x : m.v)
        if (x.active) x.killing = true;
    m.playing = false;
    if (!m.load(mus)) return false;
    m.resetChannels();
    m.looping = loop;
    m.toNext = 0;
    m.playing = true;
    return true;
}

void MusicSynth::stop() {
    impl_->playing = false;
    impl_->releaseAll();
}

bool MusicSynth::isPlaying() const { return impl_->playing; }

void MusicSynth::setVolume(float v) { impl_->volume = std::clamp(v, 0.0f, 1.0f); }

void MusicSynth::render(float* out, int frames) { impl_->render(out, frames); }
