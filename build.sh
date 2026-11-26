#!/bin/bash
# gilius build: ./build.sh [setup|1|qemu]
#   setup: the toolchain (xPack arm-none-eabi 14.2.1) in toolchain/, Circle
#          Step51.1.1 in circle/ and circle-qemu/ with patches/*.py, its
#          libraries built
#   1:     build/rpi1/kernel.img for the Raspberry Pi 1 (and Zero)
#   qemu:  build/qemu/kernel.img for qemu-system-arm -M raspi0, the USB
#          keyboard as a pad (PROJECT_FAKEPAD); not for real hardware
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
TARGET="${1:-1}"
PREFIX="$ROOT/toolchain/xpack-arm-none-eabi-gcc-14.2.1-1.1/bin/arm-none-eabi-"
CIRCLE_TAG=Step51.1.1
CIRCLE_LIBS="lib lib/usb lib/input lib/fs lib/sound addon/SDCard addon/fatfs"

if [ "$TARGET" = "setup" ]; then
	if [ ! -x "${PREFIX}gcc" ]; then
		mkdir -p "$ROOT/toolchain"
		curl -sSL https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v14.2.1-1.1/xpack-arm-none-eabi-gcc-14.2.1-1.1-linux-x64.tar.gz \
			| tar xz -C "$ROOT/toolchain"
	fi
	for C in circle circle-qemu; do
		[ -d "$ROOT/$C" ] && continue
		git clone -q --depth 1 --branch $CIRCLE_TAG https://github.com/rsta2/circle "$ROOT/$C"
		for P in "$ROOT"/patches/*.py; do python3 "$P" "$ROOT/$C"; done
		{
			echo "AARCH = 32"
			echo "RASPPI = 1"
			echo "PREFIX = $PREFIX"
			echo "STDLIB_SUPPORT = 1"
			echo "DEFINE += -DKERNEL_MAX_SIZE=0x800000"
			[ "$C" = circle ] && echo "DEFINE += -DUSE_USB_FIQ"	# QEMU has no FIQ USB
		} > "$ROOT/$C/Config.mk"
		for L in $CIRCLE_LIBS; do make -C "$ROOT/$C/$L" -j16 >/dev/null; done
	done
	exit 0
fi

make -C "$ROOT/core" -j16 PREFIX="$PREFIX" OUT="$ROOT/build/core"

B="$ROOT/build/rpi$TARGET"
CIRCLE="$ROOT/circle"
if [ "$TARGET" = "qemu" ]; then
	B="$ROOT/build/qemu"
	CIRCLE="$ROOT/circle-qemu"
fi
mkdir -p "$B"
find "$B" -maxdepth 1 -type f \( -name '*.c' -o -name '*.cpp' -o -name '*.h' -o -name Makefile \) -delete
for D in "$B"/*.d; do			# a source or header of ours gone: rebuild it
	[ -e "$D" ] || continue
	N=$(basename "$D" .d)
	GONE=0
	[ -e "$ROOT/src/$N.c" ] || [ -e "$ROOT/src/$N.cpp" ] || GONE=1
	for H in $(tr ' \\:' '\n\n\n' < "$D" | grep -x '[A-Za-z0-9_]*\.h'); do
		[ -e "$ROOT/src/$H" ] || GONE=1
	done
	[ $GONE = 0 ] || rm -f "$B/$N.o" "$D"
done
cp "$ROOT"/src/*.c "$ROOT"/src/*.cpp "$ROOT"/src/*.h "$ROOT/src/Makefile" "$B"/
sed -i "s|^CIRCLEHOME = .*|CIRCLEHOME = $CIRCLE|; s|^CORE	= .*|CORE	= $ROOT/core/picodrive|; s|^COREOUT	= .*|COREOUT	= $ROOT/build/core|" "$B/Makefile"
[ "$TARGET" = "qemu" ] && echo "DEFINE += -DPROJECT_FAKEPAD -DPROJECT_QEMU" >> "$B/Makefile"
make -C "$B" -j16
ls -la "$B/kernel.img"
