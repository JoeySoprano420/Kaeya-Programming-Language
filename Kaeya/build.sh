#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
CXX="${CXX:-clang++}"
STANDARD=''
for flag in -std=c++26 -std=c++2c -std=c++2d; do
  if printf 'int main(){return 0;}\n' | "$CXX" "$flag" -x c++ -fsyntax-only - >/dev/null 2>&1; then STANDARD="$flag";break;fi
done
if [ -z "$STANDARD" ]; then
  # Explicit C++23 fallback only when no experimental C++26 dialect is available.
  STANDARD='-std=c++23'
  echo 'WARNING: C++26 mode unavailable; using C++23 fallback' >&2
fi
"$CXX" "$STANDARD" -O2 -Wall -Wextra -Wpedantic -DKYA_RUNTIME_PATH='"'"$(pwd)/runtime/kaeya_rt.c"'"' src/main.cpp -o build/kaeya
printf 'Built Kaeya with %s (%s)\n' "$CXX" "$STANDARD"
