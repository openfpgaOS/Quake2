#!/usr/bin/env python3
"""Build one private Hexen candidate from a frozen source tree and postimages."""
from pathlib import Path
import argparse,hashlib,json,shutil,subprocess
p=argparse.ArgumentParser();p.add_argument('--base',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--file',action='append',default=[]);a=p.parse_args()
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
out=a.out.resolve();out.mkdir(parents=True,exist_ok=False);tree=out/'source';shutil.copytree(a.base.resolve(),tree,symlinks=True)
inputs={str(p.relative_to(tree)):sha(p) for p in (tree/'src').rglob('*') if p.is_file()}
for pair in a.file:
    rel,source=pair.split('=',1);d=tree/rel
    assert d.resolve().is_relative_to(tree) and d.is_file(),rel
    shutil.copyfile(source,d)
after={str(p.relative_to(tree)):sha(p) for p in (tree/'src').rglob('*') if p.is_file()}
obj=out/'obj';command=['make','-C',str(tree/'src/hexen'),'USE_SDK_CONTAINER=0','TARGET=pocket','OBJ_DIR='+str(obj),str(obj/'app.elf'),'-j4']
with (out/'build.log').open('w') as log:subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True)
result={'base':str(a.base.resolve()),'inputs_before':inputs,'inputs_after':after,'changed':[r for r in after if after[r]!=inputs.get(r)],'command':command,'elf':str(obj/'app.elf'),'elf_sha256':sha(obj/'app.elf'),'size':subprocess.check_output(['riscv64-elf-size',str(obj/'app.elf')],text=True)}
(out/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({k:result[k] for k in ['elf','elf_sha256','size']}))
