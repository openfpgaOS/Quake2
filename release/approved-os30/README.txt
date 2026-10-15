Quake2 approved OS30 app component

This is the native6 renderer with the tiny-audio sample-cache opt-in, paired
with the restored I64/D64 OS30 core. It is independent of this repository's
development working tree and live SDK. The app's 731-input source archive
includes its exact SDK headers, startup objects and musl libraries.

Approved app SHA256:
  10581bdb05e98c87dcd08abb2798549267793920f6c91e1c6be964b0dd9fb636
Required OS30 core SHA256:
  7c7021e65b0bf02b5522be9b184bb9e36497f989f403149b9f98fe1ebbe82551

Verify using Python 3, without compilers or hardware:
  python3 release.py verify
Extract source to a NEW directory:
  python3 release.py stage /path/to/new/source
Reproduce the exact approved ELF with the recorded host toolchain:
  python3 release.py rebuild /path/to/new/build --jobs 4
Export the complete app component, including corresponding source/notices:
  python3 release.py export /path/to/new/quake2-approved-os30.zip
Assemble a complete Pocket distribution with the exact supplied core:
  python3 release.py package /path/to/new/quake2-approved-pocket.zip --core /path/to/os30.rbf_r

The rebuild uses riscv64-elf-gcc (Arch Linux Repositories) 15.2.0,
SOURCE_DATE_EPOCH=1791806400, the pinned libgcc runtime and archived SDK.
It compiles only the ELF and requires byte identity with the approved app.
rebuild-20261014.json and build-20261014.log.gz record the fresh successful
release-readiness rebuild; its ELF matches the approved app exactly.
No device is accessed; no game assets, save files or user config are copied.
A different compiler may produce a usable development build, but is not
accepted as reproduction of this release.

app.elf belongs at Assets/quake2/common/quake2.elf in the matching Pocket
payload. The package command adds the bundled hash-pinned OS runtime,
loader, launcher/core metadata and supplied approved core. Its ZIP includes
corresponding game source and notices. POCKET-PACKAGE.txt documents layout
and user-supplied PAKs; user config/autoexec and saves are excluded. The
shipped quake2.ini is approved boot configuration, not a copy of user
preferences; existing launcher/ARGS customizations require preservation.
The export command
continues to produce only the app/source component.

source-manifest.json and clean-rebuild.json are unchanged historical
provenance. The former lists a historical source.patch not carried by that
older app component; the complete source.tar.gz is present and all 731
members are checked directly. release.json is this component's complete
file inventory. Historical receipts do not claim this newly exported ZIP
was installed; no new deployment or Pocket measurement is made here.

The user confirmed performance recovered after restoring I64. The core
retains all 32 audio voices and Dock support. Its configured clock remains
100 MHz, while its recorded worst-corner estimate is 90.69 MHz: it has not
closed timing at 100 MHz. Quake2-specific native rendering does not qualify
this app/core pair for OS20, OS25 or SM64.

License notices are in licenses/. Quake II/yquake2 is GPLv2-or-later;
SDK-owned code identifies Apache-2.0; musl and embedded third-party files
carry their original notices. The archive contains the corresponding game
and SDK source used to build the app; pinned musl source/build provenance
is described in licenses/THIRD-PARTY.txt.
