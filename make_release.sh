#!/bin/bash
# gilius release package: ./make_release.sh  (builds the kernel first)
# Checks the kernel, the firmware and that no user data is included, then
# writes dist/gilius-<version>-sd.zip with everything that goes on the card.
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"
fail () { echo "ERROR: $*"; exit 1; }

VERSION=$(sed -n 's/^#define PROJECT_VERSION[[:space:]]*"\(.*\)".*/\1/p' src/project.h)
[ -n "$VERSION" ] || fail "PROJECT_VERSION not found in src/project.h"
K=build/rpi1/kernel.img
./build.sh 1 >/dev/null || fail "build failed: run ./build.sh 1"
[ -f "$K" ] || fail "$K missing"
for F in bootcode.bin start_cd.elf fixup_cd.dat LICENCE.broadcom; do
	[ -f "third_party/rpi-firmware/$F" ] || fail "third_party/rpi-firmware/$F missing"
done
for F in config.txt composite.txt hdmi.txt README.txt LICENSES.txt gilius/PUT_GAMES_HERE.txt; do
	[ -f "dist/sd/$F" ] || fail "dist/sd/$F missing"
done
grep -q "^gilius $VERSION " dist/sd/README.txt || fail "README.txt does not start with 'gilius $VERSION'"

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
cp -r dist/sd/. "$STAGE/"
find third_party/rpi-firmware -type f ! -name COMMIT -exec cp {} "$STAGE/" \;
cp "$K" "$STAGE/"
find "$STAGE/gilius" -mindepth 1 ! -name PUT_GAMES_HERE.txt -exec rm -rf {} +

OUT="$ROOT/dist/gilius-$VERSION-sd.zip"
rm -f "$OUT"
(cd "$STAGE" && zip -qrX "$OUT" .)
echo "written $OUT"
unzip -l "$OUT" | tail -n +4 | head -n -2 | awk '{print "  " $4}'
