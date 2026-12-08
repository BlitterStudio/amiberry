#!/bin/sh
set -eu

if [ "$(uname -s)" != Linux ]; then
	echo "Slirp FTP test skipped outside Linux"
	exit 0
fi

cd "$(dirname "$0")/.."
scratch=$(mktemp -d "${TMPDIR:-/tmp}/slirp_ftp_test.XXXXXXXX")
trap 'rm -rf "$scratch"' EXIT

# Build the actual Slirp translation units with the POSIX pieces of the UAE
# headers they use. The emulator's SDL-dependent target layer is not needed.
cat > "$scratch/sysconfig.h" <<'EOF'
#pragma once
#define HAVE_INET_ATON 1
#define HAVE_STDLIB_H 1
#define HAVE_STRDUP 1
#define HAVE_STRERROR 1
#define HAVE_STRING_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_UNISTD_H 1
#define SIZEOF_VOID_P __SIZEOF_POINTER__
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define WORDS_BIGENDIAN 1
#endif
EOF
cat > "$scratch/sysdeps.h" <<'EOF'
#pragma once
#include <cstdint>
#include <cstring>
using uae_u8 = uint8_t;
#define uaestrlen std::strlen
void write_log(const char *format, ...);
EOF

"${CXX:-c++}" -std=c++17 -O1 -fno-strict-aliasing \
	-I"$scratch" -Isrc/slirp -Isrc/include -o "$scratch/test" \
	tests/slirp_ftp_test.cpp src/slirp/*.cpp
"$scratch/test"
