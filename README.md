# Quake2 for Analogue Pocket

The approved Pocket release is the native6 renderer with tiny audio, paired
with the restored OS30 core using 64 KiB instruction and data caches.
The user confirmed that restoring this core recovered performance.

Use the self-contained [approved app component](release/approved-os30/README.txt):

```sh
make approved-verify
make approved-rebuild
make approved-export
```

The rebuild extracts the pinned game and SDK into a new directory and checks
that the resulting ELF is byte-identical to the approved app. It requires
the recorded RISC-V GCC 15.2.0 toolchain. Export creates
`build/releases/quake2-approved-os30.zip`, containing the app, corresponding
source, build helper and license notices. It does not access a device.

| Component | SHA-256 |
| --- | --- |
| Approved app | `10581bdb05e98c87dcd08abb2798549267793920f6c91e1c6be964b0dd9fb636` |
| Required OS30 core | `7c7021e65b0bf02b5522be9b184bb9e36497f989f403149b9f98fe1ebbe82551` |

The matching core profile is `release/os30-quake2` in openfpgaCore. Its
`tools/core_release.py` verifies and exports the pinned core and source.
To check pairing while exporting the app:

```sh
make approved-export APPROVED_OUTPUT=build/releases/quake2-paired.zip \
  APPROVED_CORE=../openfpgaCore/build/releases/os30-quake2/qualification/core/os30.rbf_r
```

Create a complete Pocket SD-layout package from the same inputs:

```sh
make approved-package \
  APPROVED_CORE=../openfpgaCore/build/releases/os30-quake2/qualification/core/os30.rbf_r
```

This writes `build/releases/quake2-approved-pocket.zip`, with the exact
OS runtime, loader, launcher metadata, app and supplied core, plus game
source and license notices. The command verifies every payload hash and
performs no device writes. User PAKs, config/autoexec and saves are excluded.
The shipped quake2.ini contains boot defaults; preserve customized launcher
arguments when updating an existing installation.
See [Pocket package instructions](release/approved-os30/POCKET-PACKAGE.txt).

The OS30 profile preserves Dock support and all 32 hardware audio voices.
Its configured clock remains 100 MHz; the selected image's worst-corner
estimate is 90.69 MHz, so it is **not timing-closed at 100 MHz**. No new
Pocket FPS claim is made by this packaging cleanup.

The working `src/quake2` and `src/sdk` trees contain separate development
work. Their normal build/package targets do not reproduce the approved ELF.
The older `quake2-other-20261014` package is withdrawn after a hardware
regression; ordinary Pocket `make release` refuses to publish that
development path. The approved targets use their own frozen source and SDK.

## Controls

The layout follows the Quake port. L1 and R1 are modifiers.

| Button | Alone | With L1 | With R1 |
| --- | --- | --- | --- |
| D-pad Up/Down | Walk forward/back | | |
| D-pad Left/Right | Turn | Strafe | |
| A | Fire | | Look up |
| B | Use inventory item | | Look down |
| X | Jump / swim up | | Next weapon |
| Y | Crouch / swim down | | Previous weapon |
| L2 | Walk (`cl_run 1` makes running the default) | | |
| R2 | Fire | | |
| Start | Menu | | |
| Select | Inventory | | |

Each modified action is its own key (`DPAD_LEFT_ALT`, `A_ALT` and so on), so
Options → Customize controls rebinds it like any other. A config saved by the
previous layout (`of_pad_bindings 1`) is moved to this one once at start-up.
The FPS counter is off by default; Options → Video → show fps turns it on.

## Development tree on the standard os30 (SDK 0.9.10)

SDK 0.9.10 ships the Half-Life profile as the standard `os30.rbf_r` (core
0.9.7). The development renderer never used what that image removed: it
draws with 0x4A/0x4E RGB565 triangles, the 0x59/0x5B geometry worker,
CLEAR_RECT and the plain const-alpha blend, and it never sets the combiner,
texture mirror or 0x4B triangle. It uses two of the new extensions, each
found in `GPU_STATUS` and each with a console variable (set it to 0 in
`config.cfg` to keep the previous path):

- `ofgl_alias` (bit 14, 0x5D Q24.8 vertices): alias models that need no
  clipping and are not the weapon go to the geometry worker, which
  transforms, culls and sets up their triangles. Edges and texel choices can
  differ from the CPU path by a subpixel.
- `ofgl_fragment` (bit 12, 0x60 fragment state): translucency blends with
  an 8-bit alpha and no ordered dither, and a new particle alpha no longer
  re-arms the triangle state.

Without those bits (older cores, MiSTer) the renderer is unchanged.

Dated experiments, including rejected cache changes, remain in
[optimization notes](docs/README.md). The inherited
[SDK reference](docs/SDK_REFERENCE.md) is retained for development; its
generic hardware descriptions and quick-start instructions do not define
this release. OS20/OS25 and MiSTer are not qualified by the OS30 release kit.

The [OS25 sweep](docs/os25-sweep-20261015.txt) records the separate seven-game
review, FPGA seed results, and staged source updates for Doom, Quake and
Second Reality. Those updates preserve this Quake2 OS30 release.
The seven-game SD bundle was withdrawn after reproducing Hexen's GPU startup
failure; the [Hexen repair review](docs/hexen-review-20261016.txt) records the
replacement application, source fixes and measured optimizations.
The [Duke3D review](docs/duke-review-20261016.txt) records further OS25
application optimizations and a drawing-order fix, staged separately.

No publishing, deployment or source-branch merge is performed by the
approved verify/rebuild/export commands.
