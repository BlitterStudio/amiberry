#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/zz9000_sdk_crypto.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
# The same test source covers both builds CMake makes: with OpenSSL 3 the whole
# service, without it the build that leaves the service out. `disabled` asks for
# the latter on a machine that has OpenSSL.
. tests/lib/zz9000_sdk_build.sh
mode=${1:-auto}
if [[ "$mode" == auto ]]; then
	if pkg-config --atleast-version=3.0.0 libcrypto 2>/dev/null; then
		mode=enabled
	else
		mode=disabled
		echo "NOTE: OpenSSL 3 not found; checking the build without ZZ9000 SDK crypto offload"
	fi
fi
case "$mode" in
	enabled) zz9000_sdk_compile "$tmp/test" tests/zz9000_sdk_crypto_test.cpp libcrypto -DAMIBERRY_WITH_OPENSSL_CRYPTO ;;
	disabled) zz9000_sdk_compile "$tmp/test" tests/zz9000_sdk_crypto_test.cpp ;;
	*)
		echo "usage: $0 [enabled|disabled]" >&2
		exit 2
		;;
esac
"$tmp/test"
if [[ "$mode" == enabled ]]; then
	"$tmp/test" provider-unavailable
fi
