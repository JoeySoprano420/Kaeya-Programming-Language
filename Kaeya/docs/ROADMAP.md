# Kaeya roadmap — 0.5 delivery and engineering boundaries

## Implemented and tested in 0.4

- First-party typed, target-neutral operation representation in `src/ka_neutral.hpp`, including explicit SSA names, control-flow blocks and phi inputs, typed operands, symbols and global bytes.
- Standalone `neutral::Builder`, verifier, stable documented textual `KHEX 3` serialization/deserialization, and LLVM backend implementation independent of the Kaeya lexer, parser and AST.
- `kaeya assemble`, `kaeya runhex`, `kaeya verifyhex`, object-only assembly and cross-target object generation from `.khex` inputs.
- Runtime guarded dispatch for eligible dynamic `i64`/`f64` function inputs; exact tagged checks, evaluated-once operands, SSA phi merges and the original generic fallback.
- Runtime `guard_hits()` and `guard_misses()` counters. Conservative restrictions on numeric guard variants where generic and concrete semantics might diverge.
- Source→hex→native and hex→native round-trip tests, malformed `.khex` rejection, independent builder unit checks, guard-hit/miss/fallback tests and integer wrap edge-case verification.
- **Direct AST → neutral KA-HX lowering:** `.kya` compilation now produces typed operations without constructing or reparsing an LLVM instruction stream. No production use of `src/ka_hx.hpp` or any legacy adapter.
- **Neutral-native passes:** overflow-aware integer folding and propagation, local CSE and effect-conservative DCE execute directly over `neutral::Op` operands, with validation before and after.
- **Semantic intrinsics:** `assume`, `expect` and `pow` are neutral operation IDs, translated into LLVM intrinsic calls only by the backend.
- **Regression expansion:** 30 end-to-end tests, including new round-trip, phi/control-flow, direct intrinsic, source-free assembly, return-code and compiler-path checks.
- All previous 0.2 features retained: arenas, scoped vacuum-managed strings, typed native numeric paths, C ABI, benchmark harness, AOT specialization and LLVM/Clang native backend.

## Remaining design and implementation work

1. **Advanced neutral optimization.** Add memory-effect annotations, alias-aware GVN, target-neutral mem2reg, loop transformations and effect/escape tracking. The basic neutral folding, block-local CSE and DCE are now implemented.
2. **Further SSA robustness.** Validate effect contracts, pointer provenance and ABI constraints, and fuzz malformed `.khex` and optimizer rewrites.
3. **Profile-guided adaptive guard policy.** Gather reliable call-type histograms, tie profiles to code hashes, and use adaptive guard ordering/variant selection. Current variants are statically selected, not triggered by runtime profile observation.
4. **Extend guarded optimizations.** Add guarded multi-type combinations, alias/effect proofs, OSR and deoptimization only if warranted. Preserve generic semantics and avoid extra observable side effects.
5. **Strengthen IR validation and tooling.** Fuzz malformed serialization, add a KA-HX interpreter for differential testing, design an optional compact binary .khex encoding and a stable compatibility specification.
6. **Expand memory ownership.** Managed aggregates, tracing of arbitrary graphs, automatic vacuum thresholds, thread transfer barriers and debug-time checks for raw/arena memory.
7. **Complete native target verification.** Windows/macOS host build and integration CI has been provided, but cannot be marked verified before native runner execution. Validate packaging, MSVC vs MinGW ABI differences, macOS arm64/x64/universal2 linking, deployment SDK compatibility, and ARM/RISC-V runtime execution.
8. **Performance work.** Compare guarded variants against unspecialized tagged-value calls on multiple workload families and CPUs, perform variance analysis, and avoid general speed claims without data.

**Notes:** The `.khex` assembler is independent of source parsing but uses LLVM textual IR + Clang as its machine-code backend. Source input now directly constructs target-neutral operations. "Patented matching merged folding" remains a user-proposed feature name without patent verification. Native-speed leadership is a goal, not an established benchmark result.
