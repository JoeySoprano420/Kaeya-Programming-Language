# Kaeya `.kya` — Native Language Compiler

**Release:** `0.5.0` — experimental, working bootstrap (December 5, 2026)  
**Frontend:** C++26, with C++23 fallback *only* if the host compiler lacks C++26 mode  
**Runtime:** C17-compatible runtime with tagged values, explicit vacuum and arenas  
**Pipeline:** `.kya` → layout lexer → parser → lattice AST → **direct typed KA-HX operations** → neutral SSA verification/optimization → `KHEX 3` → LLVM backend → Clang native code  
**Formats:** Linux ELF, Windows PE32+ / COFF, and macOS Mach-O; executable linking uses the target SDK/CRT/linker. Windows/macOS native build recipes and CI jobs are now provided (remote execution remains unverified).

Kaeya is a deliberately performance-oriented, dynamically typed systems-language experiment. It can keep monomorphic numeric values unboxed while using `{tag, bits}` for values whose runtime types change. Explicit storage aliases share the same location; unsafe raw pointer access and `nsw` integer overflow retain native undefined-behavior semantics. The frontend uses indentation, `#` line comments and `##...##` multiline comments rather than semicolons.

**Scope:** This is an executable prototype, *not* a proven top-tier native language. **Direct AST-to-neutral lowering is implemented for every currently supported Kaeya operation.** The source frontend constructs typed KA-HX instructions and whole-module declarations directly; there is no intermediate LLVM text stream or legacy instruction parser. `KHEX 3` retains independent validation and assembly. Only the final backend converts the neutral IR to LLVM IR for Clang. The standalone `neutral::Builder` remains available to external tools.

## Windows and macOS targets — 0.5 upgrade

Kaeya is now designed as a **native compiler host and target** on Windows x86-64
and macOS x86-64/ARM64, not just a Linux-hosted COFF/Mach-O object generator.
A portable C++26 host driver uses native subprocess APIs on all three OSes,
correct platform output names, no shell-generated compiler commands, SDK-aware
linking, separate target-runtime object compilation, and source-free `.khex`
reassembly. Its target-neutral KA-HX frontend is unchanged.

```sh
./build/kaeya targets
# Cross-target *objects* available without matching runtime/SDK:
./build/kaeya build examples/hello.kya --target windows-x64 --object-only --emit-obj build/hello.obj
./build/kaeya build examples/hello.kya --target macos-arm64 --object-only --emit-obj build/hello-arm64.o
# When running on a Mac with Xcode, native linking is available:
./build/kaeya build examples/hello.kya --target macos-arm64 -o build/hello
```

Native Windows PowerShell: `./build.ps1` then `./build/kaeya.exe build
examples/hello.kya -o build/hello.exe`. Native macOS: `./build.sh`, or use
`./tools/macos-universal.sh examples/hello.kya build/hello-universal` for linked
Intel+Apple-Silicon universal2 binaries when both SDK target slices are available.

`.github/workflows/native-targets.yml` includes independent Windows, Intel Mac,
Apple-Silicon Mac, and Linux build-and-run jobs. **The CI workflow has not run in
this container**; native Windows/macOS execution and executable linking remain
unverified here. Native object formats for both Windows and macOS architectures
have been checked locally. See [platform setup, link prerequisites, and verification](docs/PLATFORMS.md).

## Build

Requirements: Clang/Clang++, a compatible system C toolchain/linker and Python 3 for tests/benchmarks.

```sh
./build.sh
./build/kaeya run examples/hello.kya -o build/hello
python3 tests/test_compiler.py
clang++ -std=c++26 -O2 tests/hx_unit.cpp -o build/hx_unit && ./build/hx_unit
clang++ -std=c++26 -O2 tests/neutral_unit.cpp -o build/neutral_unit && ./build/neutral_unit
```

`build.sh` probes `-std=c++26`, `-std=c++2c`, `-std=c++2d` and only then falls back to `-std=c++23`. CMake 3.25+ is supported, including Windows/macOS host builds with Clang:

```sh
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build/cmake --parallel
```

## Working Kaeya syntax

```kya
## The compiler infers native int return/arguments where justified ##
fn transform(x):
    return x * 3 + 5

let score: int = 7
print(transform(score))

let a = 10
alias b = a
b = 11
print(a)

for i in range(4):
    print(transform(i))
```

`transform` has a generic tagged-value implementation. Where a call proves an `int` argument, Kaeya also emits a specialized `i64` routine and rewrites that call. A `float` argument produces a `double` variant. Generic calls remain available. Kaeya now additionally emits **runtime speculative guards** for eligible generic calls whose argument tags are unknown at compile time: exact integer and float tags take ahead-of-time specialized native versions, with the generic routine always available as a fallback. These are guarded calls, *not* a JIT or stack-deoptimization mechanism. Direct static specializations remain limited to eight variants per function and 48 globally; guarded clones are separately bounded to two numeric patterns per original function.

## Compile and inspect KA-HX

```sh
./build/kaeya build examples/specialization.kya -o build/specialization \
    --emit-ast build/specialization.dot \
    --emit-hex build/specialization.khex \
    --emit-llvm build/specialization.ll \
    --emit-asm build/specialization.s

# Compare first-party optimizer or specialization against their fallbacks
./build/kaeya build examples/specialization.kya -o build/generic --no-specialize
./build/kaeya build examples/specialization.kya -o build/without_hx --no-hx-opt
```

The **neutral KA-HX SSA verifier** checks basic blocks, unique definitions, dominance, phi predecessors, types, call signatures and instruction order before and after optimization. Its direct native passes implement overflow-aware integer constant propagation/folding, block-local pure-operation CSE and iterative effect-conservative DCE. Calls, loads, stores, allocation, and terminators are not removed or reordered by these first-party passes. LLVM/Clang remains responsible for mem2reg, register allocation, loop optimization, vectorization and target instruction selection. The original KA-HX/0.2 verifier header is retained only for regression tests, not the production compilation path. See [KA-HX architecture](docs/KA-HX.md).

## Native `.khex` assembly and guarded calls

The complete `.khex` serialization is **accepted as compiler input** and contains all functions, global string constants, external declarations and the C entrypoint. There is no need to retain `.kya` source once the `.khex` file is generated.

```sh
./build/kaeya build examples/speculative_guards.kya \
    --emit-hex build/guards.khex -o build/guards
./build/kaeya verifyhex build/guards.khex
./build/kaeya assemble build/guards.khex -o build/guards_reassembled
./build/guards_reassembled

# Object-only mode accepts an arbitrary compatible Clang target triple.
./build/kaeya assemble build/guards.khex --target riscv64-linux-gnu \
    --object-only --emit-obj build/guards_riscv.o
```

Kaeya provides `guard_hits()` and `guard_misses()` to inspect runtime numeric-guard dispatch. A failed guard executes the generic function; no speculative side effects occur before the branch. The original tagged runtime's integer arithmetic wraps on overflow, so guarded integer variants intentionally omit `nsw` on their core arithmetic, while general static native code retains its own undefined-behavior rules.

### First-party target-neutral builder

[`src/ka_neutral.hpp`](src/ka_neutral.hpp) exports `neutral::Module`, `neutral::Builder`, typed SSA `Op`/`Value`/`Block`/`Function`, `Module::verify()`, `neutral::optimize()`, `Module::encode()/decode()` and `Module::llvm()`. [`src/main.cpp`](src/main.cpp) lowers source expressions, branches, slots, calls, tagged values, GC roots and speculative guards into these same native operations. The obsolete LLVM-text adapter has been retired. Source compilation and standalone assembly now consume **only** the neutral representation before target backend emission. `assume`, `expect`, and `pow` are neutral opcodes; LLVM intrinsic symbols appear only in the backend printer.

## Memory management

**Raw memory** uses `alloc(bytes)` and `free(pointer)` and is *not* garbage-collected. `offset`, `store_i64`, and `load_i64` work on native addresses. Invalid/dangling pointers, out-of-bounds stores and double frees are undefined behavior.

**Bump arenas** provide stable aligned allocations until a bulk reset or drop:

```kya
let a: ptr = arena_new(4096)
let p: ptr = arena_alloc(a, 8)
store_i64(p, 123)
print(load_i64(p))
print(arena_used(a))
arena_reset(a)
print(arena_used(a))
arena_drop(a)
```

`arena_new` takes an initial chunk capacity, `arena_alloc` reserves aligned storage, `arena_used` reports requested bytes currently allocated, `arena_reset` frees chunks, and `arena_drop` releases the arena handle. All pointers into an arena are invalid after reset/drop.

**Vacuum-managed string concatenations** use a per-thread scoped root table and explicit mark/sweep; `gc_objects()` and `gc_bytes()` report currently managed objects/bytes, and `vacuum()` returns reclaimed bytes. In-flight expression strings returned by calls or generated by arithmetic are rooted until their containing statement completes. Callers can invoke vacuum inside nested expressions without invalidating those temporaries. The root protocol is **not** a general managed-object tracing collector: arrays, cycles, pointer graphs, runtime thread-transfer barriers, and automatic concurrent collection are absent. Raw memory and arenas remain explicitly managed.

## C ABI and performance controls

```kya
extern fn puts(message: str) -> i32
puts("Hello from the native C ABI")
```

Extern signatures must be concrete scalar/pointer types; C structs/variadics/callbacks are not implemented. Tuning flags include `--opt 0|1|2|3`, `--cpu native`, `--lto`, `--fast-math`, `--pgo-generate` and `--pgo-use PATH` (requires matching LLVM profiling tools).

### Cross-target objects

```sh
./build/kaeya build examples/hello.kya --target x86_64-pc-windows-msvc \
    --object-only --emit-obj build/windows.obj
./build/kaeya build examples/hello.kya --target aarch64-apple-darwin \
    --object-only --emit-obj build/mac_arm.o
./build/kaeya build examples/hello.kya --target riscv64-unknown-linux-gnu \
    --object-only --emit-obj build/riscv64.o
```

**Object-only cross builds do not prove executable support.** Native host build scripts and remote CI now exist for Windows and macOS; native host execution has still been verified only on Linux x86-64 in this environment. Linking on other operating systems requires their SDK/CRT and compiler toolchain. See [PLATFORMS.md](docs/PLATFORMS.md).

## Reproducible performance benchmarking

```sh
python3 bench/run_benchmarks.py \
    --iterations 3000000 --warmups 2 --repeats 9 --seed 926 \
    --opt 3 --output bench/results
```

The dependency-free harness compiles the same integer recurrence into C (`-O3`), typed Kaeya, specialized-dynamic Kaeya, and unspecialized-generic Kaeya. It validates identical output before timing, randomizes execution order deterministically, records each process-level wall-clock run, and writes `latest.json` and `latest.csv`. JSON captures source/binary hashes, compiler identity, machine details and all parameters. CPU pinning, OS noise control, frequency scaling and isolated cycle counting are *not* implemented; this is a repeatable protocol rather than a laboratory-grade performance guarantee.

**One local run (Linux x86-64, Clang 17, 3 million iterations, 9 timed repetitions, no `--cpu native`):**

| Case | Median elapsed time | Speed relative to C |
|---|---:|---:|
| C reference | 17.413 ms | 1.00× |
| Kaeya typed | 19.477 ms | 0.89× |
| Kaeya call-site specialized | 18.613 ms | 0.94× |
| Kaeya generic (specialization disabled) | 142.838 ms | 0.12× |

These figures were measured with the **0.2.0 implementation**, before the 0.3 runtime-guard changes. They have not been rerun as a new performance claim. Results are **machine- and workload-specific observations**, not cross-platform performance claims. Especially, the specialized variant uses a typed `int` caller-local whose type is statically known; the compiler does not yet optimize arbitrary polymorphic hot-loop call sites without type evidence.

## Verified and pending

**Verified locally:** C++26 compiler build, baseline and additional platform integration tests, seven original SSA verifier unit checks and eight independent neutral-builder checks, optimized and unoptimized differential execution, a nested string/vacuum lifetime case, arena reset/reuse, benchmark report generation, Linux native executable execution and cross-target COFF/Mach-O/ELF object emission.

**Not implemented yet:** first-party machine-code encoder, complete mem2reg in Kaeya, alias-region proofs, JIT recompilation/stack deoptimization, general-purpose garbage collection, auto-PGO learning, verified threads/coroutines/scheduler, cross-platform executable tests, patent-verified optimizations or proven all-around native speed leadership.

See [implemented language specification](docs/SPEC.md), [KA-HX architecture](docs/KA-HX.md) and [next milestones](docs/ROADMAP.md).
