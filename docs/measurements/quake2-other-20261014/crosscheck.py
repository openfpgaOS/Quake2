from pathlib import Path
import csv,json,struct,hashlib
T=Path(__file__).resolve().parent;cap=T/'raster/captures/selected';bench=T/'bench/runs/combined-no-world/main'
rows=lambda p:list(csv.DictReader(p.open()))
a=rows(cap/'out/frames.csv');b=rows(bench/'full/frames.csv')[:302]
fields=['frame','host_framecount','buffer','insns','gpu_cmd_words','gpu_pixels','hash_cmd','hash_px','hash_z','hash_pal','mem_hazards','gpu_barriers','gpu_wait_px']
assert len(a)==len(b)==302
assert all(x[k]==y[k] for x,y in zip(a,b) for k in fields)
def commands(p):
 data=p.read_bytes();i=0;out=[]
 while i<len(data):
  f,h=struct.unpack_from('<QI',data,i);n=(h&8191)+1;j=i+8+n*4
  if f<302:out.append(data[i:j])
  i=j
 assert i==len(data)
 return out
assert commands(cap/'commands.bin')==commands(bench/'commands.bin')
cp=(cap/'pixels.bin').read_bytes();bp=(bench/'pixels.bin').read_bytes();assert len(cp)==302*(153600+32) and cp==bp[:len(cp)]
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
assert sha(cap/'app.elf')==sha(T/'production-obj/app.elf')==json.loads((bench/'result.json').read_text())['elf_sha256']
r=dict(passed=True,label='selected',bench_label='combined-no-world',elf_sha256=sha(cap/'app.elf'),frames=302,fields=fields,command_records_frame_below_302_exact=True,full_cpu_rgb565_exact=True,capture_command_sha256=sha(cap/'commands.bin'))
(T/'raster/capture-benchmark-crosscheck.json').write_text(json.dumps(r,indent=2)+'\n');print(json.dumps(r,indent=2))
