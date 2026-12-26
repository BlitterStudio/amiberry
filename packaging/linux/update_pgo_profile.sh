#!/bin/sh
# Regenerates packaging/linux/pgo/arm64/amiberry.profdata, the profile that
# guides the optimization of the Debian 13 ARM64 package.
#
# 1. On Debian 13 for ARM64, build the instrumented program with the Clang
#    version of the package (it runs slowly). Compiling needs about 7 GB of
#    memory. The profiling runtime is in libclang-rt-19-dev, and llvm-profdata
#    for step 3 in llvm:
#      cmake -B build-pgo -G Ninja -DCMAKE_BUILD_TYPE=Release \
#        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
#        -DWITH_PGO_GENERATE=ON -DPGO_PROFILE_DIR=/tmp/amiberry-pgo
#      cmake --build build-pgo
# 2. Run a mix of machines in it, each for a minute or more: several AGA and
#    OCS games, cycle-exact and not, RTG, JIT. Quit Amiberry normally each
#    time, because the counters are saved on exit. They add up over all runs.
#    Leave one AGA game out and use it to compare the result with GCC: a
#    narrow mix only speeds up the software it contains.
# 3. Run this script on the directory with the recordings.
#
# Usage: packaging/linux/update_pgo_profile.sh /tmp/amiberry-pgo
set -eu

if [ $# -ne 1 ]; then
	echo "usage: $0 <directory with .profraw files>" >&2
	exit 1
fi
out="$(cd "$(dirname "$0")" && pwd)/pgo/arm64"
mkdir -p "$out"
# --sparse drops functions that never ran: the file stays small, and code the
# training missed is optimized normally instead of for size.
llvm-profdata merge --sparse -o "$out/amiberry.profdata" "$1"/*.profraw
echo "wrote $out/amiberry.profdata"
