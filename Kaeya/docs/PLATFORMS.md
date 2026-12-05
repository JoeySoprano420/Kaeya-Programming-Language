# Kaeya 0.5: Windows and macOS native host/target engineering

Kaeya retains one `.kya → KA-HX → .khex → LLVM IR` frontend on all systems.
Target policy belongs to `src/ka_target.hpp`; process spawning belongs to
`src/ka_process.hpp`. Neither changes the serialized `KHEX 3` format.

## Host prerequisites

| Platform | Compiler host build | Native link dependencies | Output | Execution test |
|---|---|---|---|---|
| Windows x86-64 | Clang++ with VS C++ SDK/MSVC STL, or compatible MinGW C++ | Windows SDK / MSVC CRT and linker, or MinGW CRT | PE32+ `.exe`, COFF `.obj` | `python tests/platform_smoke.py` |
| macOS x86-64 | Apple Clang++ or LLVM Clang++, C++26 preview where supported | Xcode Command Line Tools / macOS SDK | Mach-O binary, `.o` | `python tests/platform_smoke.py` |
| macOS ARM64 | Apple Clang++ or LLVM Clang++, C++26 preview where supported | Xcode Command Line Tools / macOS SDK | Mach-O binary, `.o` | `python tests/platform_smoke.py` |
| Linux x86-64 | Clang++ | Host C runtime, libm, linker | ELF binary, `.o` | `python tests/platform_smoke.py` |

Clang and LLVM must include the requested backend for object code generation.
Linking with an OS other than the host requires compatible headers, CRT libraries,
sysroot/SDK, and linker. A target-neutral IR is not a substitute for those assets.

## Native Windows build (PowerShell)

From a Visual Studio developer environment with Clang and CMake installed:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
.\build\kaeya.exe targets
.\build\kaeya.exe build examples\hello.kya -o build\hello.exe
.\build\hello.exe
.\build\kaeya.exe build examples\speculative_guards.kya --emit-hex build\guards.khex -o build\guards.exe
.\build\kaeya.exe assemble build\guards.khex -o build\guards-replay.exe
python tests\platform_smoke.py
python tests\test_compiler.py
```

`build.ps1` uses CMake, asks for Clang++ (override using `$env:CXX`), and stages
`build/kaeya.exe`. With MSVC and the Windows SDK, Clang links against the matching
Windows CRT; no POSIX `-lm` flag is used. To select GNU ABI/MinGW instead, pass
`--target windows-mingw-x64` with a toolchain that supplies the GNU CRT. Do not mix
MSVC-format objects with MinGW runtime libraries.

## Native macOS build

```sh
./build.sh
./build/kaeya build examples/hello.kya -o build/hello
./build/hello
./build/kaeya build examples/speculative_guards.kya \
    --emit-hex build/guards.khex -o build/guards
./build/kaeya assemble build/guards.khex -o build/guards-replay
python3 tests/platform_smoke.py
python3 tests/test_compiler.py
```

On an Apple Silicon Mac, or an Intel Mac with the required Xcode SDK, you can also
link the two slices and produce one **universal2** executable:

```sh
./tools/macos-universal.sh examples/hello.kya build/hello-universal
lipo -info build/hello-universal
```

The script uses `--target macos-x64`, `--target macos-arm64`, and
`--min-macos 12.0` for both slices, then runs `lipo -create`. It requires macOS,
Xcode Command Line Tools, the SDK for both slices, and `lipo`; it has **not** been
run on an actual Mac in the Linux development environment.

## Cross-target objects, runtime, and executable links

From Linux, object-only compilation is useful without any target SDK:

```sh
./build/kaeya build examples/hello.kya --target windows-x64 \
  --object-only --emit-obj build/hello-win64.obj
./build/kaeya build examples/hello.kya --target windows-arm64 \
  --object-only --emit-obj build/hello-winarm64.obj
./build/kaeya build examples/hello.kya --target macos-x64 \
  --object-only --emit-obj build/hello-macos-x64.o
./build/kaeya build examples/hello.kya --target macos-arm64 \
  --object-only --emit-obj build/hello-macos-arm64.o
```

On a Mac, compile/link with a chosen Xcode SDK using `--sdk /path/to/MacOSX.sdk`. An explicit macOS target defaults to deployment version 12.0 unless `--min-macos VERSION` overrides it.
For non-Apple cross targets, `--sysroot PATH` forwards to Clang. For a cross
linker installed as LLVM LLD, `--linker lld` forwards `-fuse-ld=lld`. `--runtime`
selects a different Kaeya runtime source. `--emit-runtime-obj` creates a
separate **target-compiled runtime object**; unlike KA-HX alone, it needs the
platform C headers and CRT declarations.

For example, with an appropriately installed macOS SDK and LLD:

```sh
./build/kaeya build examples/hello.kya --target macos-arm64 \
  --sdk /path/to/MacOSX.sdk --linker lld --min-macos 12.0 \
  -o build/hello-macos-arm64
```

A Linux host without the SDK **cannot** produce a fully linked macOS binary.
Likewise a Windows cross link needs a Windows/MSVC SDK or MinGW sysroot and CRT.
The CLI stops with an actionable error instead of accidentally linking host
Linux runtime objects into a Windows/macOS executable.

## CI verification

`.github/workflows/native-targets.yml` provides 4 separate native jobs:

- Linux x64 (`ubuntu-24.04`)
- Windows x64 (`windows-2022` with MSVC developer tools / Clang)
- macOS ARM64 (`macos-15`)
- macOS x64 (`macos-15-intel`)

Each job builds the compiler, exercises platform and process unit tests, runs
Kaeya integration/guard/memory/C ABI tests, compiles and runs source-free `.khex`,
validates native object format and runtime objects, and runs a small benchmark
correctness check. The workflow is **provided, not claimed to have passed** until
those remote runner jobs actually execute.

## Verification status (2026-12-05)

Locally tested on **Linux x86-64** with Clang 17: 35 passing integration tests (in four batches), native executable linking and
execution, C ABI, runtime object generation, byte-for-byte `.khex` round-trip,
object formats and CLI target profiles. Windows x86-64/ARM64 COFF and macOS
x86-64/ARM64 Mach-O object generation passes locally. Windows/macOS executable
linking and actual runtime execution are **not verified** in this environment.
No release binary for those systems is represented as tested until native CI
provides evidence.
