// BSP node builder for classic WAD maps: produces SEGS, SSECTORS, NODES,
// BLOCKMAP and REJECT from VERTEXES/LINEDEFS/SIDEDEFS.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace nb {

struct Vertex { int x, y; };
struct Line { int v1, v2; int side[2]; };  // sidedef indices, -1 = none
struct Seg { int v1, v2; int angle; int line; int dir; int offset; };  // angle: 16-bit BAM
struct SubSector { int numSegs, firstSeg; };
enum { BOXTOP, BOXBOTTOM, BOXLEFT, BOXRIGHT };
struct Node {
    int x, y, dx, dy;
    int bbox[2][4];   // [0] = right/front child, [1] = left/back child
    int child[2];     // bit 15 set = subsector index
};

struct Input {
    std::vector<Vertex> vertices;
    std::vector<Line> lines;
    std::vector<int> sideSector;  // sector of each sidedef
};

struct Output {
    std::vector<Vertex> vertices;  // input vertices followed by split vertices
    std::vector<Seg> segs;
    std::vector<SubSector> subsectors;
    std::vector<Node> nodes;  // root is the last node
};

bool buildNodes(const Input& in, Output& out, std::string* err = nullptr);
std::vector<uint8_t> buildBlockmap(const std::vector<Vertex>& vertices, const std::vector<Line>& lines);
std::vector<uint8_t> buildReject(int numSectors);

// Lump serialisation.
std::vector<uint8_t> vertexesLump(const std::vector<Vertex>& v);
std::vector<uint8_t> segsLump(const std::vector<Seg>& s);
std::vector<uint8_t> ssectorsLump(const std::vector<SubSector>& s);
std::vector<uint8_t> nodesLump(const std::vector<Node>& n);

}  // namespace nb
