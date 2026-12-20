#!/usr/bin/env python3
"""NEXT2 Hardware Lab, HEVC on a base PS4 (VHEV00001): makes the lab's sources from tests/hwdec-suite-1 (left
untouched: its fingerprint and console journals stay valid) by copying it and applying a few exact, checked edits:

  1. the job list (jobs.h, core build): the H.264 smoke test (the decoder path works in this process), then for each
     HEVC Main fixture (1080p, 1440p, 2160p; PC reference hashes in assets/manifest.json) a whole-picture correctness
     test and a decode-speed test, and the Main10 memory query at 1080p and 2160p. No H.264 matrix, no render tests.
  2. the "PS4 Pro only" gate for HEVC (runner.inc, twice) is lifted: on a base PS4 the HEVC tests run, as an
     experiment; the report records the model either way.
  3. the per-block (256 MiB) and total (512 MiB) direct-memory ceilings, which refuse a 4K HEVC decoder before it is
     tried, are raised to 760 MiB: the system's own allocation then says whether it fits (a clean error, logged).
  4. the campaign / log names carry "hwlab" (not "suite1") and the title VHEV00001.
  NEXT4: 5. no history export / recovery at start; 6. headless (ui_headless.c, no SDL/Piglet, no menu); 7. the
  system's app exit on every path; 8. small HEVC cases (360p, 720p) before 1080p / 1440p / 2160p.

Every edit must match exactly once, or the script stops (a changed suite-1 needs a reviewed patch)."""
import shutil, sys
from pathlib import Path

src, dst = Path(sys.argv[1]), Path(sys.argv[2])
if dst.exists():
    shutil.rmtree(dst)
shutil.copytree(src, dst, ignore=shutil.ignore_patterns('__pycache__'))

def edit(name, old, new):
    p = dst / name
    s = p.read_text()
    if s.count(old) != 1:
        sys.exit(f'patch_suite: {name}: expected exactly one match for {old[:60]!r}, found {s.count(old)}')
    p.write_text(s.replace(old, new))

# 1. the lab's job list (core build only; the GPU companion is not built)
edit('jobs.h', '''#else
 int smoke=add_job("native_pixels",0,JK_CORRECT,0,1,0,0,0);''', '''#else
 int smoke=add_job("native_pixels",0,JK_CORRECT,0,1,0,0,0);
 /* HWLAB: HEVC Main on this console, every fixture; then the 2160p Main10 query; then nothing of suite 1's matrix */
 /* NEXT4: a size from 720p up is tried only after the size below it decoded correctly (360p and 720p after the
    H.264 control): one crash does not lead into a bigger one */
 int below=smoke;
 for(unsigned i=1;i<ASSET_COUNT;i++){
  const SuiteAsset*a=&suite_assets[i];if(a->codec==1 || !a->count)continue;
  int c=add_job("hevc_pixels",i,JK_CORRECT,0,1,0,a->height>720?below:smoke,0);if(a->height>=720)below=c;
  add_job("hevc_native_speed",i,JK_SPEED,a->count*5,1,0,c,0);
 }
 int q4=asset_index("hevc_2160p24_main");if(q4>=0)add_job("HEVC_Main10_memory_query_no_decode",(unsigned)q4,JK_QUERY,0,1,0,-1,0);
 if(0){''')
# the rest of suite 1's core matrix stays in the file but never runs (closed before the shared tail)
edit('jobs.h', '''sports_stability_7200",(unsigned)sports,JK_SPEED,7200,1,0,smoke,0);
#endif''', '''sports_stability_7200",(unsigned)sports,JK_SPEED,7200,1,0,smoke,0);
 }  /* HWLAB: end of the skipped suite 1 matrix */
#endif''')
edit('jobs.h', ''' int hi=asset_index("hevc_1080p24_main");if(hi>=0)add_job("HEVC_Main10_memory_query_no_decode",(unsigned)hi,JK_QUERY,0,1,1,-1,0);''',
     ''' int hi=asset_index("hevc_1080p24_main");if(hi>=0)add_job("HEVC_Main10_memory_query_no_decode",(unsigned)hi,JK_QUERY,0,1,0,-1,0);''')
# 2. the Pro gate
edit('runner.inc', '(a->codec!=1 && suite_is_pro!=1)', '(0 /* HWLAB: HEVC also on a base PS4 */)')
edit('runner.inc', 'if(active_asset->codec!=1 && is_pro!=1)skip=JR_NO_PRO;',
     'if(active_asset->codec!=1 && is_pro!=1)diag_log("HWLAB EXPERIMENT: HEVC on a base PS4 (authentic_Neo=0)");')
# 3. the memory ceilings
edit('runtime.inc', 'enum { MAX_BLOCK = 256 * 1024 * 1024,', 'enum { MAX_BLOCK = 760 * 1024 * 1024,')
edit('main.c', '''    diag_log("DIRECT MEMORY BUDGET conservative_bytes=%llu ceiling=536870912",(unsigned long long)total);
    if(total>512u*1024*1024){rc=-240;goto cleanup;}''', '''    diag_log("DIRECT MEMORY BUDGET conservative_bytes=%llu ceiling=796917760",(unsigned long long)total);
    if(total>760ull*1024*1024){rc=-240;goto cleanup;}''')
# 4. names
edit('runner.inc', 'snprintf(campaign,sizeof(campaign),"suite1-%s-%.16s",HWDIAG_TITLE_ID,hex);',
     'snprintf(campaign,sizeof(campaign),"hwlab-%s-%.16s",HWDIAG_TITLE_ID,hex);')
# ---------------------------------------------------------------------------------------------------- NEXT4 §2
# NEXT3 console (docs/v7-next4/NEXT3-CONSOLE-RESULTS.md §4): the lab exported 74 earlier HWDG logs (73 MB, 203 s) and
# made 4 byte-identical "recovered-by" copies before its first test, then suite 1's ui.c could not open its shader files
# (not packaged), and main() left with _Exit(98) (CE-34878-0) before any decoder call.
# 5. no history export and no recovery at start (the lab's own log only; HWDIAG_EXPORT_AT_START=0 in CMakeLists.txt)
edit('runtime.inc', '    recover_stream2_history();\n    return diag_flush();',
     '    (void)recover_stream2_history;  /* HWLAB NEXT4: kept in the source, never called */\n'
     '    diag_log("HWLAB NEXT4: no history export, no recovery at start (earlier logs stay on the console: FTP)");\n'
     '    return diag_flush();')
edit('runtime.inc', '#ifndef HWDIAG_EXPORT_AT_START\n#define HWDIAG_EXPORT_AT_START 1\n',
     '#ifndef HWDIAG_EXPORT_AT_START\n#define HWDIAG_EXPORT_AT_START 0  /* HWLAB NEXT4 */\n')
# 6. headless (ui_headless.c is built instead of ui.c): no 15 s menu either
edit('runner.inc', 'uint64_t menu_until=sceKernelGetProcessTime()+15000000;',
     'uint64_t menu_until=0; /* HWLAB NEXT4: headless, nothing to choose; starts at once */')
# 7. every end of the process asks the system to close the app (sceSystemServiceLoadExec("exit")): a bare _Exit()
#    is what the system reports as CE-34878-0
LEAVE = (
    '/* HWLAB NEXT4: the system\'s own app exit on every path; _Exit only if it returns */\n'
    'static void lab_leave(int code){\n'
    ' int h=module_by_name("libSceSystemService");int(*exit_app)(const char*,const char**);\n'
    ' if(h>=0 && !symbol(h,"sceSystemServiceLoadExec",&exit_app)){\n'
    '  if(log_ok){diag_log("HWLAB EXIT code=%d: sceSystemServiceLoadExec(exit)",code);diag_flush();}\n'
    '  int rc=exit_app("exit",NULL);\n'
    '  if(log_ok){diag_log("EXIT RETURNED rc=%d; standard process exit fallback",rc);diag_flush();}\n'
    ' }\n'
    ' _Exit(code);\n'
    '}\n')
edit('runner.inc', 'int main(void){\n if(!start_log())_Exit(98);', LEAVE + 'int main(void){\n if(!start_log())lab_leave(98);')
edit('runner.inc', ' if(!log_ok || rc)_Exit(98);\n',
     ' if(!log_ok || rc){if(log_ok){diag_log("HWLAB: the lab stopped early (rc=%d); results so far are in the journal",rc);'
     'diag_flush();}lab_leave(98);}\n')
# 8. the small cases first: HEVC Main 360p and 720p (tests/hwlab-hevc/assets/small_assets.json, made by
#    make_small_hevc.py exactly like suite 1's HEVC fixtures) go before 1080p in the lab's asset table; the job loop
#    takes the assets in table order, so: H.264 control (movie24, the console-proven film), 360p, 720p, 1080p, 1440p,
#    2160p; every HEVC speed test depends on its own whole-picture test, every whole-picture test on the H.264 control
import json
small = json.loads((Path(__file__).resolve().parent / 'assets/small_assets.json').read_text())
arrays, entries = [], []
for c in small['cases']:
    a = c['asset']
    arr = 'packets_' + a['id']
    rows = ['{' + ','.join(str(p[n]) for n in ['offset', 'size', 'pts', 'dts', 'display', 'idr']) + ',{'
            + ','.join(map(str, bytes.fromhex(p['sha']))) + '}}' for p in c['packets']]
    arrays.append('static const CasePacket ' + arr + '[] = {\n' + ',\n'.join(rows) + '\n};\n')
    fields = [json.dumps(a[n]) for n in ['id', 'filename', 'sha256', 'content']] + [str(a[n]) for n in
              ['width', 'height', 'coded_width', 'coded_height', 'fps', 'profile', 'level', 'refs', 'bit_depth',
               'interlaced', 'codec', 'count', 'bytes', 'duration']] + [arr]
    entries.append('{' + ','.join(fields) + '},\n')
edit('suite_assets.h', 'static const SuiteAsset suite_assets[]={\n',
     '/* HWLAB NEXT4: the small HEVC cases */\n' + ''.join(arrays) + 'static const SuiteAsset suite_assets[]={\n')
edit('suite_assets.h', '\n{"hevc_1080p24_main",', '\n' + ''.join(entries) + '{"hevc_1080p24_main",')
# ---------------------------------------------------------------------------------------------------- NATIVE cycle
# VHEV00002 (HWLAB_SHEVC=1): NEXT4's VHEV00001 decoded H.264, queried HEVC memory at 360p, then died inside
# CreateDecoder. Videodec2 had brought its AVC stream layer (libSceVdecSavc2) but nothing for HEVC; the lab's
# "optional dependency" asked for libSceVdecSdec, which does not exist (ENOENT). HEVC's counterpart of Savc2 is
# libSceVdecShevc (exports sceSdecCreateSwHevc / QueryMemorySwHevc). So:
#   9. before the first HEVC decoder: libSceVdecShevc loaded from the sandbox (logged), and Videodec2's HEVC entry
#      points (sceVideodec2QueryHevcDecoderMemoryInfo / CreateHevcDecoder, same signatures) used when present
#  10. package category gd (4608 MiB of direct memory, NEXT4 profile D): the 512 MiB budget ceiling becomes 2 GiB
import os
if os.environ.get('HWLAB_SHEVC') == '1':
    edit('main.c', (Path(__file__).resolve().parent / 'shevc_old.c').read_text(),
         (Path(__file__).resolve().parent / 'shevc_new.c').read_text())
    edit('main.c', '    diag_log("DIRECT MEMORY BUDGET conservative_bytes=%llu ceiling=796917760",(unsigned long long)total);\n'
                   '    if(total>760ull*1024*1024){rc=-240;goto cleanup;}',
         '    diag_log("DIRECT MEMORY BUDGET conservative_bytes=%llu ceiling=2147483648 (gd)",(unsigned long long)total);\n'
         '    if(total>2048ull*1024*1024){rc=-240;goto cleanup;}')
print('patch_suite: lab sources in', dst)
