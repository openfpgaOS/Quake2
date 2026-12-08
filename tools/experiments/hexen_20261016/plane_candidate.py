#!/usr/bin/env python3
"""Create a Hexen floor-span candidate without changing the source repository."""
from pathlib import Path
import argparse,difflib,hashlib,json
p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--out',type=Path,required=True);a=p.parse_args()
s=a.source.read_text();original=s
needle='fixed_t cachedystep[SCREENHEIGHT];'
assert s.count(needle)==1
s=s.replace(needle,needle+'\nstatic byte cachedstepsvalid[SCREENHEIGHT];\nstatic unsigned cachedlightindex[SCREENHEIGHT];')
s=s.replace('''        ds_xstep = cachedxstep[y] = FixedMul(distance, basexscale);
        ds_ystep = cachedystep[y] = FixedMul(distance, baseyscale);''','''        cachedstepsvalid[y] = 0;
        index = (unsigned) distance >> LIGHTZSHIFT;
        if (index >= MAXLIGHTZ)
            index = MAXLIGHTZ - 1;
        cachedlightindex[y] = index;''',1)
s=s.replace('''        ds_xstep = cachedxstep[y];
        ds_ystep = cachedystep[y];''','''        index = cachedlightindex[y];''',1)
old='''            index = distance >> LIGHTZSHIFT;
            if (index >= MAXLIGHTZ)
            {
                index = MAXLIGHTZ - 1;
            }
            gpu_light = planezlightrow[index];'''
assert s.count(old)==1;s=s.replace(old,'            gpu_light = planezlightrow[index];',1)
needle='    length = FixedMul(distance, distscale[x1]);'
assert s.count(needle)==1
s=s.replace(needle,'''    /* Parametric GPU spans need distance/light only. Calculate CPU texture
     * steps lazily, retaining the exact fallback mapping for mixed paths. */
    if (!cachedstepsvalid[y])
    {
        cachedxstep[y] = FixedMul(distance, basexscale);
        cachedystep[y] = FixedMul(distance, baseyscale);
        cachedstepsvalid[y] = 1;
    }
    ds_xstep = cachedxstep[y];
    ds_ystep = cachedystep[y];

'''+needle,1)
old='''        index = distance >> LIGHTZSHIFT;
        if (index >= MAXLIGHTZ)
        {
            index = MAXLIGHTZ - 1;
        }
        ds_colormap = planezlight[index];'''
assert s.count(old)==1;s=s.replace(old,'        ds_colormap = planezlight[index];',1)
# planeheight is an absolute distance, including zero. Use an impossible
# nonnegative-distance sentinel so a zero-height first span cannot reuse the
# preceding frame's distance/steps.
old='    memset(cachedheight, 0, sizeof(cachedheight));'
assert s.count(old)==1;s=s.replace(old,'    memset(cachedheight, 0xff, sizeof(cachedheight));',1)
# The split path previously wrote past visplanes when R_FindPlane had filled
# the last slot. Keep the same explicit limit used by R_FindPlane.
needle='    // Make a new visplane\n'
assert s.count(needle)==1
s=s.replace(needle,'''    if (lastvisplane == visplanes + MAXVISPLANES)
        I_Error("R_CheckPlane: no more visplanes");

'''+needle,1)
a.out.mkdir(parents=True,exist_ok=True)
(a.out/'r_plane.c').write_text(s)
(a.out/'planes.patch').write_text(''.join(difflib.unified_diff(original.splitlines(True),s.splitlines(True),fromfile='a/src/hexen/hexen/r_plane.c',tofile='b/src/hexen/hexen/r_plane.c')))
(a.out/'planes.json').write_text(json.dumps({'before_sha256':hashlib.sha256(original.encode()).hexdigest(),'after_sha256':hashlib.sha256(s.encode()).hexdigest(),'source':str(a.source.resolve())},indent=2)+'\n')
