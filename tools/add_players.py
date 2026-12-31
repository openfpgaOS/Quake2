#!/usr/bin/env python3
"""Put the players/ folder of a Quake II installation into a pak file.

The game keeps the looks of other players in loose files (baseq2/players/), and
the Pocket only opens pak files. Without them other players are diamonds.

    python3 tools/add_players.py <baseq2 folder> <new pak2.pak>

Reads <baseq2>/pak2.pak (none is fine) and <baseq2>/players/. Changes neither.
"""
import struct
import sys
from pathlib import Path

ENTRY = struct.Struct("<56sii")


def read_pak(data):
    magic, start, length = struct.unpack_from("<4sii", data)
    if magic != b"PACK" or length % 64 or start < 12 or length < 0 or start + length > len(data):
        sys.exit("pak2.pak is not a pak file")
    files = {}
    for raw, pos, size in ENTRY.iter_unpack(data[start:start + length]):
        name = raw.split(b"\0")[0].decode("latin-1")
        if pos < 0 or size < 0 or pos + size > len(data):
            sys.exit("pak2.pak is damaged at " + name)
        files[name] = data[pos:pos + size]
    return files


def write_pak(files):
    body, table = bytearray(), bytearray()
    for name, data in files.items():
        raw = name.encode("latin-1")
        if len(raw) > 55:
            sys.exit("name too long: " + name)
        table += ENTRY.pack(raw, 12 + len(body), len(data))
        body += data + bytes(-len(data) % 4)
    return struct.pack("<4sii", b"PACK", 12 + len(body), len(table)) + body + table


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    base, target = Path(sys.argv[1]), Path(sys.argv[2])
    old = base / "pak2.pak"
    if target.exists():
        sys.exit("%s exists already; choose another name" % target)
    files = read_pak(old.read_bytes()) if old.exists() else {}
    before = dict(files)
    known = {name.lower() for name in files}
    added = 0
    for path in sorted((base / "players").rglob("*")):
        name = path.relative_to(base).as_posix().lower()
        # The game reads models, skins with their icons, and sounds.
        if path.is_file() and path.suffix.lower() in (".md2", ".pcx", ".wav") and name not in known:
            files[name] = path.read_bytes()
            added += 1
    for need in ("tris.md2", "weapon.md2", "grunt.pcx", "grunt_i.pcx"):
        if "players/male/" + need not in {n.lower() for n in files}:
            sys.exit("players/male/%s is missing in %s" % (need, base))
    pak = write_pak(files)
    again = read_pak(pak)
    if again != files or any(again[n] != d for n, d in before.items()):
        sys.exit("internal error: the new pak does not read back")
    target.write_bytes(pak)
    print("%s: %d files from pak2.pak, %d added, %.1f MB" % (target, len(before), added, len(pak) / 1e6))


if __name__ == "__main__":
    main()
