#!/usr/bin/env python3
"""The Hexen repair must not replace another game or bypass pairing checks."""
from pathlib import Path
import tempfile,sys,json,hashlib,importlib.util
root=Path(__file__).resolve().parents[3]
spec=importlib.util.spec_from_file_location('deploy',root/'tools/deploy_os25_games.py');d=importlib.util.module_from_spec(spec);spec.loader.exec_module(d)
def sha(b):return hashlib.sha256(b).hexdigest()
with tempfile.TemporaryDirectory(prefix='hexen-deploy-') as tmp:
 base=Path(tmp);p=base/'package';p.mkdir();card=base/'card';card.mkdir()
 def put(rel,data):
  x=card/rel;x.parent.mkdir(parents=True,exist_ok=True);x.write_bytes(data)
 app=d.APP_DESTINATIONS['hexen'];put(app,b'original hexen');(p/'hexen.elf').write_bytes(b'fixed hexen')
 guards={}
 for rel in d.REQUIRED_GUARDS['hexen']:
  data=rel.encode();put(rel,data);guards[rel]=sha(data)
 put(d.APP_DESTINATIONS['doom'],b'preserve doom');put('Saves/Hexen_0.sav',b'preserve save')
 manifest={'schema':1,'scope':'hexen-repair','games':['hexen'],'guards':guards,'files':[{'game':'hexen','destination':app,'payload':'hexen.elf','sha256':sha(b'fixed hexen'),'before_sha256':sha(b'original hexen')}]}
 d.save(p/'manifest.json',manifest)
 before={str(f.relative_to(card)):f.read_bytes() for f in card.rglob('*') if f.is_file()}
 r=d.install(p,card,apply=True);assert r['deployed'],r
 assert (card/app).read_bytes()==b'fixed hexen'
 assert all((card/rel).read_bytes()==data for rel,data in before.items() if rel!=app)
 manifest['withdrawn']='test withdrawn compatibility regression';d.save(p/'manifest.json',manifest)
 assert 'withdrawn' in d.install(p,card,apply=True)['error']
 restore=d.install(p,card,apply=True,restore=Path(r['backup']));assert restore['deployed'],restore
 assert all((card/rel).read_bytes()==data for rel,data in before.items())
 del manifest['withdrawn'];manifest['files'][0]['game']='doom';manifest['files'][0]['destination']=d.APP_DESTINATIONS['doom'];d.save(p/'manifest.json',manifest)
 assert 'Out-of-scope' in d.install(p,card,apply=True)['error']
 manifest['games']=['doom'];d.save(p/'manifest.json',manifest)
 assert 'scope' in d.install(p,card,apply=True)['error']
print(json.dumps({'passed':True,'checks':['scoped install','other games and saves unchanged','withdrawn normal install refused','withdrawn backup restore works','out-of-scope payload refused','mismatched scope refused'],'installer_sha256':sha((root/'tools/deploy_os25_games.py').read_bytes())},indent=2))
