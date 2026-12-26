#!/usr/bin/env python3
# mksu.py BUILD_DIR OUT_DIR: recompile the project's own sources (and FatFS,
# iniparser, the SD driver - everything but the pico-sdk) with -fstack-usage,
# from BUILD_DIR/compile_commands.json (cmake -DCMAKE_EXPORT_COMPILE_COMMANDS=ON),
# for stack_depth.py --su OUT_DIR. The build itself is not touched.
import json,sys,subprocess,os,shlex,concurrent.futures
bd,out=sys.argv[1],os.path.abspath(sys.argv[2]); os.makedirs(out,exist_ok=True)
cc=json.load(open(os.path.join(bd,'compile_commands.json')))
seen=set(); jobs=[]
for e in cc:
    f=e['file']
    if '/pico-sdk/' in f or f in seen: continue
    if 'mzpico_format' in e.get('output','') or 'mzpico_format' in e['command']: continue
    seen.add(f)
    a=shlex.split(e['command'])
    o=os.path.join(out,os.path.basename(f)+'.o')
    i=a.index('-o'); a[i+1]=o
    a=[x for x in a if not x.startswith('-MF') and x not in('-MD','-MT')]
    # drop the argument following -MT/-MF
    b=[];skip=False
    for x in shlex.split(e['command']):
        if skip: skip=False; continue
        if x in('-MT','-MF'): skip=True; continue
        if x=='-MD': continue
        b.append(x)
    i=b.index('-o'); b[i+1]=o
    b.append('-fstack-usage')
    jobs.append((b,e['directory']))
def run(j):
    r=subprocess.run(j[0],cwd=j[1],capture_output=True,text=True)
    return r.returncode, r.stderr[-300:]
with concurrent.futures.ThreadPoolExecutor(8) as ex:
    res=list(ex.map(run,jobs))
failed=[r for r in res if r[0]]
print(len(jobs),'compiled,',len(failed),'failed')
for r in failed[:3]: print(r[1].strip())
sys.exit(1 if failed or not jobs else 0)
