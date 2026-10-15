Quake2 additional optimization update — 2026-10-14

Selected application: shared GPU transport flush, active world texture chains,
and the exact-sequence scalar RNG simplification. The larger trig and world
caches are not selected after combined measurement. Modeled CPU reductions
are 3.63% main, 3.10% sound and 2.93% walking, relative to the preceding update.
These are simulator estimates, not physical Pocket FPS measurements.

Normal ELF: b0d6929cdffe5aa426443f46dcf10de29dc1a636010940de716c5fd55554cb6d
Profile ELF: ad1f2966b7da612393fe8fb5f68223aabcace810064b2c7146582877bdf93d97
Core SHA256: a1c941738cb584cf1579afbfc38ac50be8341ea9639f9840d0a310f578097ad1

The FPGA core and installer are unchanged. The previously authorized
experimental core is configured at 100 MHz but has -1.038 ns setup slack.
This app update does not qualify core timing or physical stability.

Install locally after mounting the existing POCKETDEV card:
  python3 build/experimental/quake2-other-20261014/deployment/install.py /run/media/alberto/POCKETDEV

Run from the Quake2 repository root. Use --check to check the pairing and
mount without copying. Use --profile only for diagnostic collection; normal
installation uses quake2.elf. Both use the existing Quake2 launcher/core.
The installer verifies the tested OS/loader pairing and backs up all three
replaced files in deployment/backups. It preserves settings, saves, assets,
OS and launcher entries, and verifies installed checksums. Use --restore
BACKUP_DIRECTORY to restore a recorded backup.

Validation: all600 worker-mode workload frames preserve commands/order/tail,
full CPU framebuffer bytes and audio service counts. Eighteen sanitizer
groups and geometry/transport-order checks pass. Four actual GPU RTL samples
preserve all color/depth bytes. The profiling build preserves main output.

This package is staged, not deployed. The card was detected as /dev/sda1 with
label POCKETDEV but was unmounted in this session. Session write access is
restricted to the repository and /tmp; run the installer locally when mounted.
Full report: docs/quake2-other-20261014.txt
