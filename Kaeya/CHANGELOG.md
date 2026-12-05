# Kaeya release history

## 0.5.0 — December 5, 2026

- Added **Windows and macOS native host and target engineering**: platform policy and target aliases (`windows-x64`, `windows-arm64`, `windows-mingw-x64`, `macos-x64`, `macos-arm64`).
- Replaced shell-based Clang/run invocation with POSIX fork/exec/wait and Windows CreateProcessW argument handling (no shell injection, supports paths containing spaces); preserved target-neutral IR.
- Added SDK-aware executable linking, target-specific output extensions, Windows CRT/MSVC-compatible math link policy, `--sdk`, `--linker`, `--runtime`, `--min-macos`, and `--emit-runtime-obj`.
- Added native Windows PowerShell build script, portable CMake C++26/23 capability probes, CMake-hosted runtime deployment, and macOS `lipo` universal2 build recipe.
- Added four-platform native CI jobs for Linux x64, Windows x64, macOS Apple Silicon, and macOS Intel, plus 35 passing Linux integration tests, native ABI/object/runtime/.khex smoke tests, and portable benchmark harness paths.
- Verified Linux-hosted Windows x64/ARM64 COFF and macOS x64/ARM64 Mach-O objects, native Linux links, target-runtime objects, process arguments containing spaces, and source-free .khex round-trip.
- **Verification boundary:** Windows and macOS native builds/links/execution require CI or physical native hosts; no successful cross-OS executable claim is made from Linux-only checks.


## 0.4.0 — December 5, 2026

- Completed **direct `.kya` AST → target-neutral KA-HX** emission across all currently implemented expressions, statements, function forms, memory primitives, runtime roots and speculative guards.
- Removed the compiler's LLVM-text emission/reparse bootstrap path and retired the unused legacy adapter; `.khex` no longer depends on a transitional LLVM-shaped IR.
- Moved safe integer constant folding/propagation, basic-block-local CSE and iterative DCE onto the neutral typed SSA instruction model, with verification before and after.
- Added semantic neutral `assume`, `expect`, and `pow` operations; only the LLVM backend printer references the corresponding LLVM intrinsics. `KHEX 3` serialization remains compatible.
- Expanded to **30 passing integration tests** covering source-free round-trips, direct lowering and native entrypoints; preserved existing AOT specialization, speculative fallback and cross-target object compilation.
- LLVM/Clang remains the machine-code backend; no first-party instruction encoder or target-native execution claims.


## 0.3.0 — December 5, 2026

- Added typed target-neutral instruction/operand builder, SSA/CFG verifier, structured global/extern/function ownership, versioned `KHEX 3` serialization, and LLVM text assembler backend.
- Added independent `.khex` verification and source-free native assembly (`verifyhex`, `assemble`, `runhex`).
- Added bounded runtime tag guards with native exact-`i64` and exact-`f64` candidate functions, generic fallback, phi-merged results, per-thread counters and conservative eligibility checks.
- Added a standalone C++26 typed-builder unit, expanded compiler differential tests to 26, malformed `.khex` tests and multiple architecture object-generation checks.
- Preserved previous 0.2 C++26 frontend, SSA optimizer, vacuum runtime, arenas, C ABI and native code backend.
- **Remaining:** direct AST-to-neutral emission currently goes through a transitional LLVM-shaped adapter. No first-party machine code emitter, JIT deoptimization, or automatic profile-directed recompilation.

## 0.2.0

- Bootstrap SSA/CFG verifier and optimizer, call-site numeric specialization, managed-string roots and arenas, verified benchmark harness.

## 0.1.0

- Initial executable language frontend, AST, native compilation via Clang and native systems primitives.
