#!/usr/bin/env python3
"""Native Windows/macOS/Linux smoke: source, KHEX, runtime, ABI, file header."""
from pathlib import Path
import platform
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
IS_WIN=sys.platform=='win32'
COMPILER=ROOT/'build'/('kaeya.exe' if IS_WIN else 'kaeya')

def call(*args):
    p=subprocess.run([str(COMPILER), *map(str,args)],capture_output=True,text=True)
    if p.returncode: raise RuntimeError(f'{args}: {p.returncode}: {p.stderr}\n{p.stdout}')
    return p

def obj_header(path):
    raw=Path(path).read_bytes()
    if sys.platform=='win32':
        if platform.machine().lower() in ('amd64','x86_64'):
            assert raw[:2] == bytes.fromhex('6486'),raw[:8].hex()
        else:
            assert raw[:2] == bytes.fromhex('64aa'),raw[:8].hex()
    elif sys.platform=='darwin':
        assert raw[:4] == bytes.fromhex('cffaedfe'),raw[:8].hex()
    else:
        assert raw[:4] == b'\x7fELF',raw[:8].hex()

def main():
    with tempfile.TemporaryDirectory(prefix='kaeya native smoke ') as temp:
        folder=Path(temp)
        source=folder/'native program.kya'
        source.write_text('''extern fn puts(s: str) -> i32
fn inc(x):
    return x + 1
let a = 4
puts("Hello from Kaeya native ABI")
print(inc(a))
let p: ptr = arena_new(64)
let q: ptr = arena_alloc(p,8)
store_i64(q,2026)
print(load_i64(q))
arena_drop(p)
''', encoding='utf-8')
        suffix='.exe' if IS_WIN else ''
        direct=folder/('direct'+suffix)
        replay=folder/('reassembled'+suffix)
        hexf=folder/'replay.khex'
        obj=folder/('native.obj' if IS_WIN else 'native.o')
        runtime=folder/('runtime.obj' if IS_WIN else 'runtime.o')
        call('build',source,'-o',direct,'--emit-hex',hexf,'--emit-obj',obj,'--emit-runtime-obj',runtime)
        obj_header(obj)
        obj_header(runtime)
        call('verifyhex',hexf)
        source.unlink()
        call('assemble',hexf,'-o',replay)
        stdout1=subprocess.check_output([str(direct)],text=True)
        stdout2=subprocess.check_output([str(replay)],text=True)
        assert stdout1==stdout2=='Hello from Kaeya native ABI\n5\n2026\n',(stdout1,stdout2)
        print(f'{platform.system()} {platform.machine()}: native link/run + ABI + KHEX + runtime objects PASS')

if __name__=='__main__': main()
