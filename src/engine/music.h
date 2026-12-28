// MUS (DMX music format) player with a built-in software synthesizer.
// Interface is fixed (see docs/CONTRACTS.md); implementation lives in music.cpp.
//
// Threading: the engine calls every method with its audio lock held, so the
// implementation does not need its own locking.
#pragma once
#include <cstdint>
#include <vector>

class MusicSynth {
public:
    explicit MusicSynth(int sampleRate);
    ~MusicSynth();
    MusicSynth(const MusicSynth&) = delete;
    MusicSynth& operator=(const MusicSynth&) = delete;

    // Parse and start playing a MUS lump (replaces the current song).
    // Returns false if the data is not a valid MUS lump.
    bool play(const std::vector<uint8_t>& mus, bool loop);
    void stop();
    bool isPlaying() const;
    void setVolume(float v);  // 0..1 (default 0.6)

    // ADD `frames` interleaved stereo float frames (L,R) into `out`.
    // Output should stay roughly within [-1, 1].
    void render(float* out, int frames);

private:
    struct Impl;
    Impl* impl_;
};
