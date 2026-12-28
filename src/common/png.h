// Minimal dependency-free PNG writer (uncompressed deflate blocks).
// Used for engine screenshots and tool previews.
#pragma once
#include <cstdint>
#include <string>

// rgb: width*height*3 bytes, row-major, top row first.
bool writePNG(const std::string& path, int width, int height, const uint8_t* rgb);
