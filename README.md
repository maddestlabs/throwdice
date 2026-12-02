# ThrowDice

> **Tactile 3D Dice Tray & Mobile Motion Physics** — a focused C++20 / WebGPU / WebGL2 dice roller derived from TabletopEngine, featuring continuous mobile accelerometer physics (iOS & Android web), direct touch drag-and-throw, procedural tabletop surfaces, and surface-modeled foley acoustics.

## Features
- **3D Rigid-Body Dice Physics**: Multi-die collisions, surface-specific restitution/friction (Felt, Leather, Wood, Marble/Stone, Metal), and instant face-value readout.
- **Continuous Mobile Accelerometer (iOS & Android Web)**:
  - Tilting your phone shifts tray gravity in real time so dice slide and tumble naturally.
  - Shaking or jolting applies continuous 3D acceleration and tumble torque inside a virtual glass-topped dice tray.
  - **On-screen `MOTION: ON / OFF` toggle** lets the user pause or resume accelerometer physics at any time.
- **Direct Multi-Touch Drag & Throw**: Grab, lift, and flick individual dice with mouse or multi-touch even while motion physics is active.
- **Procedural Surfaces & Foley Audio**: Built-in Eatscript table themes (`themes/*.eats`) paired with real-time synthesized clacks and surface thuds.

## Controls
- **Touch / Mouse**: Drag & flick dice, tap bottom HUD buttons (`MOTION`, `ROLL`, `-`, `+`, `LIST`, `TABLE`) or the top-right `TOTAL` badge to toggle the live dice breakdown overlay.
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
