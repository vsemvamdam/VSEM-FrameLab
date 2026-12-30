#!/bin/sh
# macOS with LLVM-MinGW 20250613, Python 3.9+, CMake and Ninja in PATH.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
unset SDKROOT
llvm_dir=$(dirname "$(dirname "$(command -v x86_64-w64-mingw32-clang++)")")
libdir="$llvm_dir/x86_64-w64-mingw32/lib"
out=$(pwd)/build
mkdir -p "$out/cleanlibs"
python3 - "$libdir" "$out/cleanlibs" <<'PY'
from pathlib import Path
import sys
# Preserve object layout, remove the CI-worker path from the static runtime diagnostics.
for name in ['libc++.a','libc++abi.a','libunwind.a','libmingwex.a','libwinpthread.a']:
    base=Path(sys.argv[1])/name
    if base.exists():
        path=b'/Users/runner/work/llvm-mingw/llvm-mingw/'
        (Path(sys.argv[2])/name).write_bytes(base.read_bytes().replace(path,b'./vendor/llvm-mingw-20250613/'.ljust(len(path),b'/')))
PY
for config in Debug Release; do
  cmake -S . -B "$out/$config" -G Ninja -DCMAKE_TOOLCHAIN_FILE=scripts/llvm-mingw.cmake \
    "-DCMAKE_BUILD_TYPE=$config" "-DCMAKE_EXE_LINKER_FLAGS=-L\"$out/cleanlibs\""
  cmake --build "$out/$config" --parallel 4
done
python3 tests/audit.py "$out/Release"
