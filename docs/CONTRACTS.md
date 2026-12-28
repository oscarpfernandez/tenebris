# Internal contracts: engine <-> demo WAD generator

The demo WAD (`tenebris.wad`) is produced by `build/wadgen` from code in
`tools/wadgen/` plus the text files in `assets/`. All content is original and
procedurally generated. This file pins down the names both sides rely on.

## Source ownership

| Area | Files |
|---|---|
| WAD I/O, PNG, node builder | `src/common/*` |
| Engine | `src/engine/*` |
| MUS synthesizer (engine side) | `src/engine/music.h` (fixed interface), `src/engine/music.cpp` |
| MUS -> WAV test tool | `tools/musrender/main.cpp` (`make build/musrender`) |
| wadgen driver + maps | `tools/wadgen/main.cpp`, `gen.h`, `gen_maps.cpp`, `mapbuild.*` |
| Palette / COLORMAP / PLAYPAL, textures, flats, sky, TITLEPIC | `tools/wadgen/art.*`, `gen_palette.cpp`, `gen_textures.cpp` |
| Sprites (monsters, items, weapons, effects) + actor defs | `tools/wadgen/gen_sprites.cpp`, `assets/thingdef.txt`, `assets/animdefs.txt` |
| Sound effects + music composition | `tools/wadgen/gen_sounds.cpp`, `gen_music.cpp` |

`tools/wadgen/gen.h` declares one function per area; `main.cpp` calls them in
this lump order: `genPalette`, text lumps (THINGDEF, ANIMDEFS), `genMaps`,
`genSounds`, `genMusic`, `genGraphics`, `genSprites`.
`g_previewDir` (set with `wadgen -preview <dir>`) is where generators may write
PNG previews for inspection.

## Lump formats (standard WAD formats)

* `PLAYPAL`: 14 palettes x 256 RGB. 0 normal, 1-8 increasing red (damage),
  9-12 increasing yellow (pickup), 13 green (radiation).
* `COLORMAP`: 34 x 256. 0-31 light levels bright -> dark, 32 invulnerability
  (inverted grey), 33 all black.
* Patches / sprites: picture format (width, height, leftoffset, topoffset,
  column offsets, posts). Sprites between `S_START`/`S_END`, flats (64x64 raw)
  between `F_START`/`F_END`, patches between `P_START`/`P_END`.
* `PNAMES` + `TEXTURE1`: standard. The generator may use one patch per texture.
* Sounds: DMX format (u16 3, u16 rate, u32 count, 16 pad bytes, 8-bit unsigned
  samples, 16 pad bytes), 11025 Hz.
* Music: MUS format, channel 15 = percussion.

## Wall textures (name, width x height)

| Name | Size | Description |
|---|---|---|
| `BRICK1` | 64x128 | rust-red brick |
| `BRICK2` | 64x128 | grey stone brick |
| `METAL1` | 64x128 | riveted steel panels |
| `METAL2` | 64x128 | dark metal plates, horizontal seams |
| `TECH1` | 128x128 | computer wall, blinking lights, screens |
| `TECH2` | 64x128 | narrow tech panel with vent |
| `STONE1` | 128x128 | rough natural rock (outdoor cliffs) |
| `STONE2` | 64x128 | cut stone blocks |
| `WOOD1` | 64x128 | wooden planks |
| `PIPE1` | 64x128 | wall of pipes |
| `SUPPORT1` | 32x128 | vertical steel support beam |
| `DOOR1` | 64x128 | heavy metal door |
| `DOOR2` | 128x128 | wide hangar door |
| `DOORTRAK` | 8x128 | door track / jamb |
| `DOORBLU`, `DOORYEL`, `DOORRED` | 64x128 | door with a blue / yellow / red key stripe |
| `SW1METAL` / `SW2METAL` | 64x128 | switch on metal wall, off / on |
| `SW1TECH` / `SW2TECH` | 64x128 | switch on tech wall, off / on |
| `STEP1` | 64x16 | stair riser |
| `LITE1` | 32x128 | glowing light strip |
| `GRATE1` | 64x128 | see-through grate (has transparent holes; used as masked mid texture) |
| `SCREEN1`..`SCREEN3` | 64x64 | animated monitor frames |
| `PLAT1` | 64x64 | lift side with hazard stripes |
| `HAZARD1` | 64x64 | yellow/black hazard stripes |
| `CRATE1` | 64x64 | crate side |
| `EXITSIGN` | 64x16 | glowing "EXIT" sign |
| `SKY1` | 256x128 | sky (horizon around row 100) |
| `FLESH1`..`FLESH3` | 128x128 | MAP03: living flesh wall, 3-frame pulse (veins glow), animated |
| `VEINS1` | 64x128 | MAP03: rotted lab tiles overgrown by flesh with cyan veins |
| `WARDTILE` | 64x128 | MAP03: grimy cracked ward tiles with blood drips |
| `CRYPT1` | 128x128 | MAP03: dark crypt blocks with two candle-lit arched niches |
| `BONEWALL` | 64x128 | MAP03: wall of fused bone fragments |
| `GLASS1` | 64x128 | MAP03: cracked lab window (fully opaque pixels; drawn translucent via Boom 260) |
| `CAGE1` | 64x128 | MAP03: rusted iron bars, transparent gaps (masked mid texture) |
| `SW1FLESH` / `SW2FLESH` | 64x128 | MAP03: organic switch, closed eye (off) / open glowing magenta eye (on) |
| `DOORFLSH` | 64x128 | MAP03: metal door overgrown by flesh |
| `DOORMAG` | 64x128 | MAP03: door with a magenta stripe |
| `CONVWALL` | 64x32 | MAP03: conveyor housing trim, yellow chevrons pointing +x (texture right) |
| `SKYRED` | 256x128 | MAP03: blood-red sky with a large pale moon and spire skyline (MBF sky transfer) |
| `SKY3` | 256x128 | blood-red sky variant (smaller moon); used for MAP21+ by the sky rule |

## Flats (64x64)

`FLOOR1` metal tiles, `FLOOR2` ceramic tiles, `FLOOR3` dark grating,
`CEIL1` ceiling panels, `CEIL2` dark ceiling, `LIGHT1` square light panel,
`LIGHT2` round light, `STEPF1` step tread, `DIRT1` outdoor dirt, `GRASS1`
mossy ground, `ROCK1` rock, `CRATETOP` crate top, `PLATF1` lift top with hazard
border, `TELEPAD` teleporter pad, `EXITF` exit pad, `SLIME1`..`SLIME4` animated
toxic liquid, `LAVA1`..`LAVA4` animated lava, `WATER1`..`WATER4` animated
water, `F_SKY1` sky marker (content irrelevant).

MAP03 flats: `BLOOD1`..`BLOOD4` animated blood pool, `FLESHF1` flesh floor,
`FLESHF2` darker flesh ceiling, `WARDF1` cracked ward floor tiles with a blood
smear, `WARDC1` stained ceiling panels with a dead light, `CRYPTF1` crypt
flagstones, `ICE1` slick ice (Boom friction 223), `CONVEY1` conveyor belt
(chevrons point toward image row 0 = world +y / north in this engine's flat
mapping; scrolled by Boom 251/253), `GLOWF1` bioluminescent fungus floor,
`RUNEF1` glowing magenta sigil floor (exit area).

`ANIMDEFS` (assets/animdefs.txt) animates `SLIME1-4`, `LAVA1-4`, `WATER1-4`,
`BLOOD1-4`, `SCREEN1-3` and `FLESH1-3`.

## Thing type numbers (doomednum)

| # | Actor | # | Actor |
|---|---|---|---|
| 1-4 | player starts (engine) | 14 | teleport destination (engine) |
| 3001 | Trooper — armoured humanoid, hitscan rifle | 3002 | Husk — hulking mutant, melee |
| 3003 | Drone — floating machine, plasma bolts | 3004 | Warden — large boss, fire bolts + melee |
| 3005 | Gunner — armoured soldier, rotary arm-cannon bursts (`GNNR`) | 3006 | Charger — bone-plated quadruped, charges + bites (`CHRG`) |
| 3007 | Leaper — long-limbed pouncer, leaps + claws (`LEAP`) | 3008 | Swarmer — small flying stinger (`SWRM`) |
| 3009 | Spitter — bloated acid-sac biped, 3-glob spread (`SPIT`, glob `ACID`) | 3010 | Mortar — tripod walker, lobbed shells (`MORT`, shell `MSHL`) |
| 3011 | Wretch — pallid scarred crawler, leaps + bites (`WRCH`) | 3012 | Hollowman — tall faceless coat figure, blinks behind you + rakes, translucent (`HOLW`) |
| 3013 | Marionette — floating porcelain puppet, 5-needle fan (`MRNT`, needle `NEDL`) | 3014 | Broodmother — egg-sac arachnid, acid spit + spawns 2 Brood (`BRDM`, spit `BSPT`) |
| 3015 | Brood — spiderling, bites; spawned ones do not count as kills (`BROD`) | 3016 | Shroud — floating translucent wraith, homing soul orbs (`SHRD`, orb `SORB`) |
| 3017 | Abomination — fused-flesh boss, 3-bile spread + ground-pound shockwave (`ABOM`, bile `BLGB`) | | |
| 2001 | Scattergun pickup | 2002 | Pulse rifle pickup |
| 2007 | bullet clip | 2048 | box of bullets |
| 2008 | shells | 2049 | box of shells |
| 2047 | cell pack | 17 | large cell pack |
| 2014 | health vial (+2, max 200) | 2011 | small medkit (+10) |
| 2012 | medkit (+25) | 2013 | overcharge (+100, max 200) |
| 2015 | armor shard (+2, max 200) | 2018 | light armor (100, class 1) |
| 2019 | heavy armor (200, class 2) | 8 | backpack |
| 5 | blue keycard | 6 | yellow keycard |
| 13 | red keycard | 2028 | floor lamp (solid, bright) |
| 2035 | explosive canister (shootable, explodes) | 48 | tall tech column (solid) |
| 30 | short pillar (solid) | 34 | hanging ceiling light (SPAWNCEILING) |

Weapons: `Baton` (slot 1, melee), `Pistol` (slot 2, bullets), `Scattergun`
(slot 3, shells, 7 pellets), `PulseRifle` (slot 4, cells, projectile).
Ammo types: `bullets` (200), `shells` (50), `cells` (300).

## Sound lumps

Used by the engine for map mechanics (fixed names):
`DSDOROPN` `DSDORCLS` (door), `DSBDOPN` `DSBDCLS` (fast door), `DSPSTART`
`DSPSTOP` (lift), `DSSTNMOV` (moving floor/ceiling), `DSSWTCHN` (switch),
`DSSWTCHX` (exit switch), `DSITEMUP` (item), `DSWPNUP` (weapon pickup),
`DSGETPOW` (power-up), `DSNOWAY` (use failed), `DSOOF` (hard landing),
`DSPLPAIN` `DSPLDETH` (player), `DSTELEPT` (teleport), `DSSLOP` (crushed),
`DSSECRET` (secret found).

Used by THINGDEF:
`DSPISTOL` `DSSHOTGN` `DSSCTPMP` (scattergun pump) `DSPULSE` (weapons), `DSBATON` (baton swing), `DSPUNCH`
(baton hit), `DSTRSIT` `DSTRACT` `DSTRPAIN` `DSTRDTH` (Trooper), `DSHKSIT`
`DSHKACT` `DSHKPAIN` `DSHKDTH` `DSHKATK` (Husk), `DSDRSIT` `DSDRACT` `DSDRPAIN`
`DSDRDTH` `DSDRATK` (Drone), `DSWDSIT` `DSWDACT` `DSWDPAIN` `DSWDDTH` `DSWDATK`
(Warden), `DSPLASMA` (small energy impact), `DSEXPLOD` (explosion), `DSGIB`
(gibbing).

Second-wave creatures:
`DSGNSIT` `DSGNACT` `DSGNPAIN` `DSGNDTH` `DSGNFIRE` (Gunner; `DSGNFIRE` is a
0.21 s burst shot), `DSCHSIT` `DSCHACT` `DSCHPAIN` `DSCHDTH` `DSCHRAM` (charge
roar) `DSCHHIT` (body impact) (Charger), `DSLPSIT` `DSLPACT` `DSLPPAIN`
`DSLPDTH` `DSLPJMP` (pounce) (Leaper), `DSSWSIT` `DSSWACT` `DSSWDTH` `DSSWBIT`
(sting) (Swarmer), `DSSPSIT` `DSSPACT` `DSSPPAIN` `DSSPDTH` `DSSPATK` (spit)
(Spitter), `DSACID` (acid glob impact), `DSMRSIT` `DSMRACT` `DSMRPAIN`
`DSMRDTH` `DSMRFIR` (launch) (Mortar).

Third wave (horror creatures): `DSWRSIT` `DSWRACT` `DSWRPAIN` `DSWRDTH` `DSWRATK`
(Wretch), `DSHLSIT` `DSHLACT` `DSHLPAIN` `DSHLDTH` `DSHLATK` `DSHLBLNK` (blink)
(Hollowman), `DSPPSIT` `DSPPACT` `DSPPPAIN` `DSPPDTH` `DSPPATK` `DSNEEDLE`
(needle impact) (Marionette), `DSBMSIT` `DSBMACT` `DSBMPAIN` `DSBMDTH` `DSBMATK`
`DSBMSPWN` (spawning brood) (Broodmother), `DSBRSIT` `DSBRACT` `DSBRDTH`
`DSBRBITE` (Brood), `DSSHSIT` `DSSHACT` `DSSHPAIN` `DSSHDTH` `DSSHATK` `DSSOUL`
(orb impact) (Shroud), `DSABSIT` `DSABACT` `DSABPAIN` `DSABDTH` `DSABATK`
`DSABSTMP` (ground-pound) (Abomination).

## Music lumps

`D_INTRO` (title), `D_MAP01`, `D_MAP02`, `D_MAP03`, `D_INTER` (intermission). The engine
plays `D_<MAPNAME>` for a map.

## Sprite conventions

* World sprites: 1 texel = 1 map unit. `leftoffset` = horizontal centre,
  `topoffset` = height above the thing's feet (usually patch height minus ~3 so
  feet sit slightly into the floor).
* Monsters use 8 rotations for walking/attack/pain frames (`XXXXA1`..`XXXXA8`;
  rotation 1 faces the viewer, 2 = turned 45° toward the viewer's left,
  ..., 5 = facing away). Death frames use rotation `0`.
* Weapon (first-person) sprites: see the 320x200 convention in THINGDEF.md.
  Raised weapons sit at the bottom of the virtual screen (no status bar).
