#!/usr/bin/env python3
"""Reproducible Kaeya vs C native loop benchmark; no dependencies beyond Python 3.

Results record all inputs, source and binary hashes, compiler identity, and per-run
wall-clock observations. These are process-level measurements, not CPU-cycle claims.
"""
import argparse
import csv
import datetime as dt
import hashlib
import json
import os
import platform
import random
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def native_binary(directory, stem):
    return directory / (stem + ('.exe' if sys.platform == 'win32' else ''))

def run(args, *, cwd=None, timeout=120):
    p = subprocess.run([str(x) for x in args], cwd=cwd, capture_output=True,
                       text=True, timeout=timeout, check=False)
    if p.returncode:
        raise RuntimeError(f'Command {args!r} failed with {p.returncode}:\n{p.stdout}\n{p.stderr}')
    return p.stdout.strip()

def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def samples_summary(samples):
    ordered = sorted(samples)
    return {
        'median_ms': round(statistics.median(samples), 5),
        'min_ms': round(min(samples), 5),
        'mean_ms': round(statistics.mean(samples), 5),
        'stdev_ms': round(statistics.stdev(samples), 5) if len(samples) > 1 else 0.0,
        'p95_ms': round(ordered[min(len(ordered)-1, int((len(ordered)-1)*.95+.5))], 5),
    }

def source_kya(n, dynamic):
    decl = 'fn' if dynamic else 'routine'
    arg = 'x' if dynamic else 'x: int'
    returns = '' if dynamic else ' -> int'
    return (f'{decl} step({arg}){returns}:\n'
            '    return (x * 1664525 + 1013904223) % 2147483647\n'
            'let state: int = 1\n'
            f'for i in range({n}):\n'
            '    state = step(state)\n'
            'print(state)\n')

def source_c(n):
    return ('#include <stdio.h>\n#include <stdint.h>\n'
            'static inline int64_t step(int64_t x) {\n'
            '    return (x * INT64_C(1664525) + INT64_C(1013904223)) % INT64_C(2147483647);\n'
            '}\n'
            'int main(void) {\n'
            '    int64_t state = 1;\n'
            f'    for (int64_t i=0; i < INT64_C({n}); ++i) state=step(state);\n'
            '    printf("%lld\\n", (long long)state);\n'
            '    return 0;\n}\n')

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--iterations', type=int, default=3_000_000)
    p.add_argument('--repeats', type=int, default=9)
    p.add_argument('--warmups', type=int, default=2)
    p.add_argument('--seed', type=int, default=926)
    p.add_argument('--opt', choices=['0','1','2','3'], default='3')
    p.add_argument('--cpu-native', action='store_true')
    p.add_argument('--clang', default='clang')
    p.add_argument('--compiler', type=Path, default=ROOT / 'build' / ('kaeya.exe' if sys.platform == 'win32' else 'kaeya'))
    p.add_argument('--output', type=Path, default=ROOT / 'bench' / 'results')
    args = p.parse_args()
    if not 1 <= args.iterations <= 20_000_000 or not 3 <= args.repeats <= 100 or not 0 <= args.warmups <= 20:
        p.error('iterations 1..20,000,000; repeats 3..100; warmups 0..20')
    if not args.compiler.is_file():
        run([ROOT / 'build.sh'])
    args.compiler = args.compiler.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='kaeya-bench-') as td:
        d = Path(td)
        programs = {}
        cflags = ['-O'+args.opt]
        if args.cpu_native: cflags += ['-march=native']
        c_src=d/'baseline.c'; c_src.write_text(source_c(args.iterations), encoding='utf-8')
        c_exe=native_binary(d, 'baseline');run([args.clang,*cflags,c_src,'-o',c_exe])
        programs['c_baseline']={'exe':c_exe,'source':c_src,'build':[args.clang,*cflags,str(c_src),'-o',str(c_exe)]}
        for name,dynamic,spec in [('kaeya_typed',False,True),('kaeya_specialized',True,True),('kaeya_generic',True,False)]:
            src=d/(name+'.kya');src.write_text(source_kya(args.iterations,dynamic),encoding='utf-8')
            exe=native_binary(d, name)
            command=[args.compiler,'build',src,'-o',exe,'--clang',args.clang,'--opt',args.opt]
            if args.cpu_native:command+=['--cpu','native']
            if not spec:command+=['--no-specialize']
            run(command)
            programs[name]={'exe':exe,'source':src,'build':list(map(str,command))}
        # Comparable outputs are a hard gate before any timings are trusted.
        expected=run([c_exe]);
        for name,item in programs.items():
            result=run([item['exe']]);
            if result != expected: raise RuntimeError(f'Correctness mismatch: {name}={result}, C={expected}')
            item['expected_stdout']=result
            item['sha256_source']=sha256(item['source'])
            item['sha256_executable']=sha256(item['exe'])
        observations={key:[] for key in programs}
        rng=random.Random(args.seed)
        # Distribute warmups and timed runs across randomized execution order.
        for round_id in range(args.warmups + args.repeats):
            order=list(programs);rng.shuffle(order)
            for name in order:
                start=time.perf_counter_ns()
                result=run([programs[name]['exe']])
                elapsed=(time.perf_counter_ns()-start)/1_000_000
                if result!=expected:raise RuntimeError(f'Unexpected run output: {name}')
                if round_id>=args.warmups:observations[name].append(elapsed)
        reference=statistics.median(observations['c_baseline'])
        results={name: {
            'samples_ms':[round(x,5) for x in observations[name]],
            **samples_summary(observations[name]),
            'speedup_vs_c':round(reference/statistics.median(observations[name]),5),
            **{k:v for k,v in program.items() if k not in ('exe','source')},
        } for name,program in programs.items()}
        payload={
            'schema':'kaeya-benchmark-v1','created_utc':dt.datetime.now(dt.timezone.utc).isoformat(),
            'host':{'system':platform.system(),'release':platform.release(),'machine':platform.machine(),
                    'processor':platform.processor(),'python':platform.python_version(),
                    'cpu_count':os.cpu_count(),'hostname':platform.node()},
            'toolchain':{'clang_version':run([args.clang,'--version']).splitlines()[0],
                         'kaeya_compiler_sha256':sha256(args.compiler)},
            'parameters':{'iterations':args.iterations,'warmups':args.warmups,'repeats':args.repeats,
                          'seed':args.seed,'opt':args.opt,'cpu_native':args.cpu_native},
            'expected_stdout':expected,
            'timing':'wall-clock subprocess elapsed ms; includes startup, not isolated CPU cycles',
            'results':results,
        }
        js=args.output/'latest.json';csvpath=args.output/'latest.csv'
        js.write_text(json.dumps(payload,indent=2)+'\n',encoding='utf-8')
        with csvpath.open('w',newline='') as stream:
            writer=csv.writer(stream)
            writer.writerow(['case','trial','elapsed_ms','iterations','source_sha256','binary_sha256'])
            for name,item in programs.items():
                for idx,value in enumerate(observations[name],1):
                    writer.writerow([name,idx,round(value,5),args.iterations,item['sha256_source'],item['sha256_executable']])
        print(f'Iterations: {args.iterations:,}; repeats={args.repeats}; warmups={args.warmups}; checked output={expected}')
        print(f'{"case":24} {"median ms":>12} {"vs C":>10}')
        for name,item in results.items(): print(f'{name:24} {item["median_ms"]:12.3f} {item["speedup_vs_c"]:9.2f}x')
        print(f'JSON: {js}\nCSV:  {csvpath}')

if __name__ == '__main__':
    main()
