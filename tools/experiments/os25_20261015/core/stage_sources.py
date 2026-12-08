#!/usr/bin/env python3
"""Verify and stage the exact sources into a new directory; no build/deploy."""
from pathlib import Path
import hashlib,json,sys,tarfile,shutil
base=Path(__file__).resolve().parent
dest=Path(sys.argv[1]).resolve()
if dest.exists():raise SystemExit('Destination must not exist')
manifest=json.loads((base/'source-manifest.json').read_text())
with tarfile.open(base/'source.tar.gz') as tar:
    members=tar.getmembers()
    if len(members)!=len(manifest):raise SystemExit('Archive inventory mismatch')
    for item in members:
        if not item.isfile() or item.name not in manifest:raise SystemExit('Unexpected archive member')
        if hashlib.sha256(tar.extractfile(item).read()).hexdigest()!=manifest[item.name]:raise SystemExit('Source hash mismatch')
    dest.mkdir(parents=True)
    for item in members:
        path=dest/'source'/item.name
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(tar.extractfile(item).read())
        path.chmod(item.mode & 0o777)
shutil.copy2(base/'run_native.py',dest/'run_native.py')
print('Staged verified sources:',dest)
