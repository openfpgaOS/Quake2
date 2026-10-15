#!/usr/bin/env python3
"""Reproduce OS30 subpixel edge-divisor overflow using the GPU RTL replay tool."""
import argparse, json, struct, subprocess
from pathlib import Path

TRIANGLE = [(-100.0, -400.0), (50.0, 100.0), (480.0, 600.0)]
WIDTH, HEIGHT = 320, 240

def clip(poly, axis, boundary, sign):
    result=[]
    for i,b in enumerate(poly):
        a=poly[i-1]
        da=sign*(a[axis]-boundary); db=sign*(b[axis]-boundary)
        if da>=0: result.append(a)
        if (da>=0)!=(db>=0):
            f=da/(da-db)
            result.append(tuple(a[k]+f*(b[k]-a[k]) for k in (0,1)))
    return result

def vector(poly):
    # 17-word sticky RGB565 state: white 8x8 texture, subpixel Y, no depth.
    state=[0,640,2,0x300000,8,0x70007,0x800010a4,0,0,0,0,0x400000,640,2,320<<16,240<<16,0]
    words=[0x4a000011,*state]
    for i in range(2,len(poly)):
        verts=[poly[0],poly[i-1],poly[i]]
        xy=[((round(y*16)&65535)<<16)|(round(x*16)&65535) for x,y in verts]
        # Packed RGB form: XY[3], S[3], T[3], zi[3], RGB[2], depth[3].
        words += [0x4e000011,*xy,*([0]*6),*([1<<20]*3),0xffffffff,0xffff,*([1<<25]*3)]
    def mem(addr,data):
        return b'MEM1'+struct.pack('<II',addr,len(data))+data+bytes((-len(data))%4)
    return (mem(0,bytes(WIDTH*HEIGHT*2))+mem(0x300000,b'\xff'*128)+
            b'CMDS'+struct.pack('<I',len(words))+struct.pack('<%dI'%len(words),*words)+
            b'DUMP'+struct.pack('<II',0,WIDTH*HEIGHT*2)+b'END.')

def expected_mask(poly):
    result=[]
    for y in range(HEIGHT):
        for x in range(WIDTH):
            edges=[]
            for i,a in enumerate(poly):
                b=poly[(i+1)%len(poly)]
                edges.append((b[0]-a[0])*(y+0.5-a[1])-(b[1]-a[1])*(x+0.5-a[0]))
            result.append(all(v>=0 for v in edges) or all(v<=0 for v in edges))
    return result

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--replay',type=Path,required=True)
    ap.add_argument('--expect-fixed',action='store_true');ap.add_argument('--out',type=Path,required=True);args=ap.parse_args();args.out.mkdir(parents=True,exist_ok=True)
    bounded=clip(clip(TRIANGLE,1,-128,1),1,368,-1)
    expected=expected_mask(TRIANGLE);results={}
    for name,poly in [('original',TRIANGLE),('bounded',bounded)]:
        vec=args.out/(name+'.vec');vec.write_bytes(vector(poly));dest=vec.with_suffix('.bin')
        with vec.with_suffix('.log').open('w') as log:
            subprocess.run([str(args.replay),str(vec),str(dest)],stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120)
        raw=dest.read_bytes();assert len(raw)==WIDTH*HEIGHT*2
        pixels=list(struct.unpack('<%dH'%(WIDTH*HEIGHT),raw));mask=[bool(v) for v in pixels]
        false_positive=sum(a and not b for a,b in zip(mask,expected));false_negative=sum(b and not a for a,b in zip(mask,expected))
        results[name]={'vertices':poly,'drawn_pixels':sum(mask),'reference_pixels':sum(expected),'extra_pixels':false_positive,'missing_pixels':false_negative}
        # Gray=correct, red=outside the source triangle, blue=missing coverage.
        rgb=bytes(c for a,b in zip(mask,expected) for c in ((255,0,0) if a and not b else (0,128,255) if b and not a else (210,210,210) if a else (0,0,0)))
        vec.with_suffix('.ppm').write_bytes(b'P6\n320 240\n255\n'+rgb)
    (args.out/'result.json').write_text(json.dumps(results,indent=2)+'\n');print(json.dumps(results,indent=2))
    error=results['original']['extra_pixels']+results['original']['missing_pixels']
    assert error < 100 if args.expect_fixed else error > 1000
    # Fixed-point edge rounding can move a handful of boundary pixels.
    assert results['bounded']['extra_pixels']+results['bounded']['missing_pixels']<100
if __name__=='__main__':main()
