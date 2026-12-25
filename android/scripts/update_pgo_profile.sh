#!/bin/sh
# Regenerates android/pgo/arm64-v8a/amiberry.profdata, the profile that guides
# the optimization of the Android ARM64 release build.
#
# 1. Build and install the instrumented app (it installs next to the released
#    one, and runs slowly):
#      cd android && ./gradlew :app:assembleRelease -PamiberryPgoTraining
#      adb install app/build/outputs/apk/release/app-release.apk
# 2. Run a mix of machines in it, each for a minute or more: OCS and AGA,
#    cycle-exact and not, RTG, JIT. Counters are saved every 1024 frames and
#    add up over all runs. "adb shell rm -r" the directory below to start over.
# 3. Run this script. It needs adb and the NDK version named in build.gradle.
#
# Usage: android/scripts/update_pgo_profile.sh <path-to-ndk>
set -eu

if [ $# -ne 1 ]; then
	echo "usage: $0 <path-to-ndk>" >&2
	exit 1
fi
profdata=
for tool in "$1"/toolchains/llvm/prebuilt/*/bin/llvm-profdata*; do
	[ -f "$tool" ] && profdata="$tool"
done
if [ -z "$profdata" ]; then
	echo "llvm-profdata not found in $1" >&2
	exit 1
fi
out="$(cd "$(dirname "$0")/.." && pwd)/pgo/arm64-v8a"
raw="$(mktemp -d)"
trap 'rm -rf "$raw"' EXIT
# Git Bash on Windows would rewrite the device path.
MSYS_NO_PATHCONV=1 adb pull /sdcard/Android/data/com.blitterstudio.amiberry.pgo/files/pgo/. "$raw"
mkdir -p "$out"
# --sparse drops functions that never ran: the file stays small, and code the
# training missed is optimized normally instead of for size.
"$profdata" merge --sparse -o "$out/amiberry.profdata" "$raw"/*.profraw
echo "wrote $out/amiberry.profdata"
