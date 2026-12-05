#!/usr/bin/env python3
"""Integration tests — executes native binaries, not merely parser checks."""
from pathlib import Path
import os
import platform
import subprocess
import sys
import tempfile
import unittest
from functools import lru_cache

ROOT = Path(__file__).resolve().parents[1]
COMPILER = Path(os.environ['KAEYA_COMPILER']) if os.environ.get('KAEYA_COMPILER') else ROOT / 'build' / ('kaeya.exe' if sys.platform == 'win32' else 'kaeya')


def native_name(name):
    return name + ('.exe' if sys.platform == 'win32' else '')

@lru_cache(maxsize=1)
def unit_cpp_standard():
    for flag in ('-std=c++26','-std=c++2c','-std=c++2d'):
        probe=subprocess.run(['clang++',flag,'-x','c++','-fsyntax-only','-'],
                             input='int main(){return 0;}',text=True,capture_output=True)
        if probe.returncode==0:return flag
    return '-std=c++23'


def invoke(*args, ok=True):
    p = subprocess.run([str(COMPILER), *map(str, args)], text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if ok and p.returncode != 0:
        raise AssertionError(f'Kaeya returned {p.returncode}:\n{p.stdout}\n{p.stderr}')
    return p


class KaeyaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not COMPILER.is_file():
            if sys.platform == 'win32':
                subprocess.run(['powershell','-ExecutionPolicy','Bypass','-File',str(ROOT / 'build.ps1')],check=True)
            else:
                subprocess.run([str(ROOT / 'build.sh')], check=True)

    def native(self, source, expected, extra=()):
        with tempfile.TemporaryDirectory() as temp:
            d = Path(temp)
            src = d / 'program.kya'
            exe = d / native_name('run')
            src.write_text(source, encoding='utf-8')
            invoke('build', src, '-o', exe, *extra)
            actual = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(actual.returncode, 0, actual.stderr)
            self.assertEqual(actual.stdout.strip(), expected.strip())

    def test_hello(self):
        self.native('routine sq(x: int) -> int:\n    return x * x\nprint(sq(12))\n', '144')

    def test_hot_loop(self):
        self.native('let sum = 0\nfor i in range(100):\n    sum = sum + i * i\nprint(sum)\n', '328350')

    def test_dynamic_alias(self):
        self.native('let a = 11\nalias b = a\nb = b + 4\nprint(a)\na = "hello"\nprint(b)\n', '15\nhello')

    def test_function_dynamic_parameters(self):
        self.native('fn inc(x):\n    return x + 1\nprint(inc(5))\nprint(inc(1.5))\n', '6\n2.5')

    def test_ranges_break_continue(self):
        self.native('let sum=0\nfor i in range(8,0,-1):\n    if i==4:\n        continue\n    if i==1:\n        break\n    sum=sum+i\nprint(sum)\n', '31')

    def test_and_or(self):
        self.native('print(false or (true and false))\nprint(true and true)\n', 'false\ntrue')

    def test_raw_memory_and_swaps(self):
        self.native('let p: ptr = alloc(8)\nstore_i64(p, 1000)\nprint(load_i64(p))\nfree(p)\nlet a = 7\nlet b = 9\nswap(a,b)\nprint(a)\n', '1000\n9')

    def test_vacuum(self):
        self.native('let live="A"+"B"\nlet gone="C"+"D"\ngone="other"\nprint(vacuum())\nprint(live)\n', '3\nAB')

    def test_c_abi(self):
        self.native('extern fn puts(msg: str) -> i32\nputs("C native")\n','C native')

    def test_exponent(self):
        self.native('print(2 ** 10)\nprint(2.5 ** 2.0)\n','1024\n6.25')

    def test_errors(self):
        with tempfile.TemporaryDirectory() as temp:
            src=Path(temp)/'bad.kya'
            src.write_text('let a = 1; print(a)\n', encoding='utf-8')
            p=invoke('check',src,ok=False)
            self.assertNotEqual(p.returncode,0)
            self.assertIn('unexpected character',p.stderr)

    def test_ir_exports(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp)
            ast=d/'nodes.dot';hexd=d/'ir.khex';ll=d/'ir.ll';obj=d/'obj.o'
            src=ROOT/'examples'/'hello.kya'
            invoke('build',src,'--emit-ast',ast,'--emit-hex',hexd,'--emit-llvm',ll,
                   '--emit-obj',obj,'--object-only')
            self.assertIn('digraph KA_Lattice',ast.read_text())
            self.assertIn('KHEX 3',hexd.read_text())
            self.assertIn('OP 0x',hexd.read_text())
            self.assertIn('define i32 @main()',ll.read_text())
            self.assertGreater(obj.stat().st_size,100)

    def test_typed_ssa_phi_and_optimized_result(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=d/'phi.kya'
            hx=d/'program.khex';llvm=d/'program.ll';exe=d/native_name('program')
            src.write_text('print(true and (1 < 2))\nprint(10 + 20 * 3)\n',encoding='utf-8')
            invoke('build',src,'-o',exe,'--emit-hex',hx,'--emit-llvm',llvm)
            dumped=hx.read_text()
            self.assertIn('KHEX 3',dumped)
            self.assertIn('\"phi\"',dumped)  # Typed phi from short circuit
            self.assertIn('BLOCK \"logic.end.',dumped)
            self.assertNotIn('\"mul\" \"',dumped)  # KA-HX folds constants
            self.assertEqual(subprocess.check_output([str(exe)],text=True).strip(),'true\n70')
            plain=d/native_name('plain')
            invoke('build',src,'-o',plain,'--no-hx-opt')
            self.assertEqual(subprocess.check_output([str(plain)],text=True),
                             subprocess.check_output([str(exe)],text=True))

    def test_specialized_and_generic_are_equivalent(self):
        source=('fn transform(x):\n'
                '    return x * 3 + 5\n'
                'print(transform(7))\n'
                'print(transform(2.5))\n')
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=d/'specialize.kya';src.write_text(source)
            hx=d/'specialized.khex';native=d/native_name('native');generic=d/native_name('generic')
            invoke('build',src,'-o',native,'--emit-hex',hx)
            invoke('build',src,'-o',generic,'--no-specialize')
            self.assertIn('kya_transform__kyspec_i64',hx.read_text())
            self.assertIn('kya_transform__kyspec_f64',hx.read_text())
            self.assertEqual(subprocess.check_output([str(native)],text=True),
                             subprocess.check_output([str(generic)],text=True))

    def test_arena_reset_and_allocation(self):
        self.native('let a: ptr = arena_new(16)\n'
                    'let p: ptr = arena_alloc(a,8)\nstore_i64(p,42)\n'
                    'let q: ptr = arena_alloc(a,8)\nstore_i64(q,9)\n'
                    'print(arena_used(a))\nprint(load_i64(p))\nprint(load_i64(q))\n'
                    'arena_reset(a)\nprint(arena_used(a))\n'
                    'let r: ptr = arena_alloc(a,8)\nstore_i64(r,77)\n'
                    'print(load_i64(r))\narena_drop(a)\n',
                    '16\n42\n9\n0\n77')

    def test_temporary_strings_are_rooted_during_nested_vacuum(self):
        self.native('fn create() -> str:\n    return "A" + "B"\n'
                    'fn sweep() -> str:\n    print(vacuum())\n    return "AB"\n'
                    'print(create() == sweep())\n', '0\ntrue')

    def test_heap_accounting_and_vacuum(self):
        self.native('let live="A"+"B"\nlet gone="C"+"D"\n'
                    'gone="x"\nprint(gc_objects())\nprint(gc_bytes())\n'
                    'print(vacuum())\nprint(gc_objects())\nprint(gc_bytes())\n',
                    '2\n6\n3\n1\n3')

    def test_independent_hx_verifier_unit(self):
        with tempfile.TemporaryDirectory() as temp:
            exe=Path(temp)/native_name('hx_unit')
            subprocess.run(['clang++',unit_cpp_standard(),'-O2',
                            str(ROOT/'tests'/'hx_unit.cpp'),'-o',str(exe)],
                           check=True,capture_output=True,text=True)
            output=subprocess.check_output([str(exe)],text=True)
            self.assertIn('7 checks passed',output)

    def test_benchmark_harness_smoke(self):
        harness=ROOT/'bench'/'run_benchmarks.py'
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)
            subprocess.run([sys.executable,str(harness),'--iterations','5000',
                            '--repeats','3','--warmups','0','--compiler',str(COMPILER),'--output',str(path)],
                           check=True,capture_output=True,text=True)
            import json
            report=json.loads((path/'latest.json').read_text())
            self.assertEqual(report['parameters']['iterations'],5000)
            self.assertEqual(len(report['results']),4)
            self.assertEqual(len(report['results']['kaeya_specialized']['samples_ms']),3)
            self.assertTrue((path/'latest.csv').is_file())

    def test_neutral_builder_is_standalone_and_roundtrips(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);unit=d/native_name('neutral_unit');hexf=d/'builder.khex';exe=d/native_name('builder')
            subprocess.run(['clang++',unit_cpp_standard(),'-O2',str(ROOT/'tests'/'neutral_unit.cpp'),'-o',str(unit)],
                           check=True,capture_output=True,text=True)
            actual=subprocess.check_output([str(unit),str(hexf)],text=True)
            self.assertIn('8 checks passed',actual)
            invoke('verifyhex',hexf)
            invoke('assemble',hexf,'-o',exe)
            self.assertEqual(subprocess.run([str(exe)]).returncode,5)

    def test_standalone_khex_assembler_phi_and_strings(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp)
            src=d/'original.kya';src.write_text('print("A\\nB")\nprint(true and (1 < 2))\n')
            hexf=d/'original.khex';original=d/native_name('original');assembled=d/native_name('assembled')
            invoke('build',src,'-o',original,'--emit-hex',hexf)
            self.assertIn('"phi"',hexf.read_text())
            invoke('verifyhex',hexf)
            invoke('assemble',hexf,'-o',assembled)
            self.assertEqual(subprocess.check_output([str(original)]),subprocess.check_output([str(assembled)]))
            self.assertIn('GLOBAL ',hexf.read_text())

    def test_khex_rejects_bad_opcode_and_undefined_ssa(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=ROOT/'examples'/'hello.kya';hexf=d/'valid.khex'
            invoke('build',src,'--emit-hex',hexf,'--object-only','-o',d/'foo')
            good=hexf.read_text()
            self.assertIn('OP 0x',good)
            corrupted=good.replace('OP 0x', 'OP 0xFF', 1)
            hexf.write_text(corrupted)
            p=invoke('verifyhex',hexf,ok=False)
            self.assertNotEqual(p.returncode,0)
            self.assertIn('opcode mismatch',p.stderr)

    def test_runtime_guards_hit_and_miss_and_replay(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=ROOT/'examples'/'speculative_guards.kya'
            guarded=d/native_name('guarded');baseline=d/native_name('baseline');assembled=d/native_name('assembled');hexf=d/'guards.khex'
            invoke('build',src,'-o',guarded,'--emit-hex',hexf)
            invoke('build',src,'-o',baseline,'--no-specialize')
            invoke('assemble',hexf,'-o',assembled)
            fast=subprocess.check_output([str(guarded)],text=True).strip().splitlines()
            slow=subprocess.check_output([str(baseline)],text=True).strip().splitlines()
            self.assertEqual(fast[:3],slow[:3])
            self.assertEqual(fast[:3],['6','3.5','2'])
            self.assertGreater(int(fast[3]),0)
            self.assertGreater(int(fast[4]),0)
            self.assertEqual(slow[3:],['0','0'])
            self.assertEqual(fast,subprocess.check_output([str(assembled)],text=True).strip().splitlines())
            self.assertIn('"extract"',hexf.read_text())
            self.assertIn('"phi"',hexf.read_text())

    def test_guarded_integer_overflow_falls_back_to_defined_wrap(self):
        source=('fn inc(x):\n    return x + 1\n'
                'let value = 9223372036854775807\nvalue = "text"\n'
                'value = 9223372036854775807\nprint(inc(value))\n')
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=d/'overflow.kya';src.write_text(source)
            self.native(source,'-9223372036854775808')
            exe=d/native_name('no_spec');invoke('build',src,'-o',exe,'--no-specialize')
            self.assertEqual(subprocess.check_output([str(exe)],text=True).strip(),'-9223372036854775808')

    def test_riscv_object_from_standalone_hex(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);hexf=d/'program.khex';obj=d/'program.o'
            invoke('build',ROOT/'examples'/'hello.kya','--emit-hex',hexf,'--object-only','-o',d/'pre')
            invoke('assemble',hexf,'--target','riscv64-linux-gnu','--emit-obj',obj,'--object-only')
            self.assertGreater(obj.stat().st_size,100)

    def test_aarch64_object(self):
        if sys.platform != 'linux':
            self.skipTest('Linux host test only')
        with tempfile.TemporaryDirectory() as temp:
            obj=Path(temp)/'aarch64.o'
            invoke('build',ROOT/'examples'/'hello.kya','--target','aarch64-linux-gnu',
                   '--object-only','--emit-obj',obj)
            self.assertGreater(obj.stat().st_size,100)


    def test_direct_lowering_has_no_legacy_frontend_adapter(self):
        # Prevent an accidental reintroduction of LLVM-text parsing between
        # .kya AST emission and KA-HX, even if output tests still pass.
        frontend=(ROOT/'src'/'main.cpp').read_text(encoding='utf-8')
        self.assertNotIn('ka_legacy_adapter.hpp', frontend)
        self.assertNotIn('from_legacy_llvm', frontend)
        self.assertNotIn('hx::Inst', frontend)
        self.assertIn('neutral::Module neutralModule=emitter.module(program)', frontend)
        self.assertIn('neutral::optimize(neutralModule)', frontend)

    def test_direct_neutral_intrinsics_and_source_free_roundtrip(self):
        source=('let condition = true\n'
                'assume(condition)\n'
                'print(expect(condition, true))\n'
                'print(2.0 ** 3.0)\n')
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=d/'intrinsics.kya';src.write_text(source)
            hx=d/'intrinsics.khex';llvm=d/'intrinsics.ll'
            native=d/native_name('native');reassembled=d/native_name('reassembled')
            invoke('build',src,'-o',native,'--emit-hex',hx,'--emit-llvm',llvm)
            data=hx.read_text()
            for operation in ['"assume"','"expect"','"pow"']:
                self.assertIn(operation,data)
            self.assertNotIn('llvm.',data)
            self.assertIn('@llvm.expect.i1',llvm.read_text())
            self.assertIn('@llvm.pow.f64',llvm.read_text())
            invoke('verifyhex',hx)
            src.unlink()  # The assembler must not require the original Kaeya source.
            invoke('assemble',hx,'-o',reassembled)
            self.assertEqual(subprocess.check_output([str(native)],text=True),'true\n8\n')
            self.assertEqual(subprocess.check_output([str(native)]),subprocess.check_output([str(reassembled)]))

    def test_direct_neutral_control_flow_and_call_roundtrip(self):
        source=('fn twice(x: int) -> int:\n'
                '    return x * 2\n'
                'let sum = 0\n'
                'for i in range(5):\n'
                '    if i < 3 and true:\n'
                '        sum = sum + twice(i)\n'
                'print("sum")\nprint(sum)\n')
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=d/'flow.kya';src.write_text(source)
            hx=d/'flow.khex';original=d/native_name('original');rebuilt=d/native_name('rebuilt')
            invoke('build',src,'-o',original,'--emit-hex',hx)
            data=hx.read_text()
            self.assertIn('"phi"',data)
            self.assertIn('"call"',data)
            self.assertIn('"global.addr"',data)
            self.assertIn('"br"',data)
            self.assertNotIn('getelementptr',data)
            invoke('assemble',hx,'-o',rebuilt)
            expected='sum\n6\n'
            self.assertEqual(subprocess.check_output([str(original)],text=True),expected)
            self.assertEqual(subprocess.check_output([str(rebuilt)],text=True),expected)
            noopt=d/native_name('noopt');invoke('build',src,'-o',noopt,'--no-hx-opt')
            self.assertEqual(subprocess.check_output([str(noopt)],text=True),expected)

    def test_direct_neutral_main_exit_code(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);source=d/'main.kya';source.write_text('fn main() -> i32:\n    return 7\n')
            hx=d/'entry.khex';exe=d/native_name('entry');rebuilt=d/native_name('rebuilt')
            invoke('build',source,'-o',exe,'--emit-hex',hx)
            invoke('assemble',hx,'-o',rebuilt)
            self.assertEqual(subprocess.run([str(exe)]).returncode,7)
            self.assertEqual(subprocess.run([str(rebuilt)]).returncode,7)


    def test_target_catalog_and_coff_macho_headers(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=ROOT/'examples'/'hello.kya'
            listing=invoke('targets').stdout
            self.assertIn('windows-x64',listing)
            self.assertIn('macos-arm64',listing)
            for target,magic in [
                ('windows-x64',bytes.fromhex('6486')),
                ('windows-arm64',bytes.fromhex('64aa')),
                ('macos-x64',bytes.fromhex('cffaedfe')),
                ('macos-arm64',bytes.fromhex('cffaedfe')),
            ]:
                path=d/(target+'.obj')
                invoke('build',src,'--target',target,'--object-only','--emit-obj',path)
                contents=path.read_bytes()
                self.assertGreater(len(contents),100)
                self.assertTrue(contents.startswith(magic), (target,contents[:8].hex()))

    def test_windows_object_default_suffix_and_cross_link_message(self):
        with tempfile.TemporaryDirectory() as temp:
            d=Path(temp);src=d/'suffix.kya';src.write_text('print(42)\n')
            # Check that the object-only path uses the correct target suffix.
            p=invoke('build',src,'--target','windows-x64','--object-only')
            self.assertIn('.obj',p.stdout)
            if sys.platform != 'win32':
                p=invoke('build',src,'--target','windows-x64','-o',d/'win.exe',ok=False)
                self.assertNotEqual(p.returncode,0)
                self.assertIn('Windows cross-linking requires',p.stderr)
            if sys.platform != 'darwin':
                p=invoke('build',src,'--target','macos-arm64','-o',d/'mac',ok=False)
                self.assertNotEqual(p.returncode,0)
                self.assertIn('macOS executable linking',p.stderr)

    def test_native_platform_runtime_object(self):
        with tempfile.TemporaryDirectory(prefix='kaeya spaces ' ) as temp:
            d=Path(temp)
            src=d/'native build.kya';src.write_text('print(314)\n')
            exe=d/native_name('program with spaces')
            runtime=d/('runtime'+('.obj' if sys.platform=='win32' else '.o'))
            hexf=d/'neutral module.khex';rebuilt=d/native_name('again with spaces')
            invoke('build',src,'-o',exe,'--emit-hex',hexf,'--emit-runtime-obj',runtime)
            self.assertTrue(runtime.exists())
            self.assertEqual(subprocess.check_output([str(exe)],text=True).strip(),'314')
            src.unlink()
            invoke('assemble',hexf,'-o',rebuilt)
            self.assertEqual(subprocess.check_output([str(rebuilt)],text=True).strip(),'314')

    def test_explicit_native_platform_preset_links(self):
        architecture=platform.machine().lower()
        if sys.platform=='win32':
            target='windows-arm64' if architecture in ('arm64','aarch64') else 'windows-x64'
        elif sys.platform=='darwin':
            target='macos-arm64' if architecture in ('arm64','aarch64') else 'macos-x64'
        else:
            target='linux-arm64' if architecture in ('arm64','aarch64') else 'linux-x64'
        with tempfile.TemporaryDirectory(prefix='kaeya preset native ') as temp:
            d=Path(temp);src=d/'preset.kya';src.write_text('print(2026)\n')
            exe=d/native_name('preset')
            invoke('build',src,'--target',target,'-o',exe)
            self.assertEqual(subprocess.check_output([str(exe)],text=True).strip(),'2026')

    def test_native_platform_abi_and_guards(self):
        # Targets the host ABI, including Win64 struct-by-pointer C interoperability.
        source=('extern fn puts(text: str) -> i32\n'
                'fn step(x):\n    return x + 1\n'
                'let value=3\nvalue="dynamic"\nvalue=3\n'
                'puts("ABI OK")\nprint(step(value))\n'
                'value=true\nprint(step(value))\n'
                'print(guard_hits()>0)\nprint(guard_misses()>0)\n')
        self.native(source,'ABI OK\n4\n2\ntrue\ntrue')


if __name__ == '__main__':
    unittest.main(verbosity=2)
