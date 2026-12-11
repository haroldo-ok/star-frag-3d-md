# Star Frag 3D — Mega Drive edition

A port of [Star Frag 3D](https://github.com/haroldo-ok/star-frag-3d-sms) (Sega Master System) to the
Sega Mega Drive / Genesis, written in C with SGDK 2.12. It's a two-player split-screen deathmatch: you
can play against a friend, or play alone against the CPU.

`out/rom.bin` is a 2.6 MB ROM with no mapper and 8 KB of battery-backed save RAM. It has
been tested only in Genesis Plus GX (the libretro core, run headless), at both 60 Hz NTSC and
50 Hz PAL. It has not been tested on real hardware.

## Controls

The game takes a 3- or 6-button pad in each port. A Sega Mouse in port 1 also works.

| button | action |
|---|---|
| Up / Down | walk forward / back |
| Left / Right | turn |
| A + Left / Right | strafe |
| B | fire (hold for auto-fire); after being fragged, respawn |
| C | next weapon |
| X / Y / Z (6-button pad) | cycle close-range (pistol, shotguns, flamer) / automatic (rifle, minigun, plasma) / heavy (grenades, rockets, railgun, BFG) |
| Start | pause |

On the Sega Mouse in port 1, side-to-side motion turns and forward/back motion walks. The left
button fires, the right button switches weapon, and the middle button is Start. A mouse in port
2 is detected, but in Genesis Plus GX it reports no motion, so port 1 is the supported setup.

## Modes

- **Versus:** you against the CPU, or against a friend on pad 2 (touch Left/Right on pad 2 in
  the menu to join).
  - Against the CPU the screen shows one full-width 304-pixel view; two humans get split screen.
  - **Rules:** Deathmatch (frag limit), Last Man Standing (limited lives), Instagib (railguns
    only, one hit kills) and Pistols only. Weapon Stay can be turned on with any of them.
  - **CPU skill:** easy, normal or hard.
  - **CPU style:**
    - *Balanced*
    - *Camper:* grabs the biggest gun, then guards its spot.
    - *Rusher:* shotguns and flamer, always charging.
    - *Sniper:* railgun and rifle, keeps its distance.
- **Campaign:** a ladder through the 10 arenas. Each stage has a different opponent skin and
  style, and the opponents get harder as you go.
  - Beating stage *n* unlocks arena *n+1* for Versus. Arenas 1–4 are always open.
- **Detail:** High uses 2-pixel columns. Low uses 4-pixel columns, like the Master System
  version, and runs about 40% faster.

Settings, campaign progress and player 1's lifetime record (wins, matches, frags) are saved
to battery RAM.

## What changed from the Master System version

- **Graphics**
  - 2-px columns instead of 4-px.
  - Each view is 152 × 128 instead of 128 × 96.
  - The wall textures come from Brutal Doom, with a 15-colour palette for each arena and lit and
    dark sides.
  - The sky and floor use dithered gradients.
  - Each player skin has its own 15-colour palette, at 13 pre-scaled sizes up to 88 px, with walk,
    attack, pain and a 4-frame death.
  - Explosions gib the player with Brutal Doom blood.
  - The status bar uses big Doom-style numbers.
  - The title screen has a metal logo with an animated sheen.
- **Weapons from Brutal Doom:** pistol, shotgun, super shotgun, assault rifle, minigun, grenade
  launcher, rocket launcher, plasma rifle, flamethrower, railgun and BFG 9000. They use Brutal Doom's
  first-person sprites, pickup sprites and firing sounds.
- **Sound:** SGDK's XGM2 driver.
  - The music is FM (5 channels) plus PSG (3 tones and noise hi-hats) plus DAC-sampled drums (kick,
    snare, tom and crash).
  - All music is from Brutal Doom: deathmatch tracks D_DM05, 06, 07 and 10 (MIDI) and D_DM08
    (Doom MUS format, converted by the generator). D_DM08 is also the title theme, and a 9-second
    excerpt of D_DM07 is the victory jingle, played once.
  - The sound effects are 25 digitized Brutal Doom sounds at 13.3 kHz, with one PCM channel for
    each player.
- **Arenas:** there are 10 instead of 4. The four originals are Outpost Alpha, Reactor Core, Cargo
  Bay and Force Dome. The six new ones are Toxic Refinery, Hell Gate, Bunker 9, Rust Yard, Jungle
  Post and White Lab.
- **Skins:** there are 12 instead of 6. The 6 originals are joined by Slayer, Cowboy, Snake, Santa,
  Frost and Punk, all from the 150 Doomguy Skins pack, each with its own HUD face.

## How it works (short)

- **Two ray-cast views, mirrored walls.** Wall textures are symmetric about the horizon, so only the
  top 64 rows of each view are drawn. Plane A shows the bottom half with the same tiles V-flipped.
  - The views are drawn into a column-major RAM tile buffer by compiled 68000 scalers
    (`src/gen/scalers.s`).
  - Odd rays are interpolated where both neighbours hit the same wall face.
- **Double buffering.** There are two RAM buffers and two VRAM banks, with one plane-A name table
  for each bank.
  - Only the changed tile columns are uploaded.
  - All VDP traffic goes through a job ring that is DMAed in VBlank within a byte budget
    (`src/vdpq.c`).
  - A FLIP job switches plane A and uploads the matching sprite table, so a frame is shown only after
    all of its tiles have arrived.
- **Pre-scaled hardware sprites.** Each graphic is stored as 8-px tile strips at 13 sizes.
  - A strip is hidden when the wall at its centre ray is nearer.
  - Tiles come from a VRAM cache shared by both views.
  - The HUD and divider sit on high-priority plane B, so sprites never leak into the other view.
- **Game time is independent of frame rate,** as on the Master System. On 50 Hz consoles the
  game runs 6 ticks per 5 VBlanks, so play speed matches 60 Hz.
- **Saves above 2 MB.** The ROM is larger than 2 MB, so save RAM shares the $200000 window with
  the ROM. It is switched in with the standard Sega mapper bit ($A130F1) only while saving, with
  the Z80 held so the sound driver can't read the hidden bank.

Measured frame rate in the headless emulator (NTSC), from `tests/fps.sh`:

| situation | high detail | low detail |
|---|---|---|
| standing still (nothing on screen changes) | 52–60 | 52–60 |
| 1 player turning | 15 | 21 |
| 1 player walking, turning and firing | 13 | 18 |
| 2 players both walking and turning | 12 | 18 |

Rendering speed-ups in this version:
- The ray-stepping loop is hand-written 68000 assembly.
- A span of rays is interpolated when its two ends hit one straight, unbroken wall. Wall height
  is exactly linear across a flat wall on screen, so this costs no accuracy there.
- Ray data is kept in per-view structs.
- Sprites behind the camera are rejected cheaply.
- The VBlank DMA budget is smaller, so uploads don't spill into the visible frame.

`tests/bench.sh` builds a fixed camera path and reports render cost per frame (1122 → 944 scanlines high, 628 low).

## Building

You need SGDK 2.12 (set `GDK`), an m68k GCC, Java, python3 with Pillow and mido, and ffmpeg. The
generated data is already in `src/gen/` and `res/`. To regenerate it from the source assets:

    BDPK3=/path/to/extracted/brutalv21.pk3 SKINWAD=/path/to/150skins.wad python3 -I tools/gen.py
    make

SGDK's `libmd.a` must be built with `-fno-store-merging`:

    make -f makelib.gen EXTRA_FLAGS=-fno-store-merging release

Without it, `VDP_init` can crash with an odd-address write, depending on where its byte array
lands in RAM.

Tests (Genesis Plus GX libretro, headless):
- `bash tests/run_headless_emulator_test.sh`: boot, playthrough and frame checks.
- `bash tests/fps.sh`: frame rate in every mode.
- `bash tests/bench.sh`: deterministic render cost.
- `bash tests/profile.sh`: per-stage profile.

The harness also supports:
- `HARNESS_DEV=pad6|mouse1|mouse2` for 6-button pads and the mouse.
- `HARNESS_SRAM=file` to keep save RAM across runs, like a power cycle.
- `HARNESS_REGION=pal` to force the region. This currently mutes the core's audio, so for PAL
  sound tests build with the region string `"E"` instead.

Test-only builds:
- `make EXTRA_FLAGS=-DTESTWIN`: player 1 wins every match at once.
- `make EXTRA_FLAGS=-DTESTARMS`: everyone spawns with every weapon.

## Credits

- **Original game:** Star Frag 3D for the Master System by haroldo-ok, built on the Splat Trooper 3D
  engine design.
- **Weapons, wall textures, item sprites, sound effects and all music tracks:** Brutal Doom v21 by
  Sergeant_Mark_IV and contributors.
- **Player skins and HUD faces:** the 150 Doomguy Skins pack compiled by Doomkid. The pack credits
  the individual skin authors.
- **Doom palette:** Freedoom (BSD licence, `tools/doompal.COPYING`).
- **Logo font:** Poppins Bold (SIL OFL).
- **Toolchain:** SGDK by Stephane Dallongeville.
