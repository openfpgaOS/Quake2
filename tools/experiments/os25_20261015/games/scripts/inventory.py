from pathlib import Path
import hashlib,json,subprocess,re
root=Path('/home/alberto/Repos'); out=Path('/tmp/os25-games-20261015/games')
ports=['Doom','Quake','SM64','Diablo','Duke3D','ScummVM','SecondReality','Wolfenstein']
nonports=['Diablo64','Diablo64-public','DoomN64','Fly']
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def git(p,*a):
 q=subprocess.run(['git','-C',str(p),*a],capture_output=True,text=True);return q.stdout.strip() if q.returncode==0 else None
records=[]
for name in ports+nonports+['openfpgaSDK']:
 r=root/name; item={'repo':name,'openfpga_port':name in ports,'sdk':name=='openfpgaSDK','head':git(r,'rev-parse','HEAD'),'tracked_changes':(git(r,'status','--porcelain','-uno') or '').splitlines(),'runtime':[],'selected_cores':[],'build_flags':{},'tools':[]}
 runtime=r/'runtime/pocket'
 if runtime.exists():
  for p in sorted(runtime.iterdir()):
   if p.is_file() and (p.suffix in ['.bin','.rbf_r','.elf']):item['runtime'].append({'path':str(p.relative_to(r)),'bytes':p.stat().st_size,'sha256':sha(p)})
 for patt in ['dist/*/Cores/*/core.json','build/pocket/*/Cores/*/core.json']:
  for p in sorted(r.glob(patt)):
   if '/sdk/' in str(p):continue
   try:
    d=json.loads(p.read_text());core=d.get('core',{});selections=[]
    for c in core.get('cores',[]):
     f=c.get('filename');a=p.parent/(f or '')
     selections.append({'filename':f,'exists_in_package':a.is_file(),'sha256':sha(a) if a.is_file() else None})
    item['selected_cores'].append({'path':str(p.relative_to(r)),'sha256':sha(p),'metadata':core.get('metadata'),'selections':selections})
   except Exception as e:item['selected_cores'].append({'path':str(p),'error':str(e)})
 makefiles=[r/'Makefile']+list(sorted((r/'src').glob('*/Makefile')))
 for p in makefiles:
  if p.is_file() and p.parent.name not in ['apps','tools','sdk']:
   lines=p.read_text(errors='replace').splitlines()
   item['build_flags'][str(p.relative_to(r))]=[{'line':i+1,'text':v} for i,v in enumerate(lines) if re.search(r'march|mabi|CFLAGS|CXXFLAGS|LDFLAGS|CPU|CORE\s*[:?+]?=|LTO|FAST|fp-contract|USE_SDK_CONTAINER',v)]
 if (r/'tools').exists():item['tools']=[p.name for p in sorted((r/'tools').iterdir()) if p.is_file() and re.search(r'check|test|bench|build|smoke',p.name)]
 records.append(item)
(out/'inventory.json').write_text(json.dumps(records,indent=2)+'\n')
for i in records:
 print(i['repo'], 'openfpga' if i['openfpga_port'] else 'SDK' if i['sdk'] else 'other', 'trackedchanges='+str(len(i['tracked_changes'])), 'runtime='+','.join(Path(x['path']).name+':'+x['sha256'][:12] for x in i['runtime']))
 for c in i['selected_cores']:print('  '+c['path']+' '+','.join(str(s['filename'])+':'+str(s['sha256'])[:12] for s in c.get('selections',[])))
