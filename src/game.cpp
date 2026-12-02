/*
 * gilius - game loop: one emulated frame per TV frame, raced against the
 * beam (race.h); else back page + flip at vsync. In-game menu, overlay.
 */
#include "kernel.h"
#include "emu.h"
#include "race.h"
#include <pico/pico.h>

static CKernel	*s_pKernel;
static CRace	*s_pRace;
static CVideo	*s_pVideo;
static boolean	 s_bRacing;
static boolean	 s_bPadsRead;			// this frame
static boolean	 s_bIdled;			// Housekeeping done, this frame
static s16	 s_Sound[2 * 1024];		// last frame, played in Housekeeping
static unsigned	 s_nSound;

// overlay (status, toasts): copied into each row after PicoDrive; 0 = clear
static u16	 s_Over[GAME_H][GAME_W];
static boolean	 s_bOverRow[GAME_H];
static u16	 s_nOverX0[GAME_H], s_nOverX1[GAME_H];	// panel span; none: per pixel
static u16	*s_pPage;			// page PicoDrive draws in
static unsigned	 s_nPitch;

// overlay, in the title safe area (framebuffer x 40-320, y 24-216)
#define STATUS_X	(44 - GAME_X)
#define STATUS_Y	(204 - GAME_Y)
#define STATUS_W	216			// to "BEAM 10 MS"
#define TOAST_Y		(28 - GAME_Y)
#define TOAST_RIGHT	(316 - GAME_X)
#define OV_SHADOW	0x0021
#define OV_PANEL	0x00A3			// menu petrol 0x05161A, RGB565
#define OV_ROWS		12			// 2 + 8 + 2
#define OV_PAD		3			// panel beyond text, px

#define TOAST_FRAMES	90
#define MENU_HOLD	FPS			// Select alone: menu
#define MODE_FRAMES	6			// Select tap: MODE
#define LAZY_MASK	3			// lazy finger: 2 on, 2 off
#define HOUSE_POLL	30			// frames per USB check
#define ERROR_FRAMES	(3 * FPS)

// ---- hooks -------------------------------------------------------------------

static void Idle (void)
{
	s_bIdled = TRUE;
	s_pKernel->Housekeeping ();
}

// game reads the pads: vblank, else after the frame
static void PadsNow (void)
{
	s_pKernel->ReadPads ();
	if (s_bRacing) s_pRace->PadsRead ();
}

static void RowBegin (unsigned y)
{
	if (s_bRacing) s_pRace->RowBegin (y);
	s_pVideo->PollScanlines ();
}

static void RowEnd (unsigned y)
{
	const unsigned r = y - GAME_Y;
	if (r < GAME_H && s_bOverRow[r])
	{
		u16 *pDst = s_pPage + y * s_nPitch + GAME_X;
		const u16 *pSrc = s_Over[r];
		const unsigned x0 = s_nOverX0[r], x1 = s_nOverX1[r];
		if (x0 < x1)
		{
			memcpy (pDst + x0, pSrc + x0, (x1 - x0) * 2);	// one block
		}
		else
		{
			for (unsigned x = 0; x < GAME_W; x++)
			{
				if (pSrc[x]) pDst[x] = pSrc[x];
			}
		}
	}
	if (s_bRacing && s_pRace->RowEnd (y))
	{
		emu_want_pads (PadsNow);	// vblank starts
	}
}

// ---- overlay -----------------------------------------------------------------

static void OverClear (unsigned y0, unsigned nRows)
{
	for (unsigned y = y0; y < y0 + nRows; y++)
	{
		memset (s_Over[y], 0, sizeof s_Over[y]);
		s_bOverRow[y] = FALSE;
		s_nOverX0[y] = s_nOverX1[y] = 0;
	}
}

// petrol panel under a text line
static void OverPanel (int x0, int x1, unsigned y)
{
	x0 = x0 < OV_PAD ? 0 : x0 - OV_PAD;
	x1 = x1 + OV_PAD > GAME_W ? GAME_W : x1 + OV_PAD;
	for (unsigned py = y - 2; py < y - 2 + OV_ROWS; py++)
	{
		for (int px = x0; px < x1; px++) s_Over[py][px] = OV_PANEL;
		s_bOverRow[py] = TRUE;
		s_nOverX0[py] = (u16) x0;
		s_nOverX1[py] = (u16) x1;
	}
}

// 8x8, shadowed; x < 0: right-aligned at -x
static void OverText (int x, unsigned y, const char *s, u32 c, boolean bPanel = FALSE)
{
	const unsigned char (*pFont)[8] = CUI::InfoFont ();
	const int nW = (int) strlen (s) * 8;
	if (x < 0) x = -x - nW;
	if (bPanel) OverPanel (x, x + nW, y);
	const u16 nColor = Rgb565 (c);
	for (int pass = 0; pass < 2; pass++)		// shadow, then text
	{
		for (unsigned i = 0; s[i]; i++)
		{
			unsigned ch = (unsigned char) s[i];
			if (ch < 32 || ch >= 128) ch = '?';
			for (unsigned r = 0; r < 8; r++)
			{
				for (unsigned k = 0; k < 8; k++)
				{
					if (!(pFont[ch - 32][r] & (0x80 >> k))) continue;
					const int px = x + (int) (i * 8 + k) + (pass ? 0 : 1);
					const unsigned py = y + r + (pass ? 0 : 1);
					if (px >= 0 && px < GAME_W && py < GAME_H)
					{
						s_Over[py][px] = pass ? nColor : OV_SHADOW;
						s_bOverRow[py] = TRUE;
						if (px < s_nOverX0[py] || px >= s_nOverX1[py])
						{
							s_nOverX0[py] = s_nOverX1[py] = 0;	// off the panel
						}
					}
				}
			}
		}
	}
}

void CKernel::ShowToast (const char *pText)
{
	OverClear (TOAST_Y - 2, OV_ROWS);
	OverText (-TOAST_RIGHT, TOAST_Y, pText, UI_WHITE, TRUE);
	m_Play.nToast = TOAST_FRAMES;
}

// ---- screenshot ----------------------------------------------------------------

// zlib's, already in the core: tables, not bit by bit
extern "C" unsigned long crc32 (unsigned long, const unsigned char *, unsigned);
extern "C" unsigned long adler32 (unsigned long, const unsigned char *, unsigned);

static u8 s_Png[8 + 25 + 12 + 2 + (GAME_W * 3 + 1 + 5) * GAME_H + 4 + 12 + 12];

static u8 *Be32 (u8 *p, u32 n)
{
	p[0] = (u8) (n >> 24); p[1] = (u8) (n >> 16); p[2] = (u8) (n >> 8); p[3] = (u8) n;
	return p + 4;
}

// chunk: length, type and data already at p, CRC after; returns its end
static u8 *Chunk (u8 *p, u32 nLen)
{
	Be32 (p, nLen);
	return Be32 (p + 8 + nLen, (u32) crc32 (0, p + 4, nLen + 4));
}

// Select+A: the shown picture (320x224) as gilius/shots/<game>_NNN.png,
// uncompressed (stored deflate blocks, a row each)
boolean CKernel::SaveShot (void)
{
	if (m_nLoaded < 0)
	{
		return FALSE;
	}
	char Base[80];
	snprintf (Base, sizeof Base, "%s", m_pGames[m_nLoaded].File);
	char *pDot = strrchr (Base, '.');
	if (pDot)
	{
		*pDot = '\0';
	}
	char Path[160];
	FILINFO Info;
	do
	{
		if (++m_Play.nShots > 999)
		{
			return FALSE;
		}
		snprintf (Path, sizeof Path, SHOT_DIR "/%s_%03u.png", Base, m_Play.nShots);
	}
	while (f_stat (Path, &Info) == FR_OK);

	static const u8 Sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
	const unsigned nRow = GAME_W * 3 + 1;
	u8 *p = s_Png;
	memcpy (p, Sig, 8); p += 8;
	u8 *c = p;
	memcpy (c + 4, "IHDR", 4);
	Be32 (Be32 (c + 8, GAME_W), GAME_H);
	c[16] = 8; c[17] = 2; c[18] = c[19] = c[20] = 0;	// 8 bits, RGB
	p = Chunk (c, 13);
	c = p;
	memcpy (c + 4, "IDAT", 4);
	u8 *d = c + 8;
	*d++ = 0x78; *d++ = 0x01;			// zlib, no compression
	u32 a = 1;					// Adler-32
	const u16 *pPage = m_Video.Shown () + GAME_Y * s_nPitch + GAME_X;
	for (unsigned y = 0; y < GAME_H; y++)
	{
		*d++ = y == GAME_H - 1;			// last block
		*d++ = (u8) nRow; *d++ = (u8) (nRow >> 8);
		*d++ = (u8) ~nRow; *d++ = (u8) (~nRow >> 8);
		u8 *r = d;
		*d++ = 0;				// filter: none
		const u16 *s = pPage + y * s_nPitch;
		for (unsigned x = 0; x < GAME_W; x++)
		{
			const u32 c565 = s[x];
			const u32 R = c565 >> 11, G = (c565 >> 5) & 63, B = c565 & 31;
			*d++ = (u8) (R << 3 | R >> 2);
			*d++ = (u8) (G << 2 | G >> 4);
			*d++ = (u8) (B << 3 | B >> 2);
		}
		a = (u32) adler32 (a, r, (unsigned) (d - r));
	}
	d = Be32 (d, a);
	p = Chunk (c, (u32) (d - (c + 8)));
	memcpy (p + 4, "IEND", 4);
	p = Chunk (p, 0);

	FIL File;
	boolean bOK = FALSE;
	if (f_open (&File, Path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK)
	{
		const UINT n = (UINT) (p - s_Png);
		UINT nDone = 0;
		bOK = f_write (&File, s_Png, n, &nDone) == FR_OK && nDone == n;
		f_close (&File);
	}
	Log ("Screenshot %s: %s", Path + sizeof SHOT_DIR, bOK ? "saved" : "FAILED");
	return bOK;
}

// ---- once a frame, between frames --------------------------------------------

void CKernel::Housekeeping (void)
{
	m_Audio.Write (s_Sound, s_nSound);	// one frame late: off the pads' path
	s_nSound = 0;
	m_Video.KeepScanlines ();		// a few reads if on
	UpdateStatus (CTimer::GetClockTicks ());
	if (++m_Play.nHouse % HOUSE_POLL == 0)
	{
		m_pInput->UpdateDevices ();
	}
}

// per second: FPS, CPU (time not waiting for the beam), pads to picture
void CKernel::UpdateStatus (unsigned nNow)
{
	TPlay &P = m_Play;
	P.nFrames++;
	if (P.nToast && --P.nToast == 0)
	{
		OverClear (TOAST_Y - 2, OV_ROWS);
	}
	if (nNow - P.nSecond < 1000000)
	{
		return;
	}
	const unsigned nSpan = nNow - P.nSecond;
	CRace::TStats S;
	m_Race.TakeStats (&S);
	const unsigned nWait = m_Race.TakeWaitUs ();
	const unsigned nBusy = s_bRacing ? (nSpan > nWait ? nSpan - nWait : 0) : P.nWorkSum;
	const unsigned nLoad = nBusy / (nSpan / 100);
	const unsigned nFps = (P.nFrames * 1000000 + nSpan / 2) / nSpan;
	if (P.bStatus)
	{
		DrawStatus (nFps, nLoad, S);
	}
	// LOG.TXT: a line a minute; every second if late or skipped
	P.nMinLoad = nLoad > P.nMinLoad ? nLoad : P.nMinLoad;
	P.nMinLate += S.nLateFrames;
	P.nMinSkips += S.nSkips;
	if (S.nLateFrames || S.nSkips || ++P.nMinute == 60)
	{
		Log ("  %u fps, CPU %u%% (peak %u%%), late %u (row %u by %u us), skipped %u,"
		     " pads to picture %u us (budget %u), idle %u us, sound queue %u",
		     nFps, nLoad, P.nMinLoad, P.nMinLate,
		     S.nLateRow, S.nLateUs, P.nMinSkips, S.nPadsUs, S.nBudgetUs, S.nIdleUs,
		     m_Audio.GetQueued ());
		P.nMinute = P.nMinLoad = P.nMinLate = P.nMinSkips = 0;
	}
	P.nFrames = P.nWorkSum = 0;
	P.nSecond = nNow;
}

// "60 FPS  CPU 30%  BEAM 4 MS" (yellow: late rows) or VSYNC
void CKernel::DrawStatus (unsigned nFps, unsigned nLoad, const CRace::TStats &S)
{
	char Line[48];
	OverClear (STATUS_Y - 2, OV_ROWS);
	OverPanel (STATUS_X, STATUS_X + STATUS_W, STATUS_Y);
	snprintf (Line, sizeof Line, "%u FPS", nFps);
	OverText (STATUS_X, STATUS_Y, Line, S.nSkips ? UI_WARN : UI_WHITE);
	snprintf (Line, sizeof Line, "CPU %u%%", nLoad);
	OverText (STATUS_X + 64, STATUS_Y, Line, nLoad > 90 ? UI_ERR : nLoad > 75 ? UI_WARN : UI_OK);
	if (s_bRacing)
	{
		snprintf (Line, sizeof Line, "BEAM %u MS", (S.nPadsUs + 500) / 1000);
		OverText (STATUS_X + 136, STATUS_Y, Line, S.nLateFrames ? UI_WARN : UI_OK);
	}
	else
	{
		OverText (STATUS_X + 136, STATUS_Y, "VSYNC", UI_WARN);
	}
}

// ---- pads --------------------------------------------------------------------

// pads -> PicoDrive; Select combos eat the buttons
void CKernel::ReadPads (void)
{
	TPlay &P = m_Play;
	s_bPadsRead = TRUE;
	u16 Pad[2] = {0, 0};
	for (unsigned p = 0; p < 2; p++)
	{
		const u32 n = m_pInput->Get (p);
		if (P.nPrev[p] == ~0u)
		{
			if (n == 0) P.nPrev[p] = 0;	// held from the menus
			continue;
		}
		SelectCombos (p, n, n & ~P.nPrev[p]);
		P.nPrev[p] = n;
		if (!(n & BTN_SELECT))
		{
			Pad[p] = PadBits (p, n);
		}
	}
	for (unsigned p = 0; p < 2; p++)
	{
		if (P.nMode[p])
		{
			Pad[p] |= MD_MODE;
			P.nMode[p]--;
		}
	}
	if (P.bOpenMenu || P.bOpenCredits)
	{
		Pad[0] = Pad[1] = 0;
	}
	emu_set_pads (Pad[0], Pad[1]);
}

// Select + A screenshot, + B lazy finger, + C status, + X credits; held alone: menu;
// tapped: MODE. Esc: menu
void CKernel::SelectCombos (unsigned p, u32 n, u32 nNew)
{
	TPlay &P = m_Play;
	if (n & BTN_SELECT)
	{
		if (nNew & (BTN_A | BTN_B | BTN_C | BTN_X | BTN_Y | BTN_Z | BTN_START))
		{
			P.bSelectCombo[p] = TRUE;
		}
		if (nNew & BTN_A)
		{
			P.bShot = TRUE;
		}
		if (nNew & BTN_B)
		{
			P.bLazy[p] = !P.bLazy[p];
			char Line[24];
			snprintf (Line, sizeof Line, "LAZY FINGER P%u %s", p + 1, P.bLazy[p] ? "ON" : "OFF");
			ShowToast (Line);
		}
		if (nNew & BTN_C)
		{
			P.bStatus = !P.bStatus;
			OverClear (STATUS_Y - 2, OV_ROWS);
		}
		if (nNew & BTN_X)
		{
			P.bOpenCredits = TRUE;
		}
		if (!P.bSelectCombo[p] && ++P.nSelectHeld[p] >= MENU_HOLD)
		{
			P.bOpenMenu = TRUE;
			P.bSelectCombo[p] = TRUE;
		}
	}
	else
	{
		if ((P.nPrev[p] & BTN_SELECT) && !P.bSelectCombo[p])
		{
			P.nMode[p] = MODE_FRAMES;
		}
		P.bSelectCombo[p] = FALSE;
		P.nSelectHeld[p] = 0;
	}
	if (nNew & BTN_MENU)
	{
		P.bOpenMenu = TRUE;
	}
}

// lazy finger: held buttons repeat; opposite directions cancel out
u16 CKernel::PadBits (unsigned p, u32 n)
{
	static const u32 Btn[6] = {BTN_A, BTN_B, BTN_C, BTN_X, BTN_Y, BTN_Z};
	static const u16 Md[6] = {MD_A, MD_B, MD_C, MD_X, MD_Y, MD_Z};
	u16 m = 0;
	if (n & BTN_UP)		m |= MD_UP;
	if (n & BTN_DOWN)	m |= MD_DOWN;
	if (n & BTN_LEFT)	m |= MD_LEFT;
	if (n & BTN_RIGHT)	m |= MD_RIGHT;
	if ((m & (MD_UP | MD_DOWN)) == (MD_UP | MD_DOWN)) m &= (u16) ~(MD_UP | MD_DOWN);
	if ((m & (MD_LEFT | MD_RIGHT)) == (MD_LEFT | MD_RIGHT)) m &= (u16) ~(MD_LEFT | MD_RIGHT);
	if (n & BTN_START)	m |= MD_START;
	for (unsigned b = 0; b < 6; b++)
	{
		if (!(n & Btn[b]))
		{
			m_Play.nLazyCount[p][b] = 0;
		}
		else if (!m_Play.bLazy[p] || (m_Play.nLazyCount[p][b]++ & LAZY_MASK) < 2)
		{
			m |= Md[b];
		}
	}
	return m;
}

// ---- game --------------------------------------------------------------------

// SAVE_DIR/<file without extension><pExt>
void CKernel::SavePath (unsigned nGame, const char *pExt, char *pOut, size_t nSize) const
{
	char Name[sizeof m_pGames[0].File];
	strcpy (Name, m_pGames[nGame].File);
	char *p = strrchr (Name, '.');
	if (p) *p = '\0';
	snprintf (pOut, nSize, SAVE_DIR "/%s%s", Name, pExt);
}

static const char *s_pLoading;

static void LoadProgress (int nPercent)
{
	CKernel::Get ()->ShowLoading (s_pLoading, (unsigned) nPercent);
}

void CKernel::ShowLoading (const char *pName, unsigned nPercent)
{
	m_pUI->DrawLoading (pName, nPercent);
	m_Video.Present (m_pUI->GetBuffer ());
}

boolean CKernel::LoadGame (unsigned nIndex)
{
	const TGameEntry &G = m_pGames[nIndex];
	s_pLoading = G.Name;
	ShowLoading (G.Name, 0);
	char Path[160], Sram[160];
	snprintf (Path, sizeof Path, PROJECT_DIR "/%s", G.File);
	SavePath (nIndex, ".srm", Sram, sizeof Sram);
	PicoCartLoadProgressCB = LoadProgress;
	const unsigned t0 = CTimer::GetClockTicks ();
	if (emu_load (Path, Sram) != 0)
	{
		Log ("%s: not a Mega Drive ROM", G.File);
		for (unsigned f = 0; f < ERROR_FRAMES && !(m_pInput->GetAny () & BTN_B); f++)
		{
			m_pUI->DrawMessage ("NOT LOADED", G.Name, "NOT A MEGA DRIVE ROM");
			ShowUI ();
		}
		return FALSE;
	}
	m_nLoaded = (int) nIndex;
	const unsigned d = ((CTimer::GetClockTicks () - t0) / 1000 + 50) / 100;	// tenths of s
	Log ("%s: loaded in %u.%u s", G.File, d / 10, d % 10);
	return TRUE;
}

void CKernel::RunGame (unsigned nIndex)
{
	if (!LoadGame (nIndex))
	{
		return;
	}
	s_pKernel = this;
	s_pRace = &m_Race;
	s_pVideo = &m_Video;
	s_bRacing = m_Race.IsReady ();
	memset (s_Over, 0, sizeof s_Over);
	memset (s_bOverRow, 0, sizeof s_bOverRow);
	memset (s_nOverX0, 0, sizeof s_nOverX0);
	memset (s_nOverX1, 0, sizeof s_nOverX1);
	memset (&m_Play, 0, sizeof m_Play);
	m_Play.nPrev[0] = m_Play.nPrev[1] = ~0u;	// held from the list
	m_Play.nSecond = CTimer::GetClockTicks ();
	s_nPitch = m_Video.GetPitch ();
	emu_set_hooks (RowBegin, RowEnd);
	emu_set_sound_rate (m_Race.SoundRate (AUDIO_RATE));

	m_Video.Clear (0);
	m_Video.Clear (1);
	m_Video.Show (0);
	m_Race.Start ();
	m_Audio.Refill ();
	m_ActLED.On ();
	m_Race.SetIdle (Idle);
	m_Race.TakeWaitUs ();

	do
	{
		PlayFrame ();
	}
	while (!(m_Play.bOpenCredits || m_Play.bOpenMenu) || OpenMenus ());

	m_Race.SetIdle (0);
	emu_set_hooks (0, 0);
	emu_unload ();
	m_nLoaded = -1;
	m_ActLED.Off ();
	Log ("Back to the list");
}

void CKernel::PlayFrame (void)
{
	if (m_Play.bShot)			// saving is slow: the race starts again
	{
		m_Play.bShot = FALSE;
		ShowToast (SaveShot () ? "SHOT SAVED" : "SHOT FAILED");
		m_Race.Start (TRUE);
	}
	const unsigned t0 = CTimer::GetClockTicks ();
	s_pPage = s_bRacing ? m_Video.Shown () : m_Video.Back ();
	emu_set_output (s_pPage + GAME_X, s_nPitch);
	s_bPadsRead = FALSE;
	if (!s_bRacing)
	{
		ReadPads ();
	}
	emu_frame ();
	if (s_bRacing)
	{
		m_Race.FrameEnd ();
	}
	emu_want_pads (0);
	if (!s_bPadsRead)
	{
		PadsNow ();
	}
	if (!s_bIdled)
	{
		Housekeeping ();		// vsync, or no time left
	}
	unsigned nFrames;
	const s16 *pSound = emu_sound (&nFrames);
	s_nSound = nFrames <= sizeof s_Sound / 4 ? nFrames : sizeof s_Sound / 4;
	memcpy (s_Sound, pSound, s_nSound * 4);
	if (!s_bRacing)
	{
		m_Play.nWorkSum += CTimer::GetClockTicks () - t0;
		m_Video.Flip ();
		m_Video.WaitForVSync ();
	}
	s_bIdled = FALSE;
}

// credits or menu over the paused game; FALSE: to the list
boolean CKernel::OpenMenus (void)
{
	m_pUI->SnapshotGame (m_Video.Shown () + GAME_Y * s_nPitch + GAME_X, s_nPitch);
	emu_save_sram ();
	SaveLog ();
	if (m_Play.bOpenCredits)
	{
		RunCredits ();
	}
	else if (!PlayMenu ())
	{
		return FALSE;
	}
	TPlay &P = m_Play;
	P.bOpenMenu = P.bOpenCredits = FALSE;
	P.nPrev[0] = P.nPrev[1] = ~0u;
	P.bSelectCombo[0] = P.bSelectCombo[1] = FALSE;
	P.nSelectHeld[0] = P.nSelectHeld[1] = 0;
	m_Video.Show (0);
	m_Race.Start (TRUE);
	m_Audio.Refill ();
	P.nSecond = CTimer::GetClockTicks ();
	P.nFrames = P.nWorkSum = 0;
	return TRUE;
}

// ---- in-game menu ------------------------------------------------------------

enum { GmSave, GmLoad, GmOptions, GmReset, GmList, GmPower, GmCount };
enum { ActStay = -1, ActList = 0, ActResume = 1 };

boolean CKernel::PlayMenu (void)
{
	unsigned nSel = 0;
	u32 nPrev = ~0u;
	const char *pMsg = "";
	u32 nMsgColor = UI_OK;
	char Path[160];					// once: SAVE STATE closes the menu
	SavePath ((unsigned) m_nLoaded, ".sta", Path, sizeof Path);
	FILINFO Info;
	const boolean bNoState = f_stat (Path, &Info) != FR_OK;
	for (unsigned nFrame = 0; ; nFrame++)
	{
		if (nFrame % POLL_FRAMES == 0)
		{
			m_pInput->UpdateDevices ();
		}
		const u32 n = m_pInput->GetAny ();
		const u32 nNew = nPrev == ~0u ? 0 : (n & ~nPrev);
		if (nPrev == ~0u)
		{
			if (n == 0) nPrev = 0;		// Select released first
		}
		else
		{
			nPrev = n;
		}
		if (nNew & BTN_UP)	{ nSel = (nSel + GmCount - 1) % GmCount; pMsg = ""; }
		if (nNew & BTN_DOWN)	{ nSel = (nSel + 1) % GmCount; pMsg = ""; }
		if (nNew & (BTN_B | BTN_MENU))
		{
			return TRUE;
		}
		if (nNew & BTN_A)
		{
			const int nAct = PlayAction (nSel, &pMsg, &nMsgColor);
			if (nAct != ActStay)
			{
				return nAct == ActResume;
			}
			if (nSel == GmOptions || nSel == GmPower)
			{
				nPrev = ~0u;		// back from a sub-screen
			}
		}

		const TMenuItem Items[GmCount] =
		{
			{"SAVE STATE", 0, FALSE},
			{"LOAD STATE", 0, bNoState},
			{"OPTIONS", 0, FALSE},
			{"RESET", 0, FALSE},
			{"GAME LIST", 0, FALSE},
			{"POWER OFF", 0, FALSE},
		};
		static const TButtonHint Hints[2] = {{'A', "SELECT"}, {'B', "RESUME"}};
		m_pUI->DrawPanelMenu (TRUE, m_pGames[m_nLoaded].Name, Items, GmCount, nSel, pMsg, nMsgColor,
				      Hints, 2);
		ShowUI ();
	}
}

// one state per game
int CKernel::PlayAction (unsigned nItem, const char **ppMsg, u32 *pColor)
{
	char Path[160];
	SavePath ((unsigned) m_nLoaded, ".sta", Path, sizeof Path);
	*pColor = UI_ERR;
	switch (nItem)
	{
	case GmSave:
		if (emu_save_state (Path) == 0)
		{
			ShowToast ("STATE SAVED");
			Log ("  state saved");
			return ActResume;
		}
		*ppMsg = "NOT SAVED";
		break;

	case GmLoad:
	{
		FILINFO Info;
		if (f_stat (Path, &Info) != FR_OK)
		{
			*ppMsg = "EMPTY SLOT";		// a note, not a failure
			*pColor = UI_VALUE;
		}
		else if (emu_load_state (Path) == 0)
		{
			ShowToast ("STATE LOADED");
			Log ("  state loaded");
			return ActResume;
		}
		else
		{
			*ppMsg = "NOT LOADED";
		}
		break;
	}

	case GmOptions:
		RunOptions ();
		break;

	case GmReset:
		emu_reset ();
		Log ("  reset");
		return ActResume;

	case GmList:
		return ActList;

	case GmPower:
		if (PowerOffCountdown ())
		{
			PowerOff ();
		}
		break;
	}
	return ActStay;
}
