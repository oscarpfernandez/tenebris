# THINGDEF — data-driven actor definitions

The engine has **no hard-coded monsters, items or weapons**. Everything that
appears in a map (other than player starts and teleport destinations) is
described by a text lump called `THINGDEF` inside the WAD. The demo WAD gets its
`THINGDEF` from `assets/thingdef.txt`. If several loaded WADs contain a
`THINGDEF`, all of them are parsed in load order; a later definition with the
same name replaces an earlier one.

## Lexical rules

* One statement per line. Tokens are separated by whitespace.
* `//` or `#` starts a comment that runs to the end of the line.
* Keywords, property names, flag names, action names, labels and actor names
  are case-insensitive. Lump names are upper-cased automatically.
* Strings (only used by `pickupmessage`) are written in double quotes.
* `{` and `}` may be on their own line or at the end of the header line.

## Top-level statements

```
ammotype <name> <max>          // declare an ammo type, e.g.  ammotype bullets 200
actor <Name>   { ... }          // monster, pickup, decoration, projectile or effect
weapon <Name>  { ... }          // a player weapon
player         { ... }          // player settings
doomednum <n> <ActorName>      // map thing type n to an existing actor ("none" removes it)
```

Top-level `doomednum` statements are applied after all actors are known, in
load order, so a later lump can remap the numbers used by an existing set of
maps (see `assets/roster.txt`).

A WAD that brings graphics drawn in a different palette can include a 768-byte
`SRCPAL` lump with that palette. The engine then remaps that file's patches,
sprites and flats to the active `PLAYPAL`.

## Actor properties

| Property | Meaning |
|---|---|
| `doomednum <n>` | Map thing type number. Omit for actors only spawned by the engine (projectiles, effects). |
| `radius <n>` | Collision radius (default 20). |
| `height <n>` | Collision height (default 16). |
| `health <n>` | Spawn health (default 1000). |
| `speed <n>` | Monsters: map units per movement step taken by `Chase`. Projectiles: map units per tic. |
| `painchance <n>` | Out of 256: chance to enter the `Pain` state when damaged (default 0). |
| `reactiontime <n>` | Tics a monster waits before its first attack (default 8). |
| `mass <n>` | Affects knock-back (default 100). |
| `damage <n>` | Projectiles: impact damage is `damage * random(1..8)`. |
| `flags <FLAG> ...` | Flags, may appear several times (accumulates). |
| `seesound <lump>` | Played when a monster first sees its target. |
| `attacksound <lump>` | Played by `Shoot`, `Melee`, `Missile`. |
| `painsound <lump>` | Played by `Pain`. |
| `deathsound <lump>` | Played by `Scream`. Projectiles: played when they explode. |
| `xdeathsound <lump>` | Played by `XScream`. |
| `activesound <lump>` | Played occasionally while chasing and by `ActiveSound`. |
| `melee <min> <max>` | Damage range for `Melee` / `ComboAttack`. |
| `meleerange <n>` | Reach for melee attacks (default 64). |
| `hitscan <min> <max> <count> <spread>` | For `Shoot`: `count` bullets, each `random(min..max)` damage, angle offset triangular-random in `[-spread, +spread]` degrees. |
| `missiletype <ActorName>` | Projectile fired by `Missile` / `ComboAttack`. |
| `missileheight <n>` | Height above the actor's feet where projectiles spawn (default 32). |
| `seekturn <n>` | `SEEKER` projectiles: maximum turn per tic in degrees (default 8). |
| `dropitem <ActorName>` | Actor spawned where this actor dies. |
| `explode <damage> <radius>` | Defaults used by the `Explode` action (default 128 128). |
| `pickup ...` | Makes the actor a pickup; see below. May appear several times. |
| `pickupsound <lump>` | Default `DSITEMUP`. |
| `pickupmessage "<text>"` | Shown on the HUD when picked up. |

### Flags

| Flag | Meaning |
|---|---|
| `SOLID` | Blocks movement. |
| `SHOOTABLE` | Can be damaged. |
| `NOGRAVITY` | Not pulled down. |
| `FLOAT` | Monster can change height freely (use with NOGRAVITY). |
| `MISSILE` | Is a projectile (explodes on contact). |
| `COUNTKILL` | Counts towards the kill percentage. |
| `COUNTITEM` | Counts towards the item percentage. |
| `MONSTER` | Shorthand for `SOLID SHOOTABLE COUNTKILL` and marks the actor as a monster (AI, monster-only lines). |
| `NOBLOOD` | Bullet hits spawn `Puff` instead of `Blood`. |
| `SHADOW` | Drawn as a shimmering partial-invisibility effect; attacks against it are less accurate. |
| `SPAWNCEILING` | Spawned hanging from the ceiling. |
| `DROPOFF` | May walk off ledges. |
| `NORADIUSDMG` | Immune to `Explode`. |
| `NOCLIP` | Ignores walls and things. |
| `TRANSLUCENT` | Drawn 50% see-through (TRANMAP blend). |
| `SEEKER` | Projectile homes on the target it was fired at (turn rate `seekturn`). |

### Pickup effects

```
pickup health <amount> <max>          // fails if health >= max
pickup armor  <amount> <max> <class>  // fails if armor >= max; class 1 absorbs 1/3, class 2 absorbs 1/2, 0 keeps current class
pickup ammo   <ammotype> <amount>     // fails if that ammo is full (dropped items give half)
pickup weapon <WeaponName>            // gives the weapon and its ammogive; fails only if owned and ammo full
pickup key    <blue|yellow|red>
pickup backpack                       // doubles every ammo maximum (once)
```
An item is picked up if at least one of its effects succeeds.

## States

```
states
{
Spawn:
    TRPR AB 10 Look
    Loop
See:
    TRPR AABBCCDD 3 Chase
    Loop
Missile:
    TRPR E 10 FaceTarget
    TRPR F 8 Bright Shoot
    TRPR E 8
    Goto See
Death:
    TRPR H 5
    TRPR I 5 Scream
    TRPR J 5 Fall
    TRPR K -1
    Stop
}
```

* **Label line:** `<Name>:` — names the next state. Several labels may precede one state.
* **Frame line:** `<SPRITE> <FRAMES> <TICS> [Bright] [<Action> [args...]]`
  * `SPRITE` — exactly 4 characters, the sprite lump prefix. `TNT1` means "draw nothing".
  * `FRAMES` — one or more letters `A`–`Z`; each letter becomes one state with the same tics and action.
  * `TICS` — duration in 1/35 s tics; `-1` means forever.
  * `Bright` — drawn at full brightness.
* **Flow lines:**
  * `Loop` — jump back to the most recent label.
  * `Goto <Label>` — jump to a label of the same actor.
  * `Wait` — repeat the previous state forever.
  * `Stop` — the actor is removed when the previous state ends (a `-1` state never ends).

### Labels used by the engine

| Label | Used for |
|---|---|
| `Spawn` | Required. Initial state. |
| `See` | Monster has a target. |
| `Melee`, `Missile` | Entered by `Chase` when an attack is possible. |
| `Pain` | Entered when hurt (see `painchance`). |
| `Death`, `XDeath` | `XDeath` is used if the killing blow leaves health below `-health`. |
| `Crush` | Optional: corpse squashed by a moving sector (otherwise the corpse is removed). |
| Projectiles: `Spawn`, `Death` | Flying, exploding. |
| Weapons: `Ready`, `Select`, `Deselect`, `Fire`, `Flash` | |

### Actor actions

| Action | Effect |
|---|---|
| `Look` | Wait until a player is seen or heard, then play `seesound` and go to `See`. |
| `Chase` | Move toward the target, decide to attack. |
| `FaceTarget` | Turn to face the target. |
| `Shoot` | Hitscan attack with `hitscan`, plays `attacksound`. |
| `Melee` | Melee hit with `melee` if the target is in reach, plays `attacksound`. |
| `Missile` | Fire `missiletype` at the target. |
| `ComboAttack` | `Melee` if in reach, otherwise `Missile`. |
| `Pain` | Play `painsound`. |
| `Scream` | Play `deathsound`. |
| `XScream` | Play `xdeathsound`. |
| `Fall` | Become a non-solid corpse. |
| `Explode [damage] [radius]` | Radius damage (defaults from `explode`). |
| `Charge [speed]` | Rush straight at the target (default 20 units/tic, up to 1 s). Hitting the target deals `melee` damage and plays `attacksound`; hitting anything, or the time running out, ends the charge and the engine switches to `See`. |
| `Leap [speed] [vz]` | Jump at the target (max horizontal speed default 12, vertical speed default 8; the horizontal speed is scaled so the jump lands on the target). Touching the target mid-air deals `melee` damage once; landing ends the leap and the engine switches to `See`. |
| `Lob` | Fire `missiletype` in a ballistic arc that comes down on the target, flattened to stay under the ceiling. The projectile must not have `NOGRAVITY`. |
| `MissileSpread <count> <degrees>` | Fire `count` `missiletype` projectiles fanned evenly across ±`degrees`. |
| `KeepFiring [chance]` | For burst fire: face the target, and return to `See` if it is dead or out of sight, unless a random roll below `chance`/256 (default 40) keeps the burst going. |
| `Blink [mindist] [maxdist]` | Teleport to a spot near the target (preferably behind it) from which the target is visible (defaults 128 256). |
| `SpawnChild <ActorName> [count] [max]` | Spawn offspring next to this actor; they share its target and do not count as kills. No more than `max` (default 6) living actors of that type may exist in the level. |
| `Shockwave <damage> <radius>` | Ground-pound: damages everything else in the radius (not the actor) and knocks it upward. |
| `PlaySound <lump>` | Play a sound from this actor. |
| `ActiveSound` | Play `activesound`. |

## Weapons

```
weapon Pistol
{
    slot 2
    priority 20
    ammotype bullets
    ammouse 1
    ammogive 20
    hitscan 5 15 1 5.6
    attacksound DSPISTOL
    states
    {
    Ready:    PSTG A 1 WeaponReady
              Loop
    Select:   PSTG A 1 Raise
              Loop
    Deselect: PSTG A 1 Lower
              Loop
    Fire:     PSTG A 3
              PSTG B 4 FireBullets
              PSTG C 4
              PSTG A 5 ReFire
              Goto Ready
    Flash:    PSTF A 4 Bright Light1
              PSTF A 3 Bright Light0
              Stop
    }
}
```

| Property | Meaning |
|---|---|
| `slot <1-9>` | Number key that selects it. |
| `priority <n>` | Higher is preferred when switching automatically. |
| `ammotype <name>` / `ammotype none` | |
| `ammouse <n>` | Ammo per shot. |
| `ammogive <n>` | Ammo given with the weapon pickup. |
| `hitscan <min> <max> <count> <spread>` | For `FireBullets`. With `count 1` the first shot (not re-fired) is perfectly accurate. |
| `missiletype <ActorName>` | For `FireMissile`. |
| `melee <min> <max> <range>` | For `Melee`. |
| `attacksound <lump>` | Played by the fire actions. |
| `noautofire` | Fire must be pressed again for each shot. |

Weapon actions: `WeaponReady`, `Raise`, `Lower`, `FireBullets`, `FireMissile`,
`Melee`, `ReFire`, `GunFlash`, `Light0`, `Light1`, `Light2`, `PlaySound <lump>`.
`FireBullets`, `FireMissile` and `Melee` start the `Flash` state automatically
(if the weapon has one) and use ammo.

Weapon sprites are drawn in a virtual 320x200 screen: a patch's top-left corner
is placed at `(sx - leftoffset, sy - topoffset)` where `sx = 1` and `sy = 32`
when the weapon is fully raised (plus bobbing, which only moves it down).

## Player

```
player
{
    health 100
    startweapon Baton
    startweapon Pistol
    startammo bullets 50
    painsound DSPLPAIN
    deathsound DSPLDETH
}
```

## Engine-reserved names

* Thing types `1`–`4` are player starts, `11` deathmatch starts (ignored), `14` teleport destinations.
* Actors named `Puff`, `Blood` and `TeleportFog` are spawned by the engine for
  bullet impacts, bleeding and teleports when they are defined.
