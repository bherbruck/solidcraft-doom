# Doom for SolidCraft

Doom, running as a SolidCraft plugin. It draws into a live screen, so you can play it in a panel
or on a face of your part. It ships with [Freedoom](https://freedoom.github.io/) Phase 1, a free
game made for the Doom engine, and you can load your own WAD instead.

![Freedoom on the screen of a CRT monitor modelled in SolidCraft](docs/screenshot.png)

## Install

1. Download `doom-0.2.0.zip` from the [v0.2.0 release](../../releases/tag/v0.2.0).
2. In SolidCraft, open **Preferences > Plugins > Install from file** and pick the zip.
3. The plugin adds **Play Doom** to the **Plugins** group of the Model tab. To play on your part,
   select a face and choose **Play Doom on Face**.
4. Click the screen to give it the keys. **Escape** gives them back to SolidCraft; backquote
   (`` ` ``) opens Doom's menu.

The plugin is a WebAssembly component that imports nothing but SolidCraft's `log` and `source`
interfaces: it can't touch your files, the network or your designs. The only file it reads is a
WAD you pick for it.

## Controls

| Key | In the game | In the menu |
| --- | --- | --- |
| `` ` `` (backquote) | open the menu | close the menu / back out |
| W / S, Up / Down | move forward / back | Up / Down move the cursor |
| A / D | strafe left / right | |
| Letters | | jump to a menu item; type a savegame name |
| Left / Right | turn | change a setting |
| , / . | strafe left / right | type |
| Ctrl, left mouse button | fire | |
| Space, E | use (doors, switches) | |
| Shift | run (hold) | |
| Alt | strafe while turning (hold) | |
| 1-7 | pick a weapon | |
| Tab | automap | |
| - / = | zoom the automap, shrink / grow the view | |
| P | pause | |
| Enter | | select |
| Backspace | | previous menu |
| F1-F12 | Doom's function keys (help, save, load, options, quicksave, ...) | |
| **Escape** | **gives the keys back to SolidCraft** | |

Escape always belongs to SolidCraft, which is why the menu is on backquote. Quit Game in Doom's
menu reminds you of that rather than closing anything.

Savegames work while the screen runs, but they live in memory: they are gone when you close it.

## The CRT look

The picture goes through a CRT tube on its way to the face: scanlines that follow Doom's 200
rows, a slight barrel curve with rounded corners, phosphor glow around bright areas, a faint
flicker and darker corners. It is drawn at three times Doom's size (960 x 600), so the scanlines
and the RGB mask have pixels of their own.

![Freedoom with the CRT look on a modelled CRT monitor](docs/crt.png)

Tune it on the plugin's card in **Preferences > Plugins**: **Scanlines**, **Curvature**,
**Phosphor glow** and **Vignette**, each from off to strong. It needs SolidCraft with screen
shaders (`shaders@0.2` screens); a ray-traced render in the Render workspace shows the picture
too.

![A ray-traced render of the monitor showing the game](docs/crt-render.png)

## Use your own WAD

The screen has a **WAD file** option. Pick any Doom WAD there:

- an IWAD (`doom.wad`, `doom2.wad`, `freedoom2.wad`, `plutonia.wad`, ...) replaces Freedoom;
- a PWAD (a mod or a map set) loads on top of Freedoom Phase 1.

Doom works out which game an IWAD is from the levels inside it. WADs up to 192 MiB load.

## Build

`./build.sh` makes `build/doom.wasm` and `build/doom-<version>.zip`. It needs
[wasi-sdk](https://github.com/WebAssembly/wasi-sdk) (for clang and the C library),
[wasm-tools](https://github.com/bytecodealliance/wasm-tools),
[wit-bindgen](https://github.com/bytecodealliance/wit-bindgen) and, optionally, binaryen's
`wasm-opt`. Point `DOOM_TOOLS` at a folder holding `wasi-sdk-*/` and `bin/`, or set `WASI_SDK`,
`WASM_TOOLS`, `WIT_BINDGEN` and `WASM_OPT`. It downloads Freedoom 0.13.0 the first time and
checks its hash.

How it fits together:

- `doomgeneric/` is the engine; `src/doom_screen.c` is the backend that plays it on the screen
  (keys in, RGBA frames out, Doom's clock driven by the host's ticks).
- The C library still wants WASI underneath, so `src/wasi_stubs.c` answers those calls inside the
  module: an in-memory file system for the WADs, config and savegames, and the log for stdout.
  The finished component imports only `craft:plugin/log` and `craft:plugin/source`, and the build
  fails if anything else sneaks in.
- Freedoom is embedded zlib-compressed and unpacked when the screen starts.

`harness/` runs the component headless with Wasmtime: it starts Doom, plays a scripted set of
keys through the menu into E1M1, writes frames as PNG and prints the fuel each call used.

```sh
cargo run --release --manifest-path harness/Cargo.toml -- build/doom.wasm frames/
```

In the harness, `start` (unpacking Freedoom and loading it) uses about 1.6 billion units of fuel
and 140 ms. A typical tick uses about 10 million, and the tick that loads a level about 300
million. Linear memory peaks at about 72 MiB. The manifest allows 4 billion fuel per call and
256 MiB.

`shaders/crt.wgsl` is the CRT look: a SolidCraft screen shader that SolidCraft runs on every
frame before it shows it on the face. The build checks it with naga against SolidCraft's own
declarations for screen shaders (`tools/check-shader`, a copy of the host's prelude) and fails if
SolidCraft would refuse it.

## Licences

The Doom engine code is GPL-2.0 (or later), and so is this plugin: see `COPYING`. Freedoom is
BSD-3-Clause (`freedoom/COPYING.txt`, credits in `freedoom/CREDITS.txt`). miniz is MIT. Details
and the list of our changes to the engine are in [NOTICE.md](NOTICE.md).

Doom is a trademark of id Software. This plugin is not affiliated with or endorsed by id Software,
and ships none of its game data.
