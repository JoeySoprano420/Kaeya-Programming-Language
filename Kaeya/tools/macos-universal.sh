#!/bin/sh
# Run on a Mac with Xcode/Command Line Tools; builds both 64-bit architectures.
set -eu
if [ "$(uname -s)" != Darwin ]; then echo 'macos-universal.sh requires macOS and the macOS SDK' >&2; exit 1; fi
if [ "$#" -ne 2 ]; then echo 'Usage: ./tools/macos-universal.sh file.kya|file.khex output-name' >&2; exit 2; fi
cd "$(dirname "$0")/.."
source_file="$1"
result="$2"
case "$source_file" in *.kya) mode=build;; *.khex) mode=assemble;; *) echo 'Expected .kya or .khex input' >&2;exit 2;; esac
if [ ! -x ./build/kaeya ]; then ./build.sh; fi
case "$result" in /*) ;; *) result="$(pwd)/$result";; esac
mkdir -p "$(dirname "$result")"
# Both slices are fully linked using the host Xcode/macOS SDK.
./build/kaeya "$mode" "$source_file" --target macos-x64 --min-macos 12.0 -o "${result}.x64"
./build/kaeya "$mode" "$source_file" --target macos-arm64 --min-macos 12.0 -o "${result}.arm64"
lipo -create -output "$result" "${result}.x64" "${result}.arm64"
chmod +x "$result"
echo "Kaeya universal2 executable: $result"
lipo -info "$result"
