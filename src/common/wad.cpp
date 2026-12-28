#include "wad.h"

#include <cctype>
#include <cstdio>
#include <cstring>

std::string toLumpName(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size() && r.size() < 8; ++i) r += (char)toupper((unsigned char)s[i]);
    return r;
}

std::string readName8(const uint8_t* p) {
    std::string r;
    for (int i = 0; i < 8 && p[i]; ++i) r += (char)toupper(p[i]);
    return r;
}

void ByteWriter::name8(const std::string& s) {
    std::string n = toLumpName(s);
    for (int i = 0; i < 8; ++i) u8(i < (int)n.size() ? n[i] : 0);
}

// ---------------------------------------------------------------------------

bool WadSystem::addFile(const std::string& path, std::string& err) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        err = "cannot open '" + path + "'";
        return false;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d(len > 0 ? (size_t)len : 0);
    size_t got = d.empty() ? 0 : fread(d.data(), 1, d.size(), f);
    fclose(f);
    if (got != d.size() || d.size() < 12) {
        err = "'" + path + "' is too small or unreadable";
        return false;
    }
    bool iwad = memcmp(d.data(), "IWAD", 4) == 0;
    if (!iwad && memcmp(d.data(), "PWAD", 4) != 0) {
        err = "'" + path + "' is not a WAD file";
        return false;
    }
    int32_t n = rd32(d.data() + 4);
    int32_t dir = rd32(d.data() + 8);
    if (n < 0 || dir < 0 || (uint64_t)dir + (uint64_t)n * 16 > d.size()) {
        err = "'" + path + "' has a corrupt directory";
        return false;
    }
    int fileIndex = (int)files_.size();
    for (int i = 0; i < n; ++i) {
        const uint8_t* e = d.data() + dir + i * 16;
        LumpInfo li;
        li.pos = (uint32_t)rd32(e);
        li.size = (uint32_t)rd32(e + 4);
        li.name = readName8(e + 8);
        li.file = fileIndex;
        if ((uint64_t)li.pos + li.size > d.size()) li.size = 0;  // truncated lump
        lumps_.push_back(li);
    }
    files_.push_back(std::move(d));
    paths_.push_back(path);
    iwad_.push_back(iwad);
    return true;
}

int WadSystem::find(const std::string& name) const {
    std::string n = toLumpName(name);
    for (int i = (int)lumps_.size() - 1; i >= 0; --i)
        if (lumps_[i].name == n) return i;
    return -1;
}

const uint8_t* WadSystem::data(int i) const {
    const LumpInfo& l = lumps_[i];
    return files_[l.file].data() + l.pos;
}

std::vector<uint8_t> WadSystem::read(int i) const {
    const uint8_t* p = data(i);
    return std::vector<uint8_t>(p, p + lumps_[i].size);
}

std::string WadSystem::readText(int i) const {
    const uint8_t* p = data(i);
    return std::string((const char*)p, lumps_[i].size);
}

std::vector<int> WadSystem::namespaceLumps(const std::vector<std::string>& starts,
                                           const std::vector<std::string>& ends) const {
    std::vector<int> out;
    bool inside = false;
    for (int i = 0; i < (int)lumps_.size(); ++i) {
        const std::string& n = lumps_[i].name;
        bool isStart = false, isEnd = false;
        for (auto& s : starts) isStart |= (n == s);
        for (auto& e : ends) isEnd |= (n == e);
        if (isStart) { inside = true; continue; }
        if (isEnd) { inside = false; continue; }
        if (inside && lumps_[i].size > 0) out.push_back(i);
    }
    return out;
}

// ---------------------------------------------------------------------------

void WadWriter::add(const std::string& name, const std::vector<uint8_t>& data) {
    lumps_.push_back({toLumpName(name), data});
}

void WadWriter::add(const std::string& name, const std::string& text) {
    lumps_.push_back({toLumpName(name), std::vector<uint8_t>(text.begin(), text.end())});
}

bool WadWriter::has(const std::string& name) const {
    std::string n = toLumpName(name);
    for (auto& l : lumps_)
        if (l.name == n) return true;
    return false;
}

bool WadWriter::write(const std::string& path, bool iwad) const {
    ByteWriter w;
    w.bytes(iwad ? "IWAD" : "PWAD", 4);
    w.s32((int32_t)lumps_.size());
    w.s32(0);  // patched below
    std::vector<uint32_t> pos;
    for (auto& l : lumps_) {
        pos.push_back((uint32_t)w.size());
        w.bytes(l.data.data(), l.data.size());
    }
    uint32_t dir = (uint32_t)w.size();
    for (size_t i = 0; i < lumps_.size(); ++i) {
        w.s32((int32_t)(lumps_[i].data.empty() ? 0 : pos[i]));
        w.s32((int32_t)lumps_[i].data.size());
        w.name8(lumps_[i].name);
    }
    for (int i = 0; i < 4; ++i) w.d[8 + i] = (uint8_t)((dir >> (8 * i)) & 0xFF);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(w.d.data(), 1, w.d.size(), f) == w.d.size();
    fclose(f);
    return ok;
}
