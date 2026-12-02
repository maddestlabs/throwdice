# ThrowDice

> **Tactile 3D Dice Tray & Mobile Motion Physics** — a focused C++20 / WebGPU / WebGL2 dice roller derived from TabletopEngine, featuring mobile accelerometer physics (iOS & Android web), direct touch drag-and-throw, procedural tabletop surfaces, and surface-modeled foley acoustics.

Run  instantly in your browser:
👉 **[Launch ThrowDice](https://maddestlabs.github.io/throwdice/)**

## Features
- **3D Rigid-Body Dice Physics**: Multi-die collisions, surface-specific restitution/friction (Felt, Leather, Wood, Marble/Stone, Metal), and instant face-value readout.
- **Continuous Mobile Accelerometer (iOS & Android Web)**:
  - Tilting your phone shifts tray gravity in real time so dice slide and tumble naturally.
  - Shaking or jolting applies continuous 3D acceleration and tumble torque inside a virtual glass-topped dice tray.
  - **On-screen `MOTION: ON / OFF` toggle** lets users pause or resume accelerometer physics at any time.
- **Direct Multi-Touch Drag & Throw**: Grab, lift, and flick individual dice with mouse or multi-touch even while motion physics is active.
- **Procedural Surfaces & Foley Audio**: Built-in table themes paired with real-time synthesized clacks and surface thuds.
- **Persistent Config & Shareable URLs**: Automatically saves your table surface, finish variant, and dice pool across sessions (INI settings file on native desktop, `localStorage` on web) and supports configuring or sharing any setup via URL query parameters.

## Configuration & Shareable URLs

### Native Settings File
ThrowDice automatically saves and restores your current table, variant, dice pool, active die type, and motion preference in a plain-text INI file:
- **Windows**: `%APPDATA%\ThrowDice\settings.ini`
- **macOS**: `~/Library/Application Support/ThrowDice/settings.ini`
- **Linux**: `$XDG_CONFIG_HOME/throwdice/settings.ini` (or `~/.config/throwdice/settings.ini`)
- **Portable**: Place a `throwdice.ini` in the working directory, or pass `--config <path>`.

You can also override startup settings via CLI flags:
```powershell
.\throwdice.exe --table leather --variant cognac --dice 4d6,1d20
```

### Web Persistence & Shareable URLs
- **Automatic Persistence**: Table and dice changes are saved synchronously to browser `localStorage` (`throwdice.config.v1`) and synced to the address bar via `history.replaceState` so you can share your exact setup simply by copying the URL.
- **URL Parameters** (take precedence over saved `localStorage` on load):
  - `table` (or `t`): Theme ID or name (e.g. `timber_grain`, `leather`, `workbench`, `paintedwood`, `shader_royal_velvet`, `shader_velvet_noir`, or short aliases like `velvet`, `noir`, `timber`).
  - `variant` (or `option`, `v`): Surface finish/color option (e.g. `cognac`, `smoked_walnut`, `honey_oak`, `vintage_navy`).
  - `dice` (or `d`): Standard RPG dice notation, up to 12 dice (e.g. `2d6,1d20`, `4d6+1d8`, `2d20`).
  - `motion` (or `m`): `1`/`0` or `on`/`off`.
  - Example: `?table=leather&variant=cognac&dice=4d6,1d20`

## Controls
- **Touch / Mouse**: Drag & flick dice, tap bottom HUD buttons (`MOTION`, `ROLL`, `-`, die picker, `+`), tap the top-left table theme pill to cycle tables, tap the top-right `TOTAL` badge to toggle the live dice breakdown overlay, or tap the bottom-right GitHub icon to open the repository.
- **Desktop Keyboard**: `SPACE` Roll All, `N` Add Die, `C` Reset Dice, `M` Toggle Motion, `L` / `TAB` Toggle Dice List Overlay, `T` Cycle Table, `O` Cycle Theme Variant, `F11` Fullscreen, `ESC` Quit.

## Building

### Windows Native (WebGPU)
```powershell
.\build.ps1 -NoRun
```

### WebAssembly (iOS Safari & Android Chrome)
Activate the Emscripten SDK (`emsdk_env.ps1`), then run:
```powershell
.\build_web.ps1 -Backend WebGPU
# Or for maximum compatibility on older iOS/Android browsers:
.\build_web.ps1 -Backend WebGL2
```

> **Testing on iOS Safari**: `DeviceMotionEvent` requires **HTTPS** and a user gesture. Serve `build-web/` over HTTPS (e.g. via a local HTTPS proxy/tunnel or static HTTPS host) and tap **"Enable Motion & Audio"** when prompted.
