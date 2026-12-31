#!/usr/bin/env bash
# Run under the release-assets-<tag> lock after the initial release exists.
# Usage: attach-release-assets.sh <tag> <platform> <download directory>
set -euo pipefail

tag=$1
platform=$2
cd "$3"

# A rerun replaces only this job's checksums. The Mac app and libretro core
# are independent, but the app must never ship without its matching sources.
case "$platform" in
	freebsd)
		pattern='-freebsd[0-9]+-[[:alnum:]_]+\.pkg$'
		set -- *.pkg
		;;
	haiku)
		pattern='-haiku-x86_64\.hpkg$'
		set -- *.hpkg
		;;
	macos)
		pattern='(-macOS-universal\.dmg|-third-party-sources\.tar\.xz)$'
		set -- "amiberry-$tag-third-party-sources.tar.xz" Amiberry-*-macOS-universal.dmg
		;;
	macos-libretro)
		pattern='[[:space:]]\*?amiberry-libretro-macOS-arm64\.dylib$'
		set -- amiberry-libretro-macOS-arm64.dylib
		;;
	*)
		echo "Unknown release platform: $platform" >&2
		exit 2
		;;
esac

for pkg in "$@"; do
	if [[ ! -s "$pkg" ]]; then
		echo "Missing release package: $pkg" >&2
		exit 1
	fi
done

if [[ "$platform" == macos ]]; then
	gh release upload "$tag" "$1" --clobber
	gh release upload "$tag" "${@:2}" --clobber
else
	gh release upload "$tag" "$@" --clobber
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
gh release download "$tag" --pattern SHA256SUMS --dir "$work"

{
	# Drop entries left by an earlier run of this job, then add the current packages.
	grep -Ev -- "$pattern" "$work/SHA256SUMS" || [[ $? == 1 ]]
	sha256sum "$@"
} > "$work/SHA256SUMS.new"
mv "$work/SHA256SUMS.new" "$work/SHA256SUMS"

gh release upload "$tag" "$work/SHA256SUMS" --clobber
cat "$work/SHA256SUMS"
