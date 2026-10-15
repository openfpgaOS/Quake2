#!/usr/bin/env python3
"""Regenerate compact runtime attribution from pinned, parity-checked receipts."""
from pathlib import Path
import collections, csv, hashlib, json, re

ROOT = Path(__file__).resolve().parent
OLD = Path('/tmp/quake2-gpu-20261011/rtl-tests')
CPU = Path('/tmp/quake2-gpu-20261011/bench/runs/world-leaf-v6/main/full')
sha = lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
cpu = {int(r['frame']): r for r in csv.DictReader((CPU/'frames.csv').open())}
capture = {int(r['frame']): r for r in csv.DictReader((OLD/'captures/final-v6/out/frames.csv').open())}
runtime = json.loads((ROOT/'runtime-results.json').read_text())
totals = collections.Counter()
raw_totals = collections.Counter()
barriers = collections.Counter()
rows = []
for row in runtime['frames']:
    frame = row['frame']
    rt = row['runtime']
    cr = row['critical']
    main, frag, drv = cr['MAIN'], cr['FRAG'], cr['DRV']
    assert sum(main.values()) == rt['cycles']
    assert rt['cache_misses'] == sum(rt[k] for k in ['dirty_replacements','clean_replacements','empty_allocations'])
    assert row['output_and_existing_counters_exact']
    for k in ['hash_cmd', 'gpu_cmd_words', 'insns']:
        assert cpu[frame][k] == capture[frame][k]
    categories = dict(
        depth=sum(frag[str(k)] for k in [1,2,4,5,6]),
        triangle_setup=main['15'],
        required_clears=main['8'],
        blend_detours=frag['3'],
        exposed_perspective=cr['DRAIN']['11'],
        empty_sink_pending_texture_without_perspective_stall=rt['texture_empty_sink_no_pss'])
    categories['other'] = rt['cycles'] - sum(categories.values())
    assert categories['other'] >= 0
    totals.update(categories)
    raw_totals.update(rt)
    barriers.update(row['tables']['BARRIER'])
    rows.append(dict(frame=frame, cpu_modeled_cycles=int(cpu[frame]['est_cycles']),
        gpu_replay_cycles=rt['cycles'], cpu_to_gpu_ratio=int(cpu[frame]['est_cycles'])/rt['cycles'],
        same_frame_commands_and_instructions=True, categories=categories,
        percent={k: 100*v/rt['cycles'] for k,v in categories.items()},
        depth_detail=dict(read_response=frag['1'], queued_write_barrier=frag['4'],
                          evaluation=frag['2'], other=frag['5']+frag['6']),
        setup_detail=dict(serial_area_reciprocal=drv['6'], all=main['15']),
        no_depth_blend_cycles=sum(row['tables']['NODEPTH_BLEND'].values()),
        cache_lookup_hit_rate=rt['cache_hits']/(rt['cache_hits']+rt['cache_misses']),
        dirty_replacements_fraction=rt['dirty_replacements']/rt['cache_misses']))
evidence = [CPU/'frames.csv', CPU/'summary.json', OLD/'captures/final-v6/out/frames.csv',
    OLD/'captures/final-v6/captured.json', OLD/'captures/final-v6/commands.bin',
    OLD/'timing-replay/command.json', OLD/'timing-replay/obj/Vtb_gpu__ALL.a',
    OLD/'timing-replay/frozen/tb_gpu.v', OLD/'timing-replay/frozen/common/gpu_core.v',
    OLD/'timing-replay/frozen/common/gpu_color_depth_cache.sv',
    OLD/'timing-replay/frozen/common/gpu_geometry_worker.v',
    ROOT/'runtime-results.json', ROOT/'frame-scope-results.json']
report = dict(
    app_sha256='53b6d47a4afe7fc4dcb550e5f1fcfb8b9f4b6a30a81189d96eeacf4baddac50e',
    worker_sha256='f37519018db8ebd65b5fcd78fa43ea87037d9150288022b953c2fde213fd52aa',
    gpu_cycle_scope='Selected phase10 rasterizer/cache plus independent worker; maximal-rate ring producer; resident textures; no CPU/audio/scanout memory traffic.',
    validation='Only final next-frame color clear removed; remaining commands exactly match independent frame-tagged trace. Current color/depth remain exact. Passive C++ instrumentation reuses original compiled RTL archive; all output bytes and existing counters exact.',
    frames=rows, aggregate_categories=dict(totals),
    aggregate_percent={k:100*v/raw_totals['cycles'] for k,v in totals.items()},
    counters=dict(raw_totals), exclusive_depth_barrier_causes=dict(barriers),
    cache_lookup_hit_rate=raw_totals['cache_hits']/(raw_totals['cache_hits']+raw_totals['cache_misses']),
    dirty_replacement_fraction=raw_totals['dirty_replacements']/raw_totals['cache_misses'],
    evidence=[dict(path=str(p),sha256=sha(p)) for p in evidence],
    limitations=[
        'Four sampled demo frames, not all levels or gameplay.',
        'CPU eager model and standalone GPU model are separate, with different cache/memory approximations; cycle counts cannot simply be summed or overlapped to predict FPS.',
        'Actual CPU/audio/scanout contention, CPU-paced ring gaps, texture upload service, CPU HUD blits and timing violations are not modeled here.',
        'Cold standalone replay cache state differs from continuous hardware execution.',
        'Categories describe observed occupancy, not speedups achievable by removing a block.',
        'Raw texture, cache, worker and bus counters overlap; only the reported category partition may be summed.',
        'Cache hit/miss counts are line-lookup decisions, not pixels. Writebacks are chunks, not unique lines.'])
(ROOT/'report.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps({k:report[k] for k in ['aggregate_percent','cache_lookup_hit_rate','dirty_replacement_fraction','exclusive_depth_barrier_causes']},indent=2))
