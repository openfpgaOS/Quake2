# Quake II for Analogue Pocket

A native port of id Software's **Quake II** (1997) to the
[Analogue Pocket](https://www.analogue.co/pocket), built on the
[openfpgaOS SDK](https://github.com/openfpgaOS/openfpgaSDK) 1.3. The engine is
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

## Controller and multiplayer through the link port

With a ChisLink in the link port, one Xbox Wireless Controller
works as player 1, without the dock. It connects by itself after the start, which
can take 30 seconds. The first time, hold its pair button until the light blinks
fast. View is Select and Menu is Start.

To play with others, choose **Multiplayer**, then join a network server or start one.
**play over** says what is in the link port. It starts on what was found there:

| What is in the link port | Players | |
| --- | --- | --- |
| ChisLink | up to the limit of the host | over Wi-Fi, also with a PC |
| Game Boy Advance link cable | 2 | between two Pockets |
| Game Boy Advance Wireless Adapter | 2 to 4 | one on every Pocket |

All Pockets need the same version of the game. Plug the cable or adapter in before
you connect. If it comes loose during a game, plug it back in: the others
wait about two minutes for you. The Xbox controller needs the ChisLink, so it does not
work together with a cable or an adapter.

With the ChisLink, the game turns the
Wi-Fi on and lists the servers in the same network and the public ones on the
internet, with map, players and ping. You can also enter an address in the address
book. The server can be any PC with a Quake II that speaks the 3.20 protocol, such
as [Yamagi Quake II](https://github.com/yquake2/yquake2).

Public servers are listed only if their map is in your pak files. Nothing is
downloaded, so the models and sounds of mods are missing, and some team games can't
be fully used with a controller. The list comes from `master.quakeservers.net`;
`set cl_master` in `config.cfg` changes that.

The ChisLink must already know your Wi-Fi. To keep the Wi-Fi and the controller
connected at the same time, it needs our own firmware, *pocketlink*: see the
[core release](https://github.com/openfpgaOS/openfpgaCore/releases/tag/openfpgaos-pocket-v1.3.0). With the maker's firmware, use one of the two.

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
