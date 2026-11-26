#!/usr/bin/env python3
# gilius: Circle's HDMI sound on the Pi 1-3 takes the pixel clock as PLLH
# / 10, without the PLLH_PIX channel divider. The firmware uses it in the
# low modes (480p: PLLH cannot go down to 270 MHz), so the audio clock
# (CTS) came out a few times too high and the monitor kept silent.
# Usage: circle-hdmi-pixdiv.py <circle dir>
import sys
p = sys.argv[1] + '/lib/sound/hdmisoundbasedevice.cpp'
s = open(p).read()
if 'A2W_PLLH_PIX_DIV' in s:
	sys.exit(0)
old = """	rate /= PLLH_PIX_FIXED_DIVIDER;

	return rate;"""
new = """	rate /= PLLH_PIX_FIXED_DIVIDER;

	u32 pixdiv = read32 (A2W_PLLH_PIX_DIV) & 0xFF;		// gilius
	if (pixdiv > 1 && rate / pixdiv >= 25000000)		// HDMI's lowest
	{
		rate /= pixdiv;
	}

	return rate;"""
assert old in s
s = s.replace(old, new)
s = s.replace("#define PLLH_PIX_FIXED_DIVIDER		10UL\n",
	      "#define PLLH_PIX_FIXED_DIVIDER		10UL\n#define A2W_PLLH_PIX_DIV		(ARM_CM_BASE + 0x1560)\n")
open(p, 'w').write(s)
