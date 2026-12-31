# MOOD DOOM (C++17 + SDL2)

A clean-room **C++17 + SDL2** rewrite inspired by [`id-Software/DOOM`](https://github.com/id-Software/DOOM/) (`linuxdoom-1.10`), featuring a real 2.5D BSP software renderer, 35 Hz fixed-timestep simulation, 48 kHz stereo spatial audio with a `GENMIDI` OPL2 FM music synthesizer, full `IWAD`/`PWAD` loading (tested across all 36 Ultimate DOOM maps `E1M1`–`E4M9`), and a built-in procedural level (**HANGAR 0**).

> **Note:** This project is for **research and educational purposes only**. All rights to *DOOM*, its trademarks, artwork, music, sound effects, and game assets belong to **id Software** (no copyrighted WAD assets are included in this repository).

![Title Screen](docs/screenshots/title.png)

## Screenshots

| Classic HUD (`E1M1`) | Compact `MEDIUM` HUD (`184 px`) | Minimal `SMALL` HUD (`200 px`) |
|---|---|---|
| ![E1M1 Classic HUD](docs/screenshots/e1m1_classic.png) | ![E1M1 Medium HUD](docs/screenshots/e1m1_medium.png) | ![E1M1 Small HUD](docs/screenshots/e1m1_small.png) |

| Chainsaw Idle (`SAWGC0/D0`) | Chainsaw Attack (`SAWGA0/B0`) | Built-in Level (`HANGAR 0`) |
|---|---|---|
| ![Chainsaw Idle](docs/screenshots/chainsaw_idle.png) | ![Chainsaw Attack](docs/screenshots/chainsaw_attack.png) | ![HANGAR 0](docs/screenshots/hangar0.png) |

| Developer Console & God Mode (`STFGOD0`) | Settings Menu (`HUD SIZE`) | Vector Automap (`Tab`) |
|---|---|---|
| ![Developer Console](docs/screenshots/console.png) | ![Settings Menu](docs/screenshots/settings.png) | ![Automap](docs/screenshots/automap.png) |

| Intermission Stats | All 42 HUD Mugshot Faces (`STF*`) |
|---|---|
| ![Intermission Screen](docs/screenshots/intermission.png) | ![HUD Faces Sheet](docs/screenshots/faces_sheet.png) |

## Features Ported

### Rendering & World
- **2.5D BSP software renderer** (`320×200` ARGB8888 framebuffer) with perspective-correct wall columns, upper/lower texture pegging (`DONTPEGTOP` / `DONTPEGBOTTOM`), masked two-sided mid-textures, animated flats/walls, and per-sector light diminishing.
- **Per-column depth-clipped billboard sprites** (`col_depth`) with 8-angle rotations and horizontal mirroring.
- **Episode-specific skies** (`SKY1`–`SKY4`) and real `TITLEPIC` / `INTERPIC` screens when loading a WAD.
- **Full `IWAD`/`PWAD` support**: `PLAYPAL`, `COLORMAP`, `PNAMES`, `TEXTURE1/2`, column-major patches, `64×64` flats, `DMX` PCM sound effects, `MUS` music lumps, and `GENMIDI` FM patch banks.
- **World mechanics**: local and tagged doors (normal + blue/yellow/red keycard locks), lifts, walk-over triggers (`W1`/`WR`), switches (`S1`/`SR` with `SW1*→SW2*` texture swaps), floor movers, teleporters, damaging floors, flickering/glowing sectors, and automatic episode/level progression (`E1M1`–`E4M9`, `MAP*`).
- **Vector Automap** (`Tab`) that scales to the active viewport height, tracks seen walls, doors, entities, and supports `IDDT` full reveal.
- **Built-in procedural level (`HANGAR 0`)**: playable immediately with no WAD required (20 sectors, 96 linedefs, 19 BSP nodes, 11 enemies, procedural textures, flats, and sprites).

### Gameplay, Weapons & AI
- **Full classic arsenal (`1`–`7`)**: Fist, Chainsaw (`1` toggle), Pistol, Shotgun, Chaingun, Rocket Launcher, Plasma Rifle, and BFG9000 — with smooth weapon lower/raise animations, muzzle flashes, rocket/BFG splash damage, and animated centered explosions (`BEXPA0–E0`, `MISLB0–D0`, `BFE1A0–F0`, `BAL1/2/7C0–E0`, `TFOGA0–F0`, `PUFFA0–D0`, `BLUDA0–C0`).
- **Authentic chainsaw animation**: upright idling frames (`SAWGC0 ↔ SAWGD0`), forward-thrusting sawing attack frames (`SAWGA0 ↔ SAWGB0`) with buzz vibration, dedicated procedural fallback, and non-overlapping `DSSAWFUL` playback.
- **Enemy roster & AI**: Trooper, Sergeant (drops Shotgun), Chaingunner (drops Chaingun), Imp, Demon, Cacodemon, Baron of Hell, Lost Soul, Cyberdemon, and Spider Mastermind — featuring flanking weaves, soft separation, skill-scaled speeds/aggression/projectiles, weapon & ammo drops, and Nightmare! respawning with teleport fog.
- **Smooth vertical level-change physics**: gravity acceleration off platforms/ledges (with airborne `'B'` stride posture and `'D'` landing settle), smooth stair step-up easing, smooth lift riding (enemies, corpses, barrels, pickups), smooth flying glides & falling dead Cacodemons/Lost Souls, and mid-air weapon drop physics.
- **5 Classic Difficulty Levels** selectable directly on the Main Menu with full display names:
  1. **I'm Too Young To Die** — easy placement, half damage taken (`0.5×`), double ammo pickups (`2×`), slower enemies.
  2. **Hey, Not Too Rough** — easy placement, standard damage and ammo.
  3. **Hurt Me Plenty** — normal default difficulty and enemy counts.
  4. **Ultra-Violence** — hard enemy placements, faster/more aggressive combat, no respawns.
  5. **Nightmare!** — Ultra-Violence placements, double ammo (`2×`), fast monsters, respawning enemies (`~12 s`), and restricted gameplay cheats (allows `IDDT`).

### HUD, Menus & Developer Console
- **Resizable HUD (`Settings → HUD SIZE`)**:
  - `OFF` — pure `320×200` fullscreen 3D view.
  - `SMALL` — full `320×200` view with translucent bottom-corner Health, Armor, Keys, and Ammo chips.
  - `MEDIUM` — slim `16 px` docked bar (`320×184` 3D view) with Health, Armor, weapon slots `2–7`, Keys, Ammo, and Kills.
  - `CLASSIC` *(default)* — classic `STBAR` uniformly scaled to **75%** (`240×24`, preserving exact 1:1 aspect ratio) centered over the full `320×200` 3D view, with `STTNUM`, `STARMS`, `STKEYS0–2`, yellow ammo tallies, and centered Doomguy mugshot.
- **Complete HUD mugshot system**: loads and centers all **42** `DOOM.wad` character face lumps using native patch offsets (`left_offset`/`top_offset`): `STFDEAD0`, `STFGOD0` (God Mode glowing yellow eyes), `STFOUCH0–4` (`>= 20 HP` single hit), `STFTL00–40` / `STFTR00–40` (directional left/right pain), `STFKILL0–4` (front damage & continuous-fire rampage), `STFEVL0–4` (weapon pickup grin), and `STFST00–42` (idle glances across 5 pain tiers). Procedural fallback mirrors all states.
- **Responsive Menus & Settings**: zero-lag Main Menu (`START GAME`, full-text `SKILL`, `SETTINGS`, `QUIT`), Pause Menu, Intermission stats screen, and 11-row Settings menu (`SFX VOLUME`, `MUSIC VOL`, `MUSIC ENG`, `SOUND`, `MOUSE SENS`, `ALWAYS RUN`, `CROSSHAIR`, `HUD SIZE`, `SHOW FPS`, `FULLSCREEN`, `BACK`) with keyboard & mouse hover/click support.
- **Classic Cheat Codes**: `IDDQD`, `IDKFA`, `IDFA`, `IDCLIP` / `IDSPISPOPD`, `IDDT`.
- **Drop-down Developer Console** (`` ` `` / `~`): `help`, `god`, `noclip`, `give <item>`, `kill`, `map <name>`, `next`, `restart`, `skill <1-5>`, `automap` / `iddt`, `pos`, `stats`, `fps`, `crosshair`, `volume`, `music`, `musiceng <opl2|wavetable|chiptune>`, `mute`, `clear`, `quit`.

### Audio (48 kHz Stereo)
- **12-voice stereo float PCM mixer** at `48000 Hz` with **Catmull-Rom cubic resampling** (`11 kHz → 48 kHz`) and soft-knee `tanh` master limiting.
- **Spatial stereo SFX**: equal-power `cos/sin` panning, classic DOOM distance falloff (`160` → `1250` units), and per-voice low-pass occlusion behind walls and closed doors — wired to enemy attacks, pain, death, barrels, rocket explosions, and teleports/respawns.
- **Player death screams**: plays `DSPLDETH` on normal death and `DSPDIEHI` on overkill (`< -50 HP`).
- **Non-overlapping SFX guard**: `PlayIfNotPlaying` ensures `DSSAWFUL` (chainsaw) finishes cleanly before restarting, eliminating stacking/reverb.
- **Pluggable Music Engine (`IMusicBackend` + shared `MusParser`)**: hot-swap between 3 built-in 48 kHz backends live in Settings (`MUSIC ENG`), CLI (`--music-engine`), or console (`musiceng`):
  - **`OPL2 FM`** *(default)* — clean-room 32-voice 2-operator FM synth driven by `DOOM.wad`'s `#OPL_II#` `GENMIDI` bank (175 instruments, drum kit on channel 15, stereo comb reverb, and one-pole low-pass filter).
  - **`WAVETABLE`** — warm 28-voice harmonic/additive General MIDI synth with stereo chorus detune, studio drums, and room reverb (zero external `.sf2` required).
  - **`CHIPTUNE`** — crisp 16-voice retro pulse/square/triangle/stepped-saw & noise synth.
  - Ready for optional third-party drop-ins (e.g., Nuked OPL3, TinySoundFont) inside `CreateMusicBackend(...)` without changing `SoundMixer`.

## Architecture

```text
src/
├── core/       # 16.16 fixed-point math, vectors, constants, skill tiers, HUD size & CLI config
├── wad/        # RAII IWAD/PWAD archive reader, PLAYPAL/COLORMAP/PATCH/TEXTURE/FLAT/DMX/STF decoders
├── world/      # Map structures, DOOM WAD map loader (doors/lifts/specials), built-in BSP generator
├── render/     # 320x200 framebuffer, 2.5D BSP renderer, automap, HUD, mugshot, menus & weapons
├── game/       # Entities, AI, vertical physics, weapons, cheats, console, 35 Hz simulation loop
├── sound/      # 48 kHz 12-voice stereo mixer (cubic resampling, panning, occlusion) + MUS/OPL2 synth
├── platform/   # SDL2 window, streaming ARGB8888 presenter, audio callback, mouse/keyboard/text input
└── main.cpp    # Entry point, CLI parsing, input edge latching, headless smoke-test & frame dumper
```

## Build

### Using Make
```bash
make -j4
```

### Using CMake
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Requires a C++17 compiler and SDL2 (`sdl2` or `sdl2-compat`). *(Note: `CMakeLists.txt` mirrors all Makefile sources, though only `Makefile` has been build-tested in the local environment.)*

## Run

Run immediately with the built-in procedural level (`HANGAR 0`, no WAD required):
```bash
./mood_doom
```

Load a real DOOM/Freedoom WAD file:
```bash
./mood_doom --wad /path/to/DOOM.wad --map E1M1 --skill 3
```

Common CLI flags:
- `--wad <path>` — load an `IWAD`/`PWAD`
- `--map <name>` — jump to a map (e.g. `E1M1`, `E2M4`, `MAP01`)
- `--skill <1-5>` — set starting difficulty tier
- `--width <px>` / `--height <px>` — window size (default `1280×800`, 4× `320×200`)
- `--fullscreen` — start in fullscreen
- `--mute` — start muted
- `--music-engine <opl2|wavetable|chiptune>` — select music synthesizer backend
- `--play` — skip the title screen
- `--smoke-test` / `--dump-frame <ppm>` / `--dump-map <ppm>` / `--dump-tics <n>` — headless testing and screenshot capture

Run the headless smoke test:
```bash
make test
```

## Controls

| Key / Input | Action |
|---|---|
| `WASD` / `Up`/`Down` | Move & strafe |
| `Left`/`Right` / `Q` / Mouse | Turn (click window to capture mouse) |
| `Shift` | Run (or toggle `ALWAYS RUN` in Settings) |
| `Left Click` / `Ctrl` / `Z` | Fire weapon |
| `Space` / `E` / `F` | Use (open doors, operate lifts/switches, exit) |
| `1` – `7` | Switch weapons (`1` toggles Fist / Chainsaw) |
| `Tab` | Toggle vector Automap |
| `` ` `` / `~` | Toggle drop-down Developer Console |
| `M` | Toggle audio mute |
| `Esc` | Pause menu / Back / Release mouse |
| `R` | Restart on Game Over / Level Clear |
