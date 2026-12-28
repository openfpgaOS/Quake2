#!/usr/bin/env python3
"""Test real geometry capability discovery and packet emitters with a bounded ring."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
from check_quake2_textures import function

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'src/quake2/openfpga/of_emit_q2.c').read_text()
with tempfile.TemporaryDirectory(prefix='quake2-geometry-') as temp:
    work = Path(temp)
    texture_names = ['ofq2_texture_route_sdram', 'OFQ2_Init', 'OFQ2_TexInit',
                     'OFQ2_TexReset', 'ofq2_tex_hole_remove', 'ofq2_tex_hole_for', 'OFQ2_TexFree',
                     'OFQ2_TexRoom', 'ofq2_tex_create', 'OFQ2_TexCreate', 'OFQ2_TexBindDomain',
                     'OFQ2_TexCreateIndexed', 'OFQ2_Shutdown']
    geometry_names = ['OFQ2_Supports', 'OFQ2_DrawGeometryFan', 'OFQ2_DrawClipIndexed',
                      'ofq2_fragment_emit', 'OFQ2_SetBlendAlpha', 'OFQ2_WideBatchBegin',
                      'OFQ2_WideBatchCommit', 'OFQ2_SetFragment2D', 'OFQ2_RestoreFragment', 'OFQ2_SetTint',
                      'OFQ2_DrawCommandList', 'OFQ2_WideListBegin', 'OFQ2_WideListCommit',
                      'OFQ2_WideVerticesBegin', 'OFQ2_WideVerticesCommit',
                      'OFQ2_BlendAlphaWords', 'OFQ2_BlendAlphaSent', 'OFQ2_TexPalette',
                      'ofq2_send_tri_state', 'OFQ2_SetTriState', 'OFQ2_ChangeTriState']
    for name, functions in [('texture', texture_names), ('geometry', geometry_names)]:
        (work / ('extracted_' + name + '_functions.inc')).write_text(
            '\n'.join(function(source, name) for name in functions))
    # The SDK's own 0x4A emitter, to compare the words.
    sdk = (ROOT / 'src/sdk/include/of_gpu.h').read_text()
    end = sdk.index('} of_gpu_tri_state_t;')
    (work / 'extracted_sdk_state_type.inc').write_text(sdk[sdk.rindex('typedef struct', 0, end):end] + '} of_gpu_tri_state_t;\n')
    emitter = re.search(r'static inline void of_gpu_set_tri_state\(const of_gpu_tri_state_t \*st\) \{\n.*?\n\}\n', sdk, re.S)
    (work / 'extracted_sdk_state.inc').write_text(emitter.group())
    exe = work / 'geometry-test'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O1', '-g',
        '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-fno-pie', '-no-pie',
        '-I' + str(work), '-I' + str(ROOT / 'src/sdk/include'),
        '-I' + str(ROOT / 'src/quake2/openfpga'),
        str(ROOT / 'tools/tests/quake2_geometry_test.c'), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, env=dict(os.environ,
        ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='halt_on_error=1'))
