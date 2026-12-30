# Quake II for Analogue Pocket

A native port of id Software's **Quake II** (1997) to the
[Analogue Pocket](https://www.analogue.co/pocket), built on the
[openfpgaOS SDK](https://github.com/openfpgaOS/openfpgaSDK) 1.2. The engine is
[Yamagi Quake II](https://github.com/yquake2/yquake2). Game logic runs on the
RISC-V soft CPU, and the openfpgaOS os30 GPU draws the world, models and
effects as hardware triangles. Sound effects play on the 32-voice hardware
mixer.

Game data is **not** included. Use the files from your own copy of Quake II.

## Installing

1. Download `quake2-vX.Y.Z.zip` from the releases page.
2. Unzip it onto the root of the SD card, merging into `Assets/`, `Cores/`
   and `Platforms/`.
3. Copy `pak0.pak` from your game's `baseq2/` folder to
   `Assets/quake2/common/`, plus `pak1.pak` and `pak2.pak` if your copy has
   them.

The core appears under **openFPGA → Quake II**.

The memory runs at 158.3 MHz, which has only been tested on one Pocket. See the
release notes if the game crashes or shows picture errors.

## Controls

L1 and R1 are modifiers. The layout follows the Quake port.

| Button | Alone | With L1 | With R1 |
| --- | --- | --- | --- |
| D-pad Up/Down | Walk forward/back | | |
| D-pad Left/Right | Turn | Strafe | |
| A | Fire | | Look up |
| B | Use inventory item | | Look down |
| X | Jump / swim up | | Next weapon |
| Y | Crouch / swim down | | Previous weapon |
| L2 | Walk | | |
| R2 | Fire | | |
| Start | Menu | | |
| Select | Inventory | | |

On an analog controller in the dock, the left stick moves and strafes and the
right stick looks around. Every action can be rebound in Options → Customize
controls. The FPS counter is off by default (Options → Video → show fps).

A keyboard and a mouse in the dock work as well, in any USB port.

## Saves

Ten save slots, including the autosave and quicksave, and your settings are
kept on the SD card under `Saves/quake2/`.

## Building

```sh
make build   CORE=quake2   # Pocket ELF
make test    CORE=quake2   # desktop SDL2 build
make package CORE=quake2   # SD-card ZIP in releases/pocket/
```

This repository is a fork of the openfpgaOS SDK. The game lives in
`src/quake2/`; `src/sdk/`, `src/apps/`, `scripts/`, `tools/` and `runtime/`
come from the SDK. See [GETTING_STARTED.md](GETTING_STARTED.md).

## License

The engine and game code are GPL-2.0 (`src/quake2/LICENSE`). The SDK and the
openfpgaOS runtime are Apache-2.0. Quake II is a trademark of id Software.
