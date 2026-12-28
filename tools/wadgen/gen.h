// Demo WAD generator: one function per content area. See docs/CONTRACTS.md.
#pragma once
#include <string>

#include "../../src/common/wad.h"

// Directory for optional PNG previews ("" = no previews). Set by `-preview`.
extern std::string g_previewDir;

void genPalette(WadWriter& w);   // PLAYPAL, COLORMAP
void genMaps(WadWriter& w);      // MAP01, MAP02 ... (with BSP nodes)
void genSounds(WadWriter& w);    // DS* sound lumps
void genMusic(WadWriter& w);     // D_* MUS lumps
void genGraphics(WadWriter& w);  // TITLEPIC, P_START..P_END, PNAMES, TEXTURE1, F_START..F_END
void genSprites(WadWriter& w);   // S_START..S_END
