#!/usr/bin/env python3
"""Collect the qualified Duke trial evidence and checksum its local package."""
import hashlib
import json
from pathlib import Path
import shutil
import zipfile

ROOT = Path(__file__).resolve().parents[3]
WORK = ROOT / 'build/duke-review'
PACKAGE = WORK / 'release'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def copy(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def main():
    validation = json.loads((WORK / 'release-validation.json').read_text())
    assert validation['passed']
    assert sha(PACKAGE / 'duke3d.elf') == validation['elf_sha256']
    assert sha(PACKAGE / 'manifest.json') == validation['manifest_sha256']
    assert sha(PACKAGE / 'updates/updates.json') == validation['source_manifest_sha256']
    model = json.loads((WORK / 'model-evidence/report.json').read_text())
    review = json.loads((WORK / 'renderer-audit/final-review.json').read_text())
    assert model['passed'] and review['passed']
    assert model['selected_elf_sha256'] == review['elf_sha256'] == validation['elf_sha256']
    for name, expected in review['selected_source_pins'].items():
        assert sha(PACKAGE / 'updates/files/Duke3D' / name) == expected
    evidence = PACKAGE / 'evidence'
    evidence.mkdir(exist_ok=False)
    for name in ['baseline-receipt.json', 'release-validation.json',
                 'source-scope-validation.json', 'deployment-tests-final.log']:
        copy(WORK / name, evidence / name)
    copy(WORK / 'control/result.json', evidence / 'baseline-build.json')
    copy(WORK / 'combined/result.json', evidence / 'selected-build.json')
    copy(WORK / 'clearbyte-v1/review.json', evidence / 'clearbyte-review.json')
    copy(WORK / 'renderer-audit/review.json', evidence / 'renderer-review.json')
    copy(WORK / 'renderer-audit/final-review.json', evidence / 'final-review.json')
    copy(ROOT / 'docs/duke-review-20261016.txt', evidence / 'review.txt')
    shutil.copytree(WORK / 'model-evidence', evidence / 'model')
    # Keep actual helper fixtures and receipts; exclude host executables.
    final = WORK / 'renderer-audit/final'
    for path in final.rglob('*'):
        if path.is_file() and path.suffix in ('.c', '.h', '.py', '.json', '.log', '.txt'):
            copy(path, evidence / 'helper-tests' / path.relative_to(final))
    for path in Path(__file__).parent.glob('*.py'):
        copy(path, evidence / 'tools' / path.name)
    for name in ['check_shade_cache.py', 'check_slope_ownership.py']:
        copy(WORK / 'renderer-audit' / name, evidence / 'tools' / name)
    # Commercial game data, captures, build products and user state stay private.
    forbidden = {'.grp', '.wad', '.ppm', '.png', '.sav', '.cfg', '.pyc', '.o'}
    files = sorted(path for path in PACKAGE.rglob('*') if path.is_file())
    assert not any(path.suffix.lower() in forbidden for path in files)
    assert not any(path.is_symlink() for path in PACKAGE.rglob('*'))
    sums = PACKAGE / 'SHA256SUMS'
    sums.write_text(''.join(f'{sha(path)}  {path.relative_to(PACKAGE)}\n'
                            for path in files))
    archive = WORK / 'duke3d-os25-optimization-20261016.zip'
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED, compresslevel=9) as output:
        for path in sorted(PACKAGE.rglob('*')):
            if path.is_file():
                output.write(path, path.relative_to(PACKAGE))
    with zipfile.ZipFile(archive) as stored:
        assert stored.testzip() is None
        for line in stored.read('SHA256SUMS').decode().splitlines():
            expected, relative = line.split('  ', 1)
            assert hashlib.sha256(stored.read(relative)).hexdigest() == expected
    receipt = dict(passed=True, archive=str(archive.relative_to(ROOT)),
                   archive_sha256=sha(archive), archive_bytes=archive.stat().st_size,
                   payload_files=len(files) + 1, elf_sha256=validation['elf_sha256'],
                   source_files=validation['source_file_count'],
                   real_device_or_sibling_writes=False)
    (WORK / 'archive-validation.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(json.dumps(receipt, indent=2))


if __name__ == '__main__':
    main()
