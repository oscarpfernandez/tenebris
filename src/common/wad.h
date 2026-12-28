// WAD file access (reading for the engine, writing for tools).
//
// WAD layout: 12-byte header ("IWAD"/"PWAD", int32 lump count, int32 directory
// offset) followed by lump data and a directory of 16-byte entries
// (int32 offset, int32 size, char name[8]). All integers are little-endian.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ---- little-endian helpers -------------------------------------------------
inline int16_t rd16(const uint8_t* p) { return (int16_t)(p[0] | (p[1] << 8)); }
inline uint16_t rdu16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline int32_t rd32(const uint8_t* p) {
    return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

// Upper-cases and truncates to 8 characters (lump / texture / flat names).
std::string toLumpName(const std::string& s);
// Reads a fixed 8-byte name field (NUL padded) and upper-cases it.
std::string readName8(const uint8_t* p);

// Little-endian byte buffer builder used when writing lumps.
struct ByteWriter {
    std::vector<uint8_t> d;
    void u8(int v) { d.push_back((uint8_t)v); }
    void s16(int v) { d.push_back((uint8_t)(v & 0xFF)); d.push_back((uint8_t)((v >> 8) & 0xFF)); }
    void s32(int32_t v) {
        uint32_t u = (uint32_t)v;
        for (int i = 0; i < 4; ++i) d.push_back((uint8_t)((u >> (8 * i)) & 0xFF));
    }
    void name8(const std::string& s);  // writes exactly 8 bytes, NUL padded
    void bytes(const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        d.insert(d.end(), b, b + n);
    }
    size_t size() const { return d.size(); }
};

struct LumpInfo {
    std::string name;
    int file = 0;
    uint32_t pos = 0, size = 0;
};

// A stack of loaded WAD files. Later files override lumps of earlier ones.
class WadSystem {
public:
    bool addFile(const std::string& path, std::string& err);
    int count() const { return (int)lumps_.size(); }
    // Index of the last lump with this name, or -1.
    int find(const std::string& name) const;
    const LumpInfo& info(int i) const { return lumps_[i]; }
    const std::string& name(int i) const { return lumps_[i].name; }
    const uint8_t* data(int i) const;
    size_t size(int i) const { return lumps_[i].size; }
    std::vector<uint8_t> read(int i) const;
    std::string readText(int i) const;
    // All non-empty lumps located between any start marker and any end marker
    // (e.g. {"F_START","FF_START"} / {"F_END","FF_END"}), in directory order.
    std::vector<int> namespaceLumps(const std::vector<std::string>& starts,
                                    const std::vector<std::string>& ends) const;
    bool isIWAD(int file) const { return iwad_[file]; }
    const std::string& filePath(int file) const { return paths_[file]; }
    int fileCount() const { return (int)files_.size(); }

private:
    std::vector<std::vector<uint8_t>> files_;
    std::vector<std::string> paths_;
    std::vector<bool> iwad_;
    std::vector<LumpInfo> lumps_;
};

// Builds a WAD file from lumps added in order.
class WadWriter {
public:
    void add(const std::string& name, const std::vector<uint8_t>& data);
    void add(const std::string& name, const std::string& text);
    void marker(const std::string& name) { add(name, std::vector<uint8_t>()); }
    bool write(const std::string& path, bool iwad = true) const;
    size_t count() const { return lumps_.size(); }
    bool has(const std::string& name) const;

    struct Entry {
        std::string name;
        std::vector<uint8_t> data;
    };
    const std::vector<Entry>& entries() const { return lumps_; }

private:
    std::vector<Entry> lumps_;
};
