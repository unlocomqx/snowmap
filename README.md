# SnowMap

A rotating minimap overlay for SnowRunner on Windows (x64, DirectX 11) and macOS (Steam, Apple Silicon and
Intel, Metal). It draws the game's own map texture in a corner of the screen, centered on your truck. It needs
no internet connection.

![SnowMap minimap at the top of the screen](docs/screenshot.jpg)

<p>
  <img src="docs/minimap.png" alt="Minimap close-up with road, player arrow and watchtower" width="320">
  <img src="docs/vehicles.jpg" alt="Minimap with truck and trailer icons" width="480">
</p>

## How it works (Windows)

- `dinput8.dll` is a small proxy. It forwards DirectInput to the system DLL and loads `SnowMap.asi`.
  `SnowMap.asi` also works with Ultimate ASI Loader.
- MinHook hooks `IDXGISwapChain::Present`/`ResizeBuffers` and `ID3D11Device::CreateTexture2D`.
- Large square textures the game creates are kept as map candidates. You pick the satellite map once in the
  debug window. Its content hash (fingerprint) is saved in `SnowMap/maps.json` along with its calibration,
  so the same map is picked automatically next time.
- The truck position comes from the `TRUCK_CONTROL` object, found through its RTTI (vtable, then the global
  that points to it). The result is cached in `SnowMap/offsets.cache` for each game build. The pointer chain
  from that object to the position is found with the built-in finder and saved in `options.json`.
- The heading comes from the direction of movement.

## Install (Windows)

Copy `SnowMap.asi` and `dinput8.dll` into `SnowRunner\Sources\Bin` (or run `install_minimap.bat`).
On first run the mod creates `Bin\SnowMap\` with `options.json` and `snowmap.log` in it.

## First-time setup (Windows, once per game build / map)

1. Load a map, then press **F7** to open the debug window.
2. **Position tab**: choose *Record driving* and drive for 20-30 s. Then stop the truck, choose
   *Record stopped* and rotate the camera for about 10 s. Press **Use** on a candidate whose live value
   follows your truck.
3. Open the in-game map once so the game loads its texture. **Map tab**: press *Use as map* on the
   satellite image.
4. Calibrate: click your truck's real spot on the preview to align it. For scale, click once, drive far
   away, tick *Scale mode* and click again. Fix the orientation with Flip/Rotation if needed, then press
   *Save calibration*.

## Controls

| Key | Action |
|---|---|
| F5 | Show / hide minimap |
| F6 | Reload `options.json` |
| F7 | Debug window |
| `+` / `-` | Zoom |
| F8 | Drop a waypoint at the truck |
| F9 | Clear the waypoints on this map |

Keys are Windows virtual-key codes in `options.json` (macOS: `kVK_*` key codes, see below).

While the F7 window is open, drag the minimap with the mouse to move it. The new position is saved on release.

Waypoints are the mod's own markers, saved per map in `maps.json`. The game's own map waypoint isn't read.
Off-screen waypoints stick to the minimap edge, and the distance to the nearest one is shown at the bottom.

### Gamepad

The `pad_*` options take XInput button bitmasks, and 0 turns a binding off (all are off by default).
`pad_modifier_btn` must be held for the other pad bindings to fire. This keeps them from clashing with game
controls. For example, hold Back (`32`) and press D-pad Up (`1`) to toggle the minimap:

```json
"pad_modifier_btn": 32,
"pad_toggle_btn": 1,
"pad_zoom_in_btn": 8,
"pad_zoom_out_btn": 4,
"pad_waypoint_btn": 2
```

Buttons: A=4096 B=8192 X=16384 Y=32768 LB=256 RB=512 Back=32 Start=16 Up=1 Down=2 Left=4 Right=8.

## macOS

### Install

1. Download `SnowMap-mac.zip` from the releases page and unzip it.
2. Quit SnowRunner, then run `./install_mac.sh` in Terminal from the unzipped folder. Pass the path to
   `SnowRunner.app` if it isn't in the default Steam library.
3. Start the game from Steam. Settings and the log are in `~/Library/Application Support/SnowMap/`.

The script renames the game's `lib_MR2_SpinTires.dylib` to `lib_MR2_SpinTires_orig.dylib` and puts SnowMap's
library in its place. SnowMap loads the original and starts the game as usual.

**Steam updates undo the install, so run `./install_mac.sh` again after every game update.** Run
`./install_mac.sh --uninstall` (or verify the game files in Steam) to remove it.

### Differences from Windows

- No position setup is needed. The truck position and orientation come from the game's own exported
  functions, so the Position tab isn't there.
- The heading comes from the truck's orientation once the mod has learned which axis points forward. It
  learns this from the first few seconds of driving and uses the direction of movement until then.
- No map setup is needed either. SnowRunner has no flat map image: its map screen is a 3D render of the
  terrain. So on macOS the mod reads the level's terrain heightmap and draws a shaded relief map with
  contour lines, already aligned to the world. If it looks mirrored compared to the game's map, use
  Flip/Rotation in the **Map tab** and press *Save calibration*.
- On MacBook keyboards press **fn** with the F-keys. Defaults: F5 = 96, F6 = 97, F7 = 98, `=` = 24,
  `-` = 27, F8 = 100, F9 = 101.
- Gamepads use the same `pad_*` bitmasks as on Windows, through the GameController framework.

## Build (Windows DLLs, cross-compiled on macOS or Linux)

```sh
brew install mingw-w64 cmake ninja
./build.sh
```

Output goes to `dist/` and `SnowMap.zip`.

## Build (macOS)

```sh
brew install cmake ninja
./build_mac.sh
```

Output goes to `dist-mac/` and `SnowMap-mac.zip` (universal arm64 + x86_64).

The mod has two parts: `lib_MR2_SpinTires.dylib`, a small loader that installs the hooks, and
`snowmap_core.dylib`, which holds everything else. The loader reloads the core whenever the core file
changes, so after the first install, run `./dev_mac.sh` to rebuild and push a new core while the game
is running.

CI builds both on every push. Pushing a `v*` tag publishes a release with both zips attached.

## Antivirus

Proxy DLLs that hook DirectX and read game memory are often flagged as false positives.
If yours flags it, add `Sources\Bin` to your antivirus exclusions.

Inspired by [Minimap-For-SnowRunner](https://github.com/ElAmine01/Minimap-For-SnowRunner).
