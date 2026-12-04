gilius 1.1 - SEGA Mega Drive for Raspberry Pi 1 and Zero
========================================================

Gilius turns your trusty old Raspberry Pi 1 or Zero into an NTSC SEGA
Mega Drive / Genesis, with HDMI or composite video output and responsive
controls that closely match the original hardware, thanks to its beam
racing implementation. It runs in a bare-metal environment and includes
a few modern conveniences, such as save states (one per game, to keep it
challenging), turbo buttons, a choice between the Model 1 and Model 2
sound chips, and an option to raise the sprite limit.


WHAT YOU NEED
-------------

- Raspberry Pi 1 (Model A, A+, B or B+), Pi Zero or Zero W
- a CRT TV (composite) or an HDMI TV or monitor
- a FAT32-formatted SD card
- one or two USB controllers


SET-UP
------

1. Copy everything to a FAT32-formatted SD card.
2. Put your ROMs in the gilius folder: .md, .bin, .gen, .smd or .zip.
   Only NTSC Mega Drive / Genesis games are supported.
3. Connect your TV to the composite jack, plug in one or two USB
   controllers, and power on.

Pi Zero / Zero W: HDMI only; connect the controllers with a USB OTG
adapter (and a hub for two). For HDMI on the Pi 1, see below.

To update, copy the contents of the new version (excluding the 'gilius'
folder) to your SD card.


CONTROLS
--------

The first time you connect a new controller, you'll be asked to map
buttons A, B, C, X, Y and Z, followed by SELECT and START. Directional
controls are configured automatically.

  SELECT, short       MODE button
  SELECT, 1 second    menu
  SELECT + A          screenshot
  SELECT + B          lazy finger (turbo buttons)
  SELECT + C          status line: FPS, CPU, BEAM (racing) or VSYNC
  SELECT + X          credits

In the game list, A or START starts the game and SELECT opens OPTIONS.


MENU
----

  SAVE STATE, LOAD STATE        one per game
  OPTIONS                       SOUND, PAD, SCANLINES (HDMI),
                                SPRITE LIMIT, CONTROLS, POWER OFF
  RESET, GAME LIST, POWER OFF

  SOUND         MODEL 1: the YM2612 chip, with the distortion and
                low-pass filter found in the first revision of the console.
                MODEL 2: the cleaner YM3438 chip.
  PAD           6 or 3 buttons (some games require a 3-button pad).
  SCANLINES     ON or OFF, HDMI only.
  SPRITE LIMIT  ON: 20 sprites per line, as the console.
                OFF: fewer missing sprites.


FILES (in gilius)
-----------------

  gilius.cfg    configuration
  pads.cfg      button mappings for each controller model
  LAST.TXT      last game played
  saves/        battery saves (.srm) and save states (.sta)
  shots/        screenshots (<game>_NNN.png, 320x224)
  LOG.TXT       log file


HDMI ON RASPBERRY PI 1
----------------------

Gilius is designed to be enjoyed on a CRT display via composite video,
but it can also be used with an HDMI monitor. To enable HDMI output on
the Pi 1, add a '#' before "include composite.txt" and remove the '#'
from "include hdmi.txt". These two options are mutually exclusive.
HDMI runs at 1080p, with the picture four times its size (720p is an
option in hdmi.txt).


TROUBLESHOOTING
---------------

No picture (Pi 1): check the two include lines in config.txt (one should
be uncommented).

The Pi 1 runs at 1000 MHz (overclocked, config.txt): a heatsink is
important. If it freezes or restarts, put a '#' in front of the
overclocking lines.

Gilius polls pads every 1 ms. If a cheap pad can't keep up (missed or
repeated buttons), add usbpoll=500 to gilius/gilius.cfg; if that's not
enough, try usbpoll=250 or usbpoll=native.


CREDITS
-------

Gilius is a human-led, vibe-coded experiment by A. Scanderebech.

Built on:
  PicoDrive      notaz, irixxxx
  Cyclone        Dave, notaz (68000)
  DrZ80          Reesy, Flubba (Z80)
  MAME           Tatsuyuki Satoh (FM sound)
  Circle         Rene Stange
  ZX Origins     Damien Guard (fonts)

SEGA, MEGA DRIVE and GENESIS are SEGA trademarks.
