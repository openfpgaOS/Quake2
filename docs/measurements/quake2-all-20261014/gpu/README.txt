Current-core selective depth wait experiments — 2026-10-14

Rejected for promotion. Complete color/depth bytes are unchanged, but only
0.34–0.85% GPU service time is removed. Most barrier reduction becomes cache
response waiting. The selected core already uses1847/1848LABs and fails100MHz
setup by1.038ns; no new Quartus build or timing-gate exception was attempted.

summary.json records source identities, all four paired measurements, ordering
review, focused coverage, physical limits and the unchanged selected core/app.
replay-result.json and writepath-result.json retain original detailed receipts.
No production/sibling sources, deployed package or SD card were changed.

Self-contained logical replay (Python3,Verilator5.052,C++compiler,systempatch):
  python3 reproduce.py depth /tmp/q2-depth-repro
  python3 reproduce.py baseline /tmp/q2-baseline-repro
  python3 reproduce.py srw /tmp/q2-srw-repro
Each output must be new. The sourcearchive contains exact DUT/harness sources;
its pins are verified before compilation. Depth-only runs the extracted tracker
oracle as well as actual cache and complete quiet/contended writepath tests.
Use --focused-only to omit the full synthetic writepath test.

Optional actual-game four-frame replay:
  python3 reproduce.py depth /tmp/q2-depth-frames --vectors /path/to/vectors
The vector directory must contain frame_00020.vec,frame_00080.vec,
frame_00180.vec,frame_00300.vec matching reproduction.json. The locally frozen
current-app copies are /tmp/quake2-all-20261014/gpu/inputs. They include game
texture data and are deliberately not bundled. Fresh outputs are checked in
full, including320x240RGB565,320x240depth and12register bytes. Run unchanged
baseline under the same recipe to obtain the paired service-cycle measurement.

All replay counters are synthetic. Source includes a passive observer using
the actual depth-only predicate, avoiding the obsolete full-drain predicate
that would mislabel this experiment's wait categories. Exact complete-output
checks use direct byte comparison in originalruns and SHA256 on replay.
The reduced tracker remains disabled outside this private source experiment.
