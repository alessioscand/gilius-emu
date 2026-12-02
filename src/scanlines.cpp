/*
 * gilius - SCANLINES on HDMI (see scanlines.h)
 */
#include "scanlines.h"
#include <circle/bcm2835.h>
#include <circle/memio.h>
#include <circle/synchronize.h>

void Log (const char *pFormat, ...);

#define HVS_BASE	(ARM_IO_BASE + 0x400000)
#define DISPLIST(ch)	(0x20 + (ch) * 4)	// a channel's list, in words
#define DISPCTRL(ch)	(0x40 + (ch) * 0x10)
#define DISPSTAT(ch)	(0x48 + (ch) * 0x10)
#define SAFE_WAIT_US	40000			// two frames at most
#define PENDING_MAX	3			// frames lost, then Apply waits
#define DLIST		0x2000			// the display list memory
#define DLIST_WORDS	4096

#define CTL0_END	(1u << 31)
#define CTL0_VALID	(1u << 30)
#define CTL0_SIZE(w)	(((w) >> 24) & 0x3F)
#define CTL0_UNITY	(1u << 4)
#define POS_W(w)	((w) & 0xFFF)
#define POS_H(w)	(((w) >> 16) & 0xFFF)
#define POS0_Y(w)	(((w) >> 12) & 0xFFF)

// our plane, as the Linux vc4 driver lays an unscaled ARGB8888 one: 7 words
#define OV_WORDS	7
#define OV_CTL0		(CTL0_VALID | OV_WORDS << 24 | 3u << 13 /* ABGR */ \
			 | 3u << 11 /* expand: round */ | CTL0_UNITY | 7 /* RGBA8888 */)
#define POS2_PREMULT	(1u << 29)
#define CONTEXT		0xC0C0C0C0		// the HVS's own
#define BUS_DIRECT	0xC0000000		// no L2

// alpha of black: a row's last line; with 4 lines a row, the one before
#define LINE_ALPHA	0x70
#define LINE_ALPHA2	0x38

static unsigned s_nDispH[3];		// height: fixed once set, read once

// the channel's last lines composed, the next frame's list not read yet:
// the time to change it (a plane added mid-frame has no context: garbage)
static boolean IsSafe (unsigned nChannel)
{
	unsigned nH = s_nDispH[nChannel];
	if (nH <= 8)
	{
		nH = s_nDispH[nChannel] = read32 (HVS_BASE + DISPCTRL (nChannel)) & 0xFFF;
	}
	const unsigned L = read32 (HVS_BASE + DISPSTAT (nChannel)) & 0xFFF;
	return nH > 8 && L + 2 >= nH;
}

static void WaitSafe (unsigned nChannel)
{
	const u32 nStart = read32 (ARM_SYSTIMER_CLO);
	while (read32 (ARM_SYSTIMER_CLO) - nStart < SAFE_WAIT_US)
	{
		if (IsSafe (nChannel))
		{
			return;
		}
	}
}

static u32 Rd (unsigned w)		{ return read32 (HVS_BASE + DLIST + w * 4); }
static void Wr (unsigned w, u32 v)	{ write32 (HVS_BASE + DLIST + w * 4, v); }

CScanlines::CScanlines (void)
:	m_nFbLo (0),
	m_nFbHi (0),
	m_bOn (FALSE),
	m_pAlloc (0),
	m_pPixels (0),
	m_nW (0),
	m_nH (0),
	m_nKy (0),
	m_nChannel (0),
	m_nPending (0),
	m_bEndDone (FALSE)
{
}

CScanlines::~CScanlines (void)
{
	delete [] m_pAlloc;
}

void CScanlines::SetFrameBuffer (uintptr nFb, size_t nSize)
{
	m_nFbLo = (u32) nFb & 0x3FFFFFFF;
	m_nFbHi = m_nFbLo + (u32) nSize;
}

// the list holding our framebuffer; the game's plane, ours, the end
boolean CScanlines::Find (TPlane *pP)
{
	const u32 nOurs = m_pPixels ? ((u32) (uintptr) m_pPixels & 0x3FFFFFFF) : ~0u;
	for (unsigned ch = 0; ch < 3; ch++)
	{
		unsigned w = read32 (HVS_BASE + DISPLIST (ch)) & 0xFFF;
		int nGame = -1, nOver = -1;
		for (unsigned n = 0; n < 32 && w < DLIST_WORDS - 16; n++)
		{
			const u32 nCtl = Rd (w);
			if (nCtl & CTL0_END)
			{
				break;
			}
			const unsigned nWords = CTL0_SIZE (nCtl);
			if (nWords < 4)
			{
				return FALSE;
			}
			for (unsigned i = 1; i < nWords; i++)
			{
				const u32 p = Rd (w + i) & 0x3FFFFFFF;
				if (p >= m_nFbLo && p < m_nFbHi)
				{
					if (nGame != (int) w)	// the address; later: its context
					{
						pP->nPtr = w + i;
					}
					nGame = (int) w;
				}
				else if (p == nOurs)
				{
					nOver = (int) w;
				}
			}
			w += nWords;
		}
		if (nGame < 0)
		{
			continue;
		}
		// the game's plane: where (pos0), size out (pos1) and in (pos2)
		const unsigned g = (unsigned) nGame;
		if (Rd (g) & CTL0_UNITY)
		{
			return FALSE;
		}
		const u32 nOut = Rd (g + 2), nIn = Rd (g + 3);
		pP->nChannel = ch;
		pP->nGame = g;
		pP->nOver = nOver > 0 ? (unsigned) nOver : 0;
		pP->nEnd = w;
		pP->nPos0 = Rd (g + 1);
		pP->nW = POS_W (nOut);
		pP->nH = POS_H (nOut);
		pP->nKy = POS_H (nIn) ? pP->nH / POS_H (nIn) : 0;
		return pP->nKy >= 1;
	}
	return FALSE;
}

// the HVS takes the address at the frame's start: one word, any time
boolean CScanlines::Flip (unsigned nPage, size_t nPageBytes)
{
	TPlane P;
	if (!m_bOn || !Find (&P))
	{
		return FALSE;
	}
	const u32 nOld = Rd (P.nPtr);
	const u32 nInPage = ((nOld & 0x3FFFFFFF) - m_nFbLo) % (u32) nPageBytes;
	Wr (P.nPtr, (nOld & 0xC0000000) | (m_nFbLo + nPage * (u32) nPageBytes + nInPage));
	return TRUE;
}

boolean CScanlines::GetGeometry (unsigned *pTop, unsigned *pK)
{
	TPlane P;
	if (!Find (&P))
	{
		return FALSE;
	}
	*pTop = POS0_Y (P.nPos0);
	*pK = P.nKy;
	return TRUE;
}

void CScanlines::Set (boolean bOn)
{
	m_bOn = bOn;
	m_nPending = 0;
	if (!Apply (TRUE))
	{
		Log ("Scanlines: not set");
	}
}

// the screen's picture, once for a size
boolean CScanlines::Fill (const TPlane &P)
{
	const unsigned nW = P.nW, nH = P.nH, nKy = P.nKy;
	if (m_pPixels && nW == m_nW && nH == m_nH && nKy == m_nKy)
	{
		return TRUE;
	}
	delete [] m_pAlloc;
	m_pAlloc = new u8[nW * nH * 4 + 4096];
	if (m_pAlloc == 0)
	{
		m_pPixels = 0;
		return FALSE;
	}
	m_pPixels = (u32 *) (((uintptr) m_pAlloc + 4095) & ~(uintptr) 4095);
	for (unsigned y = 0; y < nH; y++)
	{
		const unsigned i = y % nKy;
		const u32 a = i == nKy - 1 ? LINE_ALPHA : (nKy >= 4 && i == nKy - 2) ? LINE_ALPHA2 : 0;
		u32 *p = m_pPixels + y * nW;
		for (unsigned x = 0; x < nW; x++)
		{
			p[x] = a << 24;			// black, premultiplied
		}
	}
	CleanAndInvalidateDataCacheRange ((u32) (uintptr) m_pPixels, nW * nH * 4);
	m_nW = nW;
	m_nH = nH;
	m_nKy = nKy;
	return TRUE;
}

// our plane after the game's, before the list's end; off: the end back
boolean CScanlines::Apply (boolean bLog)
{
	TPlane P;
	if (!Find (&P))
	{
		if (bLog) Log ("Scanlines: the game's plane not found");
		return FALSE;
	}
	m_nChannel = P.nChannel;
	if (m_bOn ? P.nOver != 0 : P.nOver == 0)
	{
		return TRUE;			// as it should be: the usual case
	}
	if (m_bOn && (P.nKy < 2 || P.nEnd + OV_WORDS + 1 >= DLIST_WORDS || !Fill (P)))
	{
		return FALSE;
	}

	WaitSafe (P.nChannel);
	if (!Find (&P))
	{
		return FALSE;
	}
	if (!m_bOn)
	{
		if (P.nOver)
		{
			Wr (P.nOver, CTL0_END);
		}
		return TRUE;
	}
	if (P.nOver)
	{
		return TRUE;
	}
	Insert (P);
	return TRUE;
}

// the words first, the old end last; only at the frame's end
void CScanlines::Insert (const TPlane &P)
{
	const unsigned w = P.nEnd;
	const u32 nBus = ((u32) (uintptr) m_pPixels & 0x3FFFFFFF) | BUS_DIRECT;
	Wr (w + 1, (P.nPos0 & 0x00FFFFFF) | 0xFFu << 24);
	Wr (w + 2, POS2_PREMULT | P.nH << 16 | P.nW);
	Wr (w + 3, CONTEXT);
	Wr (w + 4, nBus);
	Wr (w + 5, CONTEXT);
	Wr (w + 6, P.nW * 4);
	Wr (w + OV_WORDS, CTL0_END);
	DataSyncBarrier ();
	Wr (w, OV_CTL0);
}

boolean CScanlines::AtEnd (void) const
{
	return IsSafe (m_nChannel);
}

// ours in the list? if not: back now at the frame's end, else Poll's job;
// still lost after a few frames (no game rows: menus) the old wait
void CScanlines::Keep (void)
{
	if (!m_bOn)
	{
		return;
	}
	TPlane P;
	if (!Find (&P) || P.nOver)
	{
		m_nPending = 0;		// shown (or no plane to go over)
		return;
	}
	m_nChannel = P.nChannel;
	if (P.nKy < 2 || P.nEnd + OV_WORDS + 1 >= DLIST_WORDS || !Fill (P))
	{
		m_nPending = 0;
		return;
	}
	if (AtEnd ())
	{
		Insert (P);
		m_nPending = 0;
		return;				// menus: after the vsync
	}
	if (++m_nPending > PENDING_MAX)
	{
		m_nPending = 0;
		Apply (FALSE);
	}
}

void CScanlines::PollEnd (void)
{
	if (!AtEnd ())
	{
		m_bEndDone = FALSE;
		return;
	}
	if (m_bEndDone)
	{
		return;
	}
	m_bEndDone = TRUE;
	TPlane P;
	if (!Find (&P))
	{
		return;
	}
	m_nPending = 0;
	if (P.nOver)
	{
		return;				// shown, or back by itself
	}
	if (P.nKy >= 2 && P.nEnd + OV_WORDS + 1 < DLIST_WORDS && Fill (P))
	{
		Insert (P);
	}
}
