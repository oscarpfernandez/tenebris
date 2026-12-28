#include "sound.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

#include "actor.h"
#include "defs.h"
#include "music.h"

SoundSystem g_sound;

namespace {

constexpr int RATE = 44100;
constexpr int NUMCHANNELS = 16;

struct Sfx {
    std::vector<float> data;
    int rate = 11025;
};
std::map<std::string, std::unique_ptr<Sfx>> s_cache;

struct Channel {
    const Sfx* sfx = nullptr;
    double pos = 0, step = 0;
    float l = 0, r = 0;
    const Actor* origin = nullptr;
    const void* key = nullptr;
    double x = 0, y = 0;
    bool positional = false;
};
Channel s_ch[NUMCHANNELS];
MusicSynth* s_music = nullptr;
bool s_sfxEnabled = true;
double s_lx = 0, s_ly = 0, s_langle = 0;
const Actor* s_listener = nullptr;
float s_sfxGain = 0.6f;
std::vector<float> s_mix;

const Sfx* loadSfx(const std::string& name) {
    auto it = s_cache.find(name);
    if (it != s_cache.end()) return it->second.get();
    std::unique_ptr<Sfx> s;
    int l = g_wad.find(name);
    if (l >= 0 && g_wad.size(l) >= 8) {
        const uint8_t* d = g_wad.data(l);
        if (rdu16(d) == 3) {
            s = std::make_unique<Sfx>();
            s->rate = rdu16(d + 2) ? rdu16(d + 2) : 11025;
            size_t n = (uint32_t)rd32(d + 4);
            n = std::min(n, g_wad.size(l) - 8);
            size_t start = 0, end = n;
            if (n > 32) { start = 16; end = n - 16; }
            s->data.reserve(end - start);
            for (size_t i = start; i < end; ++i) s->data.push_back((d[8 + i] - 128) / 128.0f);
        }
    }
    if (!s && !name.empty()) logMsg("sound: missing sound lump '%s'\n", name.c_str());
    Sfx* r = s.get();
    s_cache[name] = std::move(s);
    return r;
}

void computeGains(Channel& c) {
    if (!c.positional) {
        c.l = c.r = 1;
        return;
    }
    if (c.origin) {
        c.x = c.origin->x;
        c.y = c.origin->y;
        if (c.origin == s_listener) {
            c.l = c.r = 1;
            return;
        }
    }
    double dx = c.x - s_lx, dy = c.y - s_ly;
    double dist = std::sqrt(dx * dx + dy * dy);
    double vol = dist < 160 ? 1.0 : dist > 1200 ? 0.0 : (1200 - dist) / 1040.0;
    double sep = dist < 1 ? 0 : std::sin(std::atan2(dy, dx) - s_langle) * 0.75;
    c.l = (float)(vol * std::min(1.0, 1 + sep));
    c.r = (float)(vol * std::min(1.0, 1 - sep));
}

void audioCallback(void*, Uint8* stream, int len) {
    int frames = len / 4;
    if ((int)s_mix.size() < frames * 2) s_mix.resize(frames * 2);
    std::fill(s_mix.begin(), s_mix.begin() + frames * 2, 0.0f);
    for (Channel& c : s_ch) {
        if (!c.sfx) continue;
        const std::vector<float>& d = c.sfx->data;
        size_t n = d.size();
        float gl = c.l * s_sfxGain, gr = c.r * s_sfxGain;
        for (int f = 0; f < frames; ++f) {
            size_t i = (size_t)c.pos;
            if (i + 1 >= n) {
                c.sfx = nullptr;
                break;
            }
            float t = (float)(c.pos - i);
            float s = d[i] + (d[i + 1] - d[i]) * t;
            s_mix[f * 2] += s * gl;
            s_mix[f * 2 + 1] += s * gr;
            c.pos += c.step;
        }
    }
    if (s_music) s_music->render(s_mix.data(), frames);
    int16_t* out = (int16_t*)stream;
    for (int i = 0; i < frames * 2; ++i) {
        float v = s_mix[i];
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        out[i] = (int16_t)(v * 32000);
    }
}

}  // namespace

bool SoundSystem::init(bool sfx, bool music) {
    if (!sfx && !music) return false;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        logMsg("sound: SDL audio init failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_AudioSpec want{}, have{};
    want.freq = RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = audioCallback;
    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!device_) {
        logMsg("sound: cannot open audio device: %s\n", SDL_GetError());
        return false;
    }
    s_sfxEnabled = sfx;
    if (music) s_music = new MusicSynth(RATE);
    setSfxVolume(sfxVol_);
    setMusicVolume(musVol_);
    SDL_PauseAudioDevice(device_, 0);
    logMsg("sound: %d Hz stereo, sfx %s, music %s\n", have.freq, sfx ? "on" : "off", music ? "on" : "off");
    return true;
}

void SoundSystem::shutdown() {
    if (!device_) return;
    SDL_CloseAudioDevice(device_);
    device_ = 0;
    delete s_music;
    s_music = nullptr;
}

void SoundSystem::startSound(const Actor* origin, const std::string& lump) {
    if (!device_ || !s_sfxEnabled || lump.empty()) return;
    const Sfx* s = loadSfx(lump);
    if (!s || s->data.size() < 2) return;
    SDL_LockAudioDevice(device_);
    Channel c;
    c.sfx = s;
    c.step = s->rate / (double)RATE;
    c.origin = origin;
    c.key = origin;
    c.positional = origin != nullptr;
    computeGains(c);
    if (!c.positional || c.l > 0 || c.r > 0) {
        int slot = -1;
        if (origin)
            for (int i = 0; i < NUMCHANNELS; ++i)
                if (s_ch[i].sfx && s_ch[i].key == origin) slot = i;
        for (int i = 0; i < NUMCHANNELS && slot < 0; ++i)
            if (!s_ch[i].sfx) slot = i;
        if (slot < 0) {
            float best = 1e9f;
            for (int i = 0; i < NUMCHANNELS; ++i) {
                float v = s_ch[i].l + s_ch[i].r;
                if (v < best) { best = v; slot = i; }
            }
        }
        s_ch[slot] = c;
    }
    SDL_UnlockAudioDevice(device_);
}

void SoundSystem::startSoundAt(double x, double y, const std::string& lump, const void* key) {
    if (!device_ || !s_sfxEnabled || lump.empty()) return;
    const Sfx* s = loadSfx(lump);
    if (!s || s->data.size() < 2) return;
    SDL_LockAudioDevice(device_);
    Channel c;
    c.sfx = s;
    c.step = s->rate / (double)RATE;
    c.key = key;
    c.x = x;
    c.y = y;
    c.positional = true;
    computeGains(c);
    if (c.l > 0 || c.r > 0) {
        int slot = -1;
        for (int i = 0; i < NUMCHANNELS; ++i)
            if (s_ch[i].sfx && key && s_ch[i].key == key) slot = i;
        for (int i = 0; i < NUMCHANNELS && slot < 0; ++i)
            if (!s_ch[i].sfx) slot = i;
        if (slot < 0) slot = 0;
        s_ch[slot] = c;
    }
    SDL_UnlockAudioDevice(device_);
}

void SoundSystem::updateListener(double x, double y, double angle, const Actor* listener) {
    if (!device_) return;
    SDL_LockAudioDevice(device_);
    s_lx = x;
    s_ly = y;
    s_langle = angle;
    s_listener = listener;
    for (Channel& c : s_ch)
        if (c.sfx && c.positional) computeGains(c);
    SDL_UnlockAudioDevice(device_);
}

void SoundSystem::actorRemoved(const Actor* a) {
    if (!device_) return;
    SDL_LockAudioDevice(device_);
    for (Channel& c : s_ch) {
        if (c.origin == a) {
            c.x = a->x;
            c.y = a->y;
            c.origin = nullptr;
        }
        if (c.key == a) c.key = nullptr;
    }
    if (s_listener == a) s_listener = nullptr;
    SDL_UnlockAudioDevice(device_);
}

void SoundSystem::stopAll() {
    if (!device_) return;
    SDL_LockAudioDevice(device_);
    for (Channel& c : s_ch) c = Channel();
    SDL_UnlockAudioDevice(device_);
}

void SoundSystem::playMusic(const std::string& lump, bool loop) {
    if (!device_ || !s_music) return;
    if (lump == currentMusic_) return;
    int l = lump.empty() ? -1 : g_wad.find(lump);
    if (l < 0) return;  // keep whatever is playing
    SDL_LockAudioDevice(device_);
    if (!s_music->play(g_wad.read(l), loop)) logMsg("sound: '%s' is not a MUS lump\n", lump.c_str());
    SDL_UnlockAudioDevice(device_);
    currentMusic_ = lump;
}

void SoundSystem::stopMusic() {
    if (!device_ || !s_music) return;
    SDL_LockAudioDevice(device_);
    s_music->stop();
    SDL_UnlockAudioDevice(device_);
    currentMusic_.clear();
}

void SoundSystem::setSfxVolume(int v) {
    sfxVol_ = std::clamp(v, 0, 15);
    s_sfxGain = 0.75f * sfxVol_ / 15.0f;
}

void SoundSystem::setMusicVolume(int v) {
    musVol_ = std::clamp(v, 0, 15);
    if (!device_ || !s_music) return;
    SDL_LockAudioDevice(device_);
    s_music->setVolume(musVol_ / 15.0f);
    SDL_UnlockAudioDevice(device_);
}
