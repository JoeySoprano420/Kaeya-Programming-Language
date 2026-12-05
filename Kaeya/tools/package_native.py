#!/usr/bin/env python3
"""Package the locally built compiler for the *host* OS; no cross-OS binaries claimed."""
import argparse
import platform
import shutil
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--compiler',type=Path,default=ROOT/'build'/('kaeya.exe' if sys.platform=='win32' else 'kaeya'))
    p.add_argument('--output',type=Path,default=ROOT/'dist')
    p.add_argument('--version',default='0.5.0')
    args=p.parse_args()
    if not args.compiler.is_file():p.error('native host compiler missing: build first')
    arch=platform.machine().lower().replace('amd64','x86_64').replace('arm64','aarch64')
    system=platform.system().lower()
    tag=f'Kaeya-{args.version}-{system}-{arch}'
    args.output.mkdir(parents=True,exist_ok=True)
    archive=args.output/(tag+'.zip')
    includes=['README.md','CHANGELOG.md','CMakeLists.txt','build.sh','build.ps1']
    subtrees=['src','runtime','docs','examples','tests','tools','bench','.github']
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for filename in includes:
            item=ROOT/filename
            if item.exists():z.write(item,f'Kaeya/{filename}')
        for tree in subtrees:
            for file in (ROOT/tree).rglob('*'):
                if file.is_file() and '__pycache__' not in file.parts and file.suffix!='.pyc':
                    if file.parts[-2:]==('bench','results') and file.name!='latest.json':continue
                    z.write(file,'Kaeya/'+str(file.relative_to(ROOT)))
        z.write(args.compiler,f'Kaeya/build/{args.compiler.name}')
    print(archive)
if __name__=='__main__': main()
