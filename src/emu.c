/*
 * gilius - PicoDrive wrapper (see emu.h) and platform stubs
 */
#include "emu.h"
#include "project.h"
#include <pico/pico_int.h>
#include <pico/memory.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CARTHW_CFG	PROJECT_DIR "/carthw.cfg"	// absent: built-in table

static int16_t s_Mix[4096];			// a frame, stereo
static int16_t s_Sound[4096];			// copy: the core clears s_Mix
static unsigned s_nSound;
static TEmuRow *s_pBegin, *s_pEnd;
static char s_Sram[160];
static TEmuPads *s_pWantPads;

static void WriteSound (int nBytes)
{
	s_nSound = (unsigned) nBytes / 4;
	memcpy (s_Sound, s_Mix, (size_t) nBytes);
}

// FM and PSG every 32 lines: less work in the vblank (pads to picture)
static void LineHook (void)
{
	if ((Pico.m.scanline & 31) == 31 && Pico.m.scanline < 224)
	{
		const int nCycles = cycles_68k_to_z80 (Pico.t.m68c_aim - Pico.t.m68c_frame_start);
		PsndDoFM (nCycles);
		PsndDoPSG (nCycles);
	}
}

// pads read when the game reads ports 1 or 2
static void PadPort (u32 a)
{
	if (s_pWantPads && (a & 0xffe0) == 0 && ((a >> 1) & 0xf) - 1u < 2u)
	{
		TEmuPads *pPads = s_pWantPads;
		s_pWantPads = NULL;
		pPads ();
	}
}

// handlers we replace at 0xa1xxxx: PicoDrive's, or a mapper's
static cpu68k_read_f *s_pIoRead8, *s_pIoRead16;

static u32 IoRead8 (u32 a)
{
	PadPort (a);
	return s_pIoRead8 (a);
}

static u32 IoRead16 (u32 a)
{
	PadPort (a);
	return s_pIoRead16 (a);
}

// map entry -> handler; not a handler: the I/O one
static cpu68k_read_f *IoHandler (const uptr *pMap, cpu68k_read_f *pOurs, cpu68k_read_f *pDefault)
{
	const uptr v = pMap[0xa10000 >> M68K_MEM_SHIFT];
	cpu68k_read_f *pFunc = map_flag_set (v) ? (cpu68k_read_f *) (v << 1) : pDefault;
	return pFunc == pOurs ? pDefault : pFunc;
}

static int ScanBegin (unsigned int y)
{
	s_pBegin (y);
	return 0;
}

static int ScanEnd (unsigned int y)
{
	s_pEnd (y);
	return 0;
}

void emu_init (int nSoundRate)
{
	PicoIn.opt = POPT_EN_STEREO | POPT_EN_FM | POPT_EN_PSG | POPT_EN_Z80
		   | POPT_ACC_SPRITES | POPT_DIS_32C_BORDER | POPT_EN_SOFTSCALE;
	PicoIn.filter = 1;			// H32 widened to 320
	PicoIn.sndRate = nSoundRate;
	PicoIn.autoRgnOrder = 0x014;		// NTSC: USA, then Japan
	PicoInit ();
	PicoDrawSetOutFormat (PDF_RGB555, 0);	// RGB565
	PicoIn.sndOut = s_Mix;
	PicoIn.writeSound = WriteSound;
}

int emu_load (const char *pPath, const char *pSram)
{
	PicoIn.regionOverride = 0;
	enum media_type_e nType = PicoLoadMedia (pPath, NULL, 0, CARTHW_CFG, NULL, NULL, NULL);
	if (nType != PM_MD_CART || (PicoIn.AHW & (PAHW_MCD | PAHW_32X | PAHW_8BIT | PAHW_PICO)))
	{
		if (nType > 0)
		{
			PicoCartUnload ();
		}
		return -1;
	}
	if (Pico.m.pal)
	{
		// PAL cartridge: run as NTSC
		PicoIn.regionOverride = 4;
		PicoReset ();
	}
	PicoLoopPrepare ();
	PsndRerate (0);
	if (PicoLineHook == NULL)
	{
		PicoLineHook = LineHook;		// unless SVP's
	}
	s_pIoRead8 = IoHandler (m68k_read8_map, IoRead8, PicoRead8_io);		// chain, keep mappers
	s_pIoRead16 = IoHandler (m68k_read16_map, IoRead16, PicoRead16_io);
	cpu68k_map_set (m68k_read8_map, 0xa10000, 0xa1ffff, IoRead8, 1);
	cpu68k_map_set (m68k_read16_map, 0xa10000, 0xa1ffff, IoRead16, 1);

	strncpy (s_Sram, pSram, sizeof s_Sram - 1);
	s_Sram[sizeof s_Sram - 1] = '\0';
	FILE *f;
	if (Pico.sv.data != NULL && Pico.sv.size > 0 && (f = fopen (s_Sram, "rb")) != NULL)
	{
		fread (Pico.sv.data, 1, Pico.sv.size, f);
		fclose (f);
	}
	Pico.sv.changed = 0;
	return 0;
}

void emu_unload (void)
{
	emu_save_sram ();
	PicoCartUnload ();
}

void emu_set_model (int nModel)
{
	PicoIn.opt &= ~(POPT_FM_YM2612 | POPT_EN_SNDFILTER);
	if (nModel == 1)
	{
		PicoIn.opt |= POPT_FM_YM2612 | POPT_EN_SNDFILTER;	// ladder effect
		PicoIn.sndFilterAlpha = 60 * 0x10000 / 100;		// board low-pass
	}
	if (PicoGameLoaded)
	{
		PsndRerate (1);
	}
}

void emu_set_six_buttons (int bSix)
{
	const enum input_device nPad = bSix ? PICO_INPUT_PAD_6BTN : PICO_INPUT_PAD_3BTN;
	PicoSetInputDevice (0, nPad);
	PicoSetInputDevice (1, nPad);
}

void emu_set_sprite_limit (int bOn)
{
	if (bOn)
	{
		PicoIn.opt &= ~POPT_DIS_SPRITE_LIM;
	}
	else
	{
		PicoIn.opt |= POPT_DIS_SPRITE_LIM;
	}
}

void emu_set_sound_rate (int nRate)
{
	PicoIn.sndRate = nRate;
	if (PicoGameLoaded)
	{
		PsndRerate (1);
	}
}

void emu_set_pads (uint16_t nPad1, uint16_t nPad2)
{
	PicoIn.pad[0] = PicoIn.padInt[0] = nPad1;	// now, not at the vblank
	PicoIn.pad[1] = PicoIn.padInt[1] = nPad2;
}

void emu_want_pads (TEmuPads *pPads)
{
	s_pWantPads = pPads;
}

void emu_set_output (uint16_t *pPage, unsigned nPitch)
{
	PicoDrawSetOutBuf (pPage, (int) nPitch * 2);
}

void emu_set_hooks (TEmuRow *pBegin, TEmuRow *pEnd)
{
	s_pBegin = pBegin;
	s_pEnd = pEnd;
	PicoDrawSetCallbacks (pBegin ? ScanBegin : NULL, pEnd ? ScanEnd : NULL);
}

void emu_frame (void)
{
	PicoFrame ();
}

void emu_reset (void)
{
	PicoReset ();
}

const int16_t *emu_sound (unsigned *pFrames)
{
	*pFrames = s_nSound;
	s_nSound = 0;
	return s_Sound;
}

int emu_save_state (const char *pPath)
{
	return PicoState (pPath, 1);
}

int emu_load_state (const char *pPath)
{
	return PicoState (pPath, 0);
}

void emu_save_sram (void)
{
	FILE *f;
	if (Pico.sv.data == NULL || !Pico.sv.changed || (f = fopen (s_Sram, "wb")) == NULL)
	{
		return;
	}
	fwrite (Pico.sv.data, 1, Pico.sv.size, f);
	fclose (f);
	Pico.sv.changed = 0;
}

// ---- platform stubs

void *plat_mmap (unsigned long addr, size_t size, int need_exec, int is_fixed)
{
	(void) addr; (void) need_exec; (void) is_fixed;
	return malloc (size);
}

void *plat_mremap (void *ptr, size_t oldsize, size_t newsize)
{
	(void) oldsize;
	return realloc (ptr, newsize);
}

void plat_munmap (void *ptr, size_t size)
{
	(void) size;
	free (ptr);
}

void emu_video_mode_change (int start_line, int line_count, int start_col, int col_count)
{
	(void) start_line; (void) line_count; (void) start_col; (void) col_count;
}

void lprintf (const char *fmt, ...)
{
	(void) fmt;
}

// no Mega-CD, no 32X
void emu_32x_startup (void) {}
int mp3_get_bitrate (void *f, int size) { (void) f; (void) size; return -1; }
void mp3_start_play (void *f, int pos) { (void) f; (void) pos; }
void mp3_update (s32 *buffer, int length, int stereo) { (void) buffer; (void) length; (void) stereo; }
int ogg_get_length (void *f) { (void) f; return -1; }
void ogg_start_play (void *f, int pos) { (void) f; (void) pos; }
void ogg_stop_play (void) {}
void ogg_update (s32 *buffer, int length, int stereo) { (void) buffer; (void) length; (void) stereo; }
