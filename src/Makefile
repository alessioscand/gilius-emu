#
# gilius - the kernel for the Raspberry Pi 1 (build.sh runs it)
#
CIRCLEHOME = ../circle
CORE	= ../core/picodrive
COREOUT	= ../build/core

OBJS	= main.o kernel.o menus.o game.o emu.o race.o raster.o video.o scanlines.o audio.o \
	  input.o ui.o sys.o font_yousquared.o font_cyberwire.o font_lander.o

LIBS	= $(COREOUT)/libpico.a \
	  $(CIRCLEHOME)/addon/fatfs/libfatfs.a \
	  $(CIRCLEHOME)/addon/SDCard/libsdcard.a \
	  $(CIRCLEHOME)/lib/usb/libusb.a \
	  $(CIRCLEHOME)/lib/input/libinput.a \
	  $(CIRCLEHOME)/lib/sound/libsound.a \
	  $(CIRCLEHOME)/lib/fs/libfs.a \
	  $(CIRCLEHOME)/lib/libcircle.a

EXTRAINCLUDE = -I $(CORE) -I $(CIRCLEHOME)/addon
C_STANDARD = -std=gnu11
OPTIMIZE = -O2
DEFINE += -DNDEBUG
CFLAGS += -Wextra -Wno-unused-parameter

include $(CIRCLEHOME)/Rules.mk

# fopen with big buffers (sys.c)
LDFLAGS += --wrap=fopen

# newlib (its system calls are in sys.c) and the maths library
EXTRALIBS += "$(shell $(CC) $(ARCH) -print-file-name=libm.a)" \
	     "$(shell $(CC) $(ARCH) -print-file-name=libc.a)"

# PicoDrive's headers as the core wants them
emu.o: CFLAGS += -w -DEMU_C68K -D_USE_DRZ80 -Wno-incompatible-pointer-types

-include $(DEPS)
