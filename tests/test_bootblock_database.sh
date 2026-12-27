#!/usr/bin/env bash
# The bootblock database gives CRC-32 values as hex. Values above 0x7fffffff
# must match too, also where long is 32 bits (Windows).
set -euo pipefail

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Compile the production detection function without linking the emulator.
{
	cat <<'EOF'
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "tinyxml2.h"
using TCHAR = char;
#include "disk.h"
#define MAX_DPATH 1024
#ifndef _tcscpy
#define _tcscpy std::strcpy
#define _tcscat std::strcat
#endif
#define write_log(...) std::fprintf(stderr, __VA_ARGS__)
#define au(s) strdup(s)
#define xfree std::free
using namespace tinyxml2;

static void get_plugin_path(TCHAR *out, int len, const TCHAR *)
{
	std::snprintf(out, len, "./");
}
EOF
	awk '{ sub(/\r$/, "") }
	     /^static bool abr_loaded;/ { body = 1 }
	     body { print }
	     body && /^}$/ { exit }' src/disk.cpp
	cat <<'EOF'
static int failures;

static void expect(uae_u32 crc, const char *expected)
{
	struct diskinfo di {};
	di.bootblock[0] = 'D';
	di.bootblock[1] = 'O';
	di.bootblockcrc32 = crc;
	abrcheck(&di);
	if (std::strcmp(di.bootblockinfo, expected) != 0) {
		std::fprintf(stderr, "CRC %08X: expected [%s], got [%s]\n", crc, expected, di.bootblockinfo);
		++failures;
	}
}

int main()
{
	expect(0x1234ABCD, "Low CRC");
	expect(0xD2B0CC59, "High CRC");
	expect(0xFFFFFFFF, "All ones");
	// Not in the database: only the byte pattern applies.
	expect(0x7FFFFFFF, "Pattern");
	return failures != 0;
}
EOF
} > "$work/abr.cpp"

cat > "$work/brainfile.xml" <<'EOF'
<Bootblocks>
  <Bootblock><Name>Low CRC</Name><CRC>1234ABCD</CRC></Bootblock>
  <Bootblock><Name>High CRC</Name><CRC>D2B0CC59</CRC></Bootblock>
  <Bootblock><Name>All ones</Name><CRC>FFFFFFFF</CRC></Bootblock>
  <Bootblock><Name>Pattern</Name><Recog>0,68,1,79</Recog></Bootblock>
</Bootblocks>
EOF
echo '<Categories/>' > "$work/catlist.xml"

"${CXX:-c++}" -std=c++17 -Isrc/include "$work/abr.cpp" src/tinyxml2.cpp -o "$work/abr"
(cd "$work" && ./abr)
printf '%s\n' 'Bootblock database: CRC matches passed'
