#!/usr/bin/env python3
"""NEXT2 Hardware Lab, HEVC: the host simulation (no PS4: suite 1's native mocks). Builds a scratch tree
(<out>/tests/hwlab-sim = the patched sources, beside links to the real hwdec-standalone and toolchain), runs suite 1's
own harness (test_suite.py) up to its first run, then checks the lab's plan instead of suite 1's matrix:
the H.264 smoke and the HEVC tests run (and pass with the mocks) on a console that is NOT a Pro, nothing of suite 1's
H.264 matrix runs, the report says the console is not a Pro. Host results say nothing about a real PS4.
usage: simulate.py <scratch dir>"""
import os, subprocess, sys
from pathlib import Path
repo = Path(__file__).resolve().parents[2]
out = Path(sys.argv[1]).resolve()
tests = out / 'tests'
tests.mkdir(parents=True, exist_ok=True)
for name, target in (('tests/hwdec-standalone', repo / 'tests/hwdec-standalone'), ('toolchain', repo / 'toolchain')):
    link = out / name
    if not link.exists():
        link.symlink_to(target)
sim = tests / 'hwlab-sim'
subprocess.run([sys.executable, '-I', str(repo / 'tests/hwlab-hevc/patch_suite.py'), str(repo / 'tests/hwdec-suite-1'), str(sim)],
               check=True, stdout=subprocess.DEVNULL)
harness = (sim / 'test_suite.py').read_text()
cut = harness.index(" assert any('seek_Reset' in r['test']")
lab = """ names=[r['test'] for r in report['results']]
 ran={r['test']:r['status'] for r in report['results']}
 print('HWLAB plan:', ', '.join(f"{t}={s}" for t,s in ran.items()))
 assert report['authentic_neo']==0, report['authentic_neo']
 hevc=[t for t in names if t.startswith('hevc_pixels_') or t.startswith('hevc_native_speed_')]
 assert hevc and all(ran[t]=='PASS' for t in hevc), [(t,ran[t]) for t in hevc]
 assert ran.get('native_pixels_known_movie24')=='PASS'
 assert not any(t.startswith(('pixels_avc','native_speed_avc','CPU_','SSE4_','seek_','movie_stability','native_known')) for t in names), names
 # the mocks have only the 1080p HEVC fixture (one query); the real build has 1080p and 2160p (two)
 assert sum(1 for t in names if t.startswith('HEVC_Main10_memory_query'))>=1
 assert 'HWLAB EXPERIMENT: HEVC on a base PS4' in log
 # NEXT4 §2: nothing exported or recovered before the first test
 assert 'HWLAB NEXT4: no history export' in log and 'HISTORY EXPORT BEGIN' not in log and 'RECOVERY BEGIN' not in log
 print('HWLAB SIMULATION PASS (host mocks only; no claim about a PS4)')
"""
(sim / 'test_suite.py').write_text(harness[:cut] + lab)
rc = subprocess.run([sys.executable, '-I', 'test_suite.py'], cwd=sim, env=dict(os.environ, LC_ALL='C')).returncode
sys.exit(rc)
