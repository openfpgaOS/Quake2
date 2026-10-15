from pathlib import Path
import hashlib, importlib.util, json, os, shutil, tempfile
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path('/home/alberto/Repos/Quake2')
spec = importlib.util.spec_from_file_location('deploy', ROOT/'tools/deploy_quake2_gpu.py')
deploy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deploy)
SOURCE = ROOT/'build/experimental/quake2-gpu-20261011/deployment'
CARD = Path('/run/media/alberto/POCKETDEV')
checks = []

def hashes(root):
    return {str(p.relative_to(root)):deploy.digest(p) for p in root.rglob('*') if p.is_file()}

with tempfile.TemporaryDirectory(prefix='q2-deployment-test-') as temporary:
    base = Path(temporary); package = base/'package'; card = base/'card'
    shutil.copytree(SOURCE, package)
    manifest = json.loads((package/'manifest.json').read_text())
    required = set(deploy.DESTINATIONS.values()) | set(manifest['compatibility']) | {
        'Assets/quake2/thinkelastic.quake2/quake2.json',
        'Assets/quake2/common/quake2.ini',
        'Assets/quake2/common/config.cfg', 'Assets/quake2/common/autoexec.cfg',
        'Saves/quake2/common/config.cfg', 'Saves/quake2/common/quake2.sav'}
    for relative in required:
        dest = card/relative; dest.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(CARD/relative,dest)
    original = hashes(card)
    with patch.object(deploy.os, 'sync'):
        result = deploy.install(package, card)
        assert result['deployed'], result
        for source, relative in deploy.DESTINATIONS.items():
            assert deploy.digest(card/relative) == deploy.digest(package/source)
        assert all(hashes(card)[k] == v for k,v in original.items() if k not in deploy.DESTINATIONS.values())
        checks.append('Normal app/core/metadata installed and verified; config, saves, loader, OS and launcher preserved')
        normal_backup = Path(result['backup'])
        result = deploy.install(package, card, profile=True)
        assert result['deployed'], result
        assert deploy.digest(card/deploy.DESTINATIONS['quake2.elf']) == deploy.digest(package/'quake2-gpuprofile.elf')
        checks.append('Profile mode selects diagnostic ELF at unchanged launch filename')
        result = deploy.install(package, card, restore=normal_backup)
        assert result['deployed'] and hashes(card) == original, result
        checks.append('Verified restore returns all target bytes to original snapshot')
        elf = package/'quake2.elf'; good = elf.read_bytes(); elf.write_bytes(good+b'tamper')
        result = deploy.install(package, card)
        assert not result['deployed'] and not result['changed_files'] and hashes(card) == original
        assert 'checksum' in result['error']
        elf.write_bytes(good)
        checks.append('Tampered package refused before any target changes')
        ini = card/'Assets/quake2/common/quake2.ini'; good_ini = ini.read_bytes()
        ini.write_bytes(good_ini.replace(b'quake2.elf',b'another.elf'))
        result = deploy.install(package, card)
        assert not result['deployed'] and not result['changed_files'] and 'OS config' in result['error'], result
        ini.write_bytes(good_ini)
        checks.append('Mismatched OS boot ELF refused before copying')
        actual_plan = deploy.plan
        def change_source_after_plan(*args, **kwargs):
            result = actual_plan(*args, **kwargs)
            elf.write_bytes(good+b'changed after validation')
            return result
        with patch.object(deploy,'plan',side_effect=change_source_after_plan):
            result = deploy.install(package,card)
        assert not result['deployed'] and not result['changed_files'] and hashes(card) == original, result
        assert 'Staged checksum' in result['error'], result
        elf.write_bytes(good)
        checks.append('Source change after preflight rejected against pinned expected checksum')
        with patch.object(deploy.os,'statvfs',return_value=SimpleNamespace(f_flag=os.ST_RDONLY)):
            result = deploy.install(package, card)
        assert not result['deployed'] and hashes(card) == original
        checks.append('Read-only mount refused without staging files')
        actual_replace = os.replace
        calls = [0]
        def fail_second(source,destination):
            calls[0] += 1
            if calls[0] == 2:
                raise OSError('injected second replacement failure')
            return actual_replace(source,destination)
        with patch.object(deploy.os,'replace',side_effect=fail_second):
            result = deploy.install(package,card)
        assert not result['deployed'] and result['rollback_attempted'], result
        assert not result['rollback_errors'] and not result['changed_files'] and hashes(card) == original, result
        assert not list(card.rglob('.q2gpu-*'))
        checks.append('Mid-replacement failure restores old app and removes all temporary files')
        # A rollback error must disclose the file that remains changed.
        calls[0] = 0
        def fail_after_first(source,destination):
            calls[0] += 1
            if calls[0] >= 2:
                raise OSError('injected replacement and rollback failure')
            return actual_replace(source,destination)
        with patch.object(deploy.os,'replace',side_effect=fail_after_first):
            result = deploy.install(package,card)
        assert not result['deployed'] and result['rollback_errors'], result
        assert result['changed_files'] == [deploy.DESTINATIONS['quake2.elf']], result
        checks.append('Failed rollback reports remaining changed file instead of claiming no modification')
report = {'passed':True,'checks':checks,'installer_sha256':deploy.digest(ROOT/'tools/deploy_quake2_gpu.py'),
          'scope':'Private temporary card fixtures only; real card was read for fixture inputs and never written.'}
Path(__file__).with_name('result.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
