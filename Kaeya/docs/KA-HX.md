# KA-HX/0.4 — direct AST-to-neutral SSA lowering and standalone `.khex` assembler

**Status: executable, tested implementation.** The target-neutral representation, SSA verifier, and optimization passes are defined in [`src/ka_neutral.hpp`](../src/ka_neutral.hpp). [`src/main.cpp`](../src/main.cpp) performs **direct AST-to-neutral generation** and standalone assembly. The legacy LLVM-shaped adapter is no longer part of the compiler. The 0.2 SSA verifier in [`src/ka_hx.hpp`](../src/ka_hx.hpp) is retained for independent historical regression tests only.

## Typed operation builder and direct frontend lowering

The builder API works without the Kaeya parser, LLVM libraries, an LLVM IR string, any particular target triple or operating system:

```cpp
#include "ka_neutral.hpp"
using namespace kya::neutral;

Module module;
Builder builder(module);
builder.function("main", Type::I32).block("entry");
Value two{Type::I32, "imm", "2", {}};
Value three{Type::I32, "imm", "3", {}};
Value five = builder.binary("add", "sum", two, three);
builder.ret(five);
module.verify();
std::string source = module.encode(); // native KA-HX/0.4 text
```

Every operation has its own semantic opcode, unique result name, explicit result type, typed operands, operand kinds, flags and any operation-specific metadata. The IR supports `void`, `i1`, `i32`, `i64`, `f64`, `ptr` and `tagged` values. `ptr` is target-sized at code-generation time. `tagged` denotes the runtime's two-field value (tag and 64-bit payload). Function arguments, blocks, phi incoming predecessor labels, external signatures and zero-terminated global strings are also first-class.

The typed API includes arithmetic, comparisons, calls, stack allocation, loads, stores, branches, phi nodes, selects, casts, field extraction/insertion, byte pointer offsets and global-address operations. An `emit(Op)` interface covers the entire supported operation set.

### Direct AST lowering (0.4)

The parser produces a lattice-style AST. After semantic type inference and bounded AOT specialization, the emitter lowers **directly** to `neutral::Function`, `neutral::Block`, `neutral::Op`, and typed `neutral::Value` instances. No LLVM instruction strings, LLVM IR parsing, `from_legacy_llvm`, or `hx::Inst` are used in this path. The new emitter handles:

- Integer, floating, boolean, string, tagged dynamic, pointer, and C ABI data.
- Stack slots and loads/stores, `alias`, counters, arenas, raw memory, GC roots, calls and return handling.
- Indentation-controlled `if`, `while`, `for`, `break`, `continue`, short-circuit expressions and typed phi nodes.
- Tagged-value construction/extraction, generic fallback and speculative guard dispatch.
- `assume`, `expect` and floating-point exponentiation as target-neutral opcodes, mapped to LLVM intrinsics only when compiling via the LLVM backend.
- A separately constructed neutral `main` wrapper and fully described string globals/extern declarations.

The neutral optimizer runs on the resulting typed graph, not on `.ll` text. It performs overflow-aware integer constant folding/propagation, basic-block-local CSE of pure expressions and iterative dead SSA value elimination. Memory operations, calls and terminators retain their observable ordering. `--no-hx-opt` bypasses these passes while preserving verification.

### Why this format is neutral

`.khex` does not store LLVM expressions, machine register names, x86 opcodes, target triples, LLVM intrinsic grammar or raw `.ll` payloads. Operations are recognized by semantic names and *Kaeya-owned* hexadecimal opcode IDs. Registers and symbols are distinguished by their explicit operand kinds rather than `%`/`@` conventions.

The `Module::llvm()` method is an optional LLVM textual backend for native code generation. It is deliberately separate from `Module::encode()` and `Module::decode()`. Clang still handles instruction selection, register allocation and executable linking; KA-HX does not yet implement its own native instruction encoder.

## `.khex` format and native assembler

The file begins with `KHEX 3` followed by whole-module declarations, blocks and typed operations. Example from the builder above:

```text
KHEX 3
FUNC "main" i32 0
BLOCK "entry"
OP 0x15 "add" "sum" i32 "" "" 0 2 i32 "imm" "2" "" i32 "imm" "3" ""
OP 0x27 "ret" "" void "" "" 0 1 i32 "reg" "sum" ""
END
```

The hex opcode is checked during loading, and strings/global bytes use quoted field serialization and uppercase hex encodings respectively. The module includes functions, extern declarations, constants and the entrypoint. It does not depend on a cached `.kya` parse tree or the original `.ll` file.

```sh
./build/kaeya build examples/hello.kya --emit-hex build/hello.khex -o build/hello
./build/kaeya verifyhex build/hello.khex
./build/kaeya assemble build/hello.khex -o build/hello_from_hex
./build/kaeya runhex build/hello.khex -o build/hello_direct

# Object-only cross-compilation from the *same* portable .khex file:
./build/kaeya assemble build/hello.khex --target riscv64-linux-gnu \
  --object-only --emit-obj build/hello_riscv.o
```

`assemble` and `runhex` use the local LLVM/Clang driver, and linking a normal Kaeya program requires `runtime/kaeya_rt.c` (located relative to the installed compiler or source checkout). They do not invoke the source lexer, parser, type inference or AST lowering.

## Verifier and safety

`Module::verify()` checks duplicate functions/externs/globals and named blocks, duplicate SSA definitions, correct operand types, call signatures, successor/predecessor consistency, phi inputs, SSA dominance and use-before-definition, instruction and terminator order, valid pointer/load/store use, memory alignment, immediate formatting and supported operation flags. The verifier runs during both encoding and decoding as well as before native assembly.

Malformed `.khex` inputs fail with diagnostics; they are not silently treated as arbitrary LLVM IR. This is a *structural and type verifier*, **not** a sandbox or a memory-safety proof. Raw loads/stores, external calls and unsafe system operations are intentionally possible.

## Runtime speculative guards

`Specializer::prepareGuards()` produces bounded ahead-of-time `i64` and `f64` variants for eligible generic routines. When a call still has a dynamically typed argument, the compiler emits explicit runtime tag checks, branches into exact-type native variants, and a guaranteed generic fallback. All arguments are evaluated exactly once; phi nodes merge returns with the generic function's return type. Exact integer and float tags are the only guarded fast-path tags. Mixed tags, booleans, strings, pointers and other unmatched values use the original generic implementation.

For correctness, integer-guard variants omit `nsw` on their arithmetic operations, preserving the wraparound behavior of the current tagged integer helper. Integer guard generation is disabled for comparison bodies where the existing tagged runtime's double-conversion comparison could differ for large integers; floating guard variants for integer-only `//` and `%` bodies are also withheld. These are deliberately conservative restrictions.

Runtime observability:

```kya
print(guard_hits())
print(guard_misses())
```

Counters are thread-local and count successful guarded calls and complete generic fallbacks. They are not CPU performance counters, and the guard dispatch may be slower than an already statically specialized direct call. There is **no JIT recompilation, stack deoptimization or performance-profile-triggered guard insertion** in 0.4: the fallback is an ordinary call to the original generic function. `--no-specialize` disables both call-site specialization and guards.

## Compatibility and remaining boundary

The `.kya` AST now emits the neutral graph directly. `KHEX 3` on-disk module compatibility is preserved; new semantic operation IDs (`assume`, `expect`, `pow`) are appended without shifting the older opcode table. Existing 0.3 source-free `.khex` files continue through the decoder/backend, including modules that explicitly declared LLVM intrinsics.

**Still backend-dependent:** Native code generation uses the LLVM textual backend and the installed Clang driver. The design does **not** yet provide a first-party machine-code encoder, portable executable linker, general managed-object tracing collector, full mem2reg optimization in KA-HX, or verified cross-platform execution. The target-neutral representation has a verifier, but that is not a memory-safety guarantee.

**Next milestones:** first-class memory effects/alias regions, stronger ABI verification, incremental compilation, a KA-HX interpreter for differential testing, and broader target-native testing.
## Verified behavior

- 30 Python integration tests pass; the original 7 standalone SSA verifier checks remain passing.
- 8 independent target-neutral builder and malformed-input checks pass.
- `.kya → .khex → native binary` produces identical functional outputs on the included examples, including strings, floating point, phi nodes, generic dispatch and guarded paths. One example reports elapsed wall-clock time, so its timing line is not expected to be byte-identical across runs.
- Standalone `.khex` produces native Linux x86-64 executables, and independently assembled x86-64 Windows COFF, Apple ARM64 Mach-O, Linux ARM64 ELF and RISC-V 64 ELF object files on the local Linux host.
- Remote-target executable linking, target-native execution and Windows/macOS compiler-host builds are **not** verified.

**Compatibility:** The `.khex` files produced by 0.2 were human-readable debug reports, not portable modules. Those old reports do not conform to `KHEX 3` and must be regenerated from their `.kya` sources.
