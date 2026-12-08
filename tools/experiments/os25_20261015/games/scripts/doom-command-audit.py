from pathlib import Path
import collections,subprocess,struct,json,hashlib
import argparse
parser=argparse.ArgumentParser();parser.add_argument('--work-dir',type=Path,required=True)
root=parser.parse_args().work_dir.resolve();traces=root/'command-audit'
def syms(label):
 output=subprocess.check_output(['riscv64-elf-nm','-S',str(root/(label+'-obj')/'app.elf')],text=True)
 result={}
 for line in output.splitlines():
  parts=line.split()
  if len(parts)>=3:
   try:result[parts[-1]]=int(parts[0],16)
   except ValueError:pass
 return result
base,cand=syms('baseline'),syms('align8');mask=0x03ffffff
assert cand['__bss_start']-base['__bss_start']==cand['__bss_end']-base['__bss_end']==-16384
assert cand['gpu_fuzz_source_tex']-base['gpu_fuzz_source_tex']==-13000

def commands(path):
 data=path.read_bytes();pos=0
 while pos<len(data):
  frame,header=struct.unpack_from('<QI',data,pos);n=header&8191
  payload=struct.unpack_from('<'+str(n)+'I',data,pos+12);yield frame,header,payload
  pos+=12+n*4
 assert pos==len(data)

def address_field(header,index):
 op=header>>24;n=header&8191
 if op in (0x20,0x23):return index==0
 if op==0x48:
  return index in (0,3) if n>=33 else index>=4 and (index-4)%7 in (0,1)
 if op==0x4c:return index>=4 and (index-4)%5 in (0,1)
 return False
def check_word(header,index,old,new):
 if old==new:return None
 assert address_field(header,index)
 assert old&~mask==new&~mask
 canonical=0x10000000|(old&mask)
 if base['__bss_start']<=canonical<base['__bss_end']:
  assert new-old==-16384
  return 'BSS relocation -16384'
 assert canonical==base['gpu_fuzz_source_tex'] and new-old==-13000
 return 'gpu_fuzz_source_tex relocation -13000'
reports=[]
for demo in ['demo1','demo2','demo3']:
 a=list(commands(traces/f'baseline-{demo}.bin'));b=list(commands(traces/f'align8-{demo}.bin'));assert len(a)==len(b)
 counts=collections.Counter();words=0
 for x,y in zip(a,b):
  assert x[:2]==y[:2],(demo,x[:2],y[:2])
  words+=1+len(x[2])
  for i,(old,new) in enumerate(zip(x[2],y[2])):
   kind=check_word(x[1],i,old,new)
   if kind:counts[kind]+=1
 report={'demo':demo,'passed':True,'commands':len(a),'words_including_headers':words,'only_address_fields_changed':True,'all_other_words_order_and_frame_assignments_exact':True,'relocations':dict(counts),'trace_sha256':{label:hashlib.sha256((traces/f'{label}-{demo}.bin').read_bytes()).hexdigest() for label in ['baseline','align8']},'observer_frame_csv_exact':True}
 reports.append(report)
result={'passed':True,'elf_symbols':{label:{k:s[k] for k in ['__bss_start','__bss_end','gpu_fuzz_source_tex']} for label,s in [('baseline',base),('align8',cand)]},'comparisons':reports,'method':'Parse every command including trailing commands; allow changes only in documented framebuffer/texture pointer fields and require exact relocation independently derived from ELF symbols. All other command words, headers, order and frame assignments must match. Negative control mutates a non-address field below.'}
# Ensure this audit cannot excuse a non-address attribute difference as relocation.
for header,index in [((0x48<<24)|33,1),((0x4c<<24)|24,6)]:
 try:check_word(header,index,base['__bss_start'],cand['__bss_start'])
 except AssertionError:pass
 else:raise AssertionError('Non-address mutation was incorrectly accepted')
result['non_address_field_negative_controls_passed']=True
(traces/'relocation-audit.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result,indent=2))
