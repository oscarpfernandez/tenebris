// Save games and checkpoints: the complete level state (geometry changes, moving
// sectors, lights, switches, every actor, the player and RNG) in a versioned binary
// file, tied to the exact set of loaded WAD files.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Little binary writer / bounds-checked reader used by the save format.
class SaveWriter {
public:
    std::vector<uint8_t> d;
    void u8(int v) { d.push_back((uint8_t)v); }
    void i32(int32_t v) { raw(&v, 4); }
    void i64(int64_t v) { raw(&v, 8); }
    void f64(double v) { raw(&v, 8); }
    void str(const std::string& s) {
        i32((int32_t)s.size());
        raw(s.data(), s.size());
    }
    void raw(const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        d.insert(d.end(), b, b + n);
    }
};

class SaveReader {
public:
    SaveReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    bool ok() const { return ok_; }
    int u8() { uint8_t v = 0; raw(&v, 1); return v; }
    int32_t i32() { int32_t v = 0; raw(&v, 4); return v; }
    int64_t i64() { int64_t v = 0; raw(&v, 8); return v; }
    double f64() { double v = 0; raw(&v, 8); return v; }
    std::string str() {
        int32_t n = i32();
        if (n < 0 || (size_t)n > n_ - pos_) { ok_ = false; return ""; }
        std::string s((const char*)p_ + pos_, (size_t)n);
        pos_ += (size_t)n;
        return s;
    }
    void raw(void* out, size_t n) {
        if (!ok_ || n > n_ - pos_) { ok_ = false; memset(out, 0, n); return; }
        memcpy(out, p_ + pos_, n);
        pos_ += n;
    }

private:
    const uint8_t* p_;
    size_t n_, pos_ = 0;
    bool ok_ = true;
};

namespace savegame {

constexpr int NUM_SLOTS = 6;

// Slots: "1".."6", "quick", "auto" (checkpoint).
struct Info {
    bool exists = false;
    bool compatible = false;
    std::string description, map;
    int64_t time = 0;
};

void setDirectory(const std::string& dir);
const std::string& directory();
Info info(const std::string& slot);
std::string newestSlot(const std::vector<std::string>& slots);  // "" if none
std::string label(const std::string& slot);                    // menu text for a slot

bool save(const std::string& slot, const std::string& description, std::string& err);
bool load(const std::string& slot, std::string& err);
std::string autoDescription();

}  // namespace savegame

// Implemented in specials.cpp (thinker types are private there).
void saveThinkers(SaveWriter& w);
bool loadThinkers(SaveReader& r);
