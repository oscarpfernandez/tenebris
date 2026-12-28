// Sound effects mixer (positional, stereo) and music playback via SDL audio.
#pragma once
#include <string>

struct Actor;

class SoundSystem {
public:
    bool init(bool sfx, bool music);
    void shutdown();
    bool active() const { return device_ != 0; }

    // origin == nullptr: full volume, centred (UI / the player's own sounds)
    void startSound(const Actor* origin, const std::string& lump);
    // positional sound at a fixed point; `key` identifies the emitter (one sound per key)
    void startSoundAt(double x, double y, const std::string& lump, const void* key);
    void updateListener(double x, double y, double angle, const Actor* listener);
    void actorRemoved(const Actor* a);
    void stopAll();

    void playMusic(const std::string& lump, bool loop = true);
    void stopMusic();
    void setSfxVolume(int v);    // 0..15
    void setMusicVolume(int v);  // 0..15
    int sfxVolume() const { return sfxVol_; }
    int musicVolume() const { return musVol_; }

private:
    unsigned device_ = 0;
    int sfxVol_ = 12, musVol_ = 9;
    std::string currentMusic_;
};

extern SoundSystem g_sound;
