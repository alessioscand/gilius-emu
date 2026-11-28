/*
 * gilius - PicoDrive wrapper (C, as the core): load, frame, states, saves.
 * Lines drawn into the given page; row hooks around each.
 */
#ifndef EMU_H
#define EMU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// pad bits: MXYZ SACB RLDU
#define MD_UP		0x001
#define MD_DOWN		0x002
#define MD_LEFT		0x004
#define MD_RIGHT	0x008
#define MD_B		0x010
#define MD_C		0x020
#define MD_A		0x040
#define MD_START	0x080
#define MD_Z		0x100
#define MD_Y		0x200
#define MD_X		0x400
#define MD_MODE		0x800

// before / after framebuffer row y
typedef void TEmuRow (unsigned y);
typedef void TEmuPads (void);

void emu_init (int nSoundRate);
// ROM (.md .bin .gen .smd, .zip): 0 = ok; cartridge save in pSram
int emu_load (const char *pPath, const char *pSram);
void emu_unload (void);

// model 1: YM2612 + low-pass; 2: YM3438
void emu_set_model (int nModel);
void emu_set_six_buttons (int bSix);
// on: at most 20 sprites a line, as the console; off: 27
void emu_set_sprite_limit (int bOn);
void emu_set_sound_rate (int nRate);		// per second at 60 fps

void emu_set_pads (uint16_t nPad1, uint16_t nPad2);
// once, when the game next reads a pad port
void emu_want_pads (TEmuPads *pPads);
void emu_set_output (uint16_t *pPage, unsigned nPitch);	// 240-row page
void emu_set_hooks (TEmuRow *pBegin, TEmuRow *pEnd);
void emu_frame (void);
void emu_reset (void);

const int16_t *emu_sound (unsigned *pFrames);	// last frame, stereo

int emu_save_state (const char *pPath);		// 0 = ok
int emu_load_state (const char *pPath);
void emu_save_sram (void);			// if it changed

#ifdef __cplusplus
}
#endif

#endif
