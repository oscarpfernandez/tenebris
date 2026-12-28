// Software renderer: BSP traversal, solid-segment clipping, textured walls,
// visplanes (floors/ceilings), sky, depth-sorted clipped sprites, masked
// mid-textures and first-person weapon sprites. Renders into an 8-bit
// palettised framebuffer.
#pragma once
#include <cstdint>
#include <vector>

struct Actor;
struct Seg;
struct Sector;
struct Patch;
struct Player;

struct ViewParams {
    double x = 0, y = 0, z = 0, angle = 0;
    int extralight = 0;
    int fixedColormap = -1;
    const Actor* viewActor = nullptr;
    double lerp = 1.0;  // actor position interpolation factor
};

class Renderer {
public:
    void init(int width, int height);
    void renderView(const ViewParams& v);
    void drawPlayerSprites(const Player& p);
    int width() const { return W; }
    int height() const { return H; }
    uint8_t* pixels() { return frame.data(); }
    int clearColor = 0;  // debug: fill value before rendering (hole detection)

    // 2D helpers (virtual 320x200 coordinates scaled to the framebuffer)
    void drawPatchVirtual(const Patch* p, double x, double y, const uint8_t* cmap, bool useOffsets = true);
    void fillRect(int x, int y, int w, int h, uint8_t color);
    void darken(int amount);  // applies a darker colormap over the frame

private:
    int W = 0, H = 0;
    std::vector<uint8_t> frame;
    double centerX = 0, centerY = 0, projX = 0, projY = 0;

    // view
    double vx = 0, vy = 0, vz = 0, vangle = 0, vcos = 1, vsin = 0, lerp = 1;
    int extralight = 0, fixedcm = -1;
    const Actor* viewActor = nullptr;
    int frameCount = 0;

    std::vector<int16_t> ceilingClip, floorClip;
    struct Range { int first, last; };
    std::vector<Range> solid;

    struct PlaneKey {
        double height = 0;
        int pic = 0, light = 0;
        double xoff = 0, yoff = 0;  // scrolling flat offsets
        int skyLine = -1;           // MBF sky transfer source line
        bool operator==(const PlaneKey& o) const {
            return height == o.height && pic == o.pic && light == o.light && xoff == o.xoff && yoff == o.yoff &&
                   skyLine == o.skyLine;
        }
    };
    struct Plane {
        PlaneKey key;
        double height;
        int pic, light;
        int minx, maxx;
        std::vector<int16_t> top, bottom;  // indexed x+1
    };
    std::vector<Plane> planes;
    int numPlanes = 0;
    std::vector<int> spanStart;

    struct DrawSeg {
        const Seg* seg;
        int x1, x2;
        double minz, maxz;
        int silhouette;
        double bsil, tsil;
        int topClip, botClip;  // offsets into clipPool; -2 = fully clipped, -1 = none
        int maskedCol;         // offset into maskPool or -1
        int zcol;              // offset into zPool
    };
    std::vector<DrawSeg> drawSegs;
    std::vector<int16_t> clipPool;
    std::vector<float> maskPool, zPool;

    struct VisSprite {
        int x1, x2;
        double depth, gx, gy, gz, gzt;
        double scale, startu, ustep, texmid;
        const Patch* patch;
        const uint8_t* cmap;
        bool shadow;
        bool translucent;
    };
    std::vector<VisSprite> vissprites;
    std::vector<int16_t> sprClipTop, sprClipBot;

    // current seg being rendered
    struct CurSeg {
        const Seg* seg;
        double ax, az, bx, bz;  // view-space endpoints
        int floorPlane, ceilPlane;
    } cur{};
    int floorPlane = -1, ceilPlane = -1;

    void transform(double wx, double wy, double& tx, double& tz) const {
        double dx = wx - vx, dy = wy - vy;
        tz = dx * vcos + dy * vsin;
        tx = dx * vsin - dy * vcos;
    }
    void renderBSP(int node);
    bool checkBBox(const double* bbox) const;
    void renderSubsector(int num);
    void addLine(const Seg* seg);
    void clipSolid(int first, int last);
    void clipPass(int first, int last);
    void storeWallRange(int start, int stop);
    int findPlane(PlaneKey k);
    int checkPlane(int pi, int start, int stop);
    int newPlane(const PlaneKey& k);
    PlaneKey floorKey(const Sector* s) const;
    PlaneKey ceilKey(const Sector* s) const;
    void drawPlanes();
    void makeSpans(int x, int t1, int b1, int t2, int b2, const Plane& p, const uint8_t* flat, int lightnum);
    void mapPlane(int y, int x1, int x2, const Plane& p, const uint8_t* flat, int lightnum);
    void drawSky(const Plane& p);
    void addSprites(Sector* sec);
    void projectSprite(const Actor* a);
    void drawMasked();
    void drawSprite(const VisSprite& spr);
    void renderMaskedSegRange(DrawSeg& ds, int x1, int x2);
    void drawWallColumn(int x, int y1, int y2, int texnum, double u, double texmid, double iscale, const uint8_t* cmap);
    const uint8_t* wallColormap(int lightnum, double z) const;
    const uint8_t* planeColormap(int lightnum, double z) const;
};

extern Renderer g_render;
