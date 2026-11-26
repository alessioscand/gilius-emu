/*
 * gilius - picture (see video.h)
 */
#include "video.h"
#include <circle/bcmpropertytags.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/util.h>

// Framebuffer as normal non-cacheable memory (TEX 001, C 0, B 0), not device:
// stores merge in the write buffer. 1 MB L1 sections.
static void WriteCombine (uintptr nBase, size_t nSize)
{
	u32 nTTBR;
	__asm__ volatile ("mrc p15, 0, %0, c2, c0, 0" : "=r" (nTTBR));
	u32 *pTable = (u32 *) (nTTBR & ~0x3FFFu);
	for (uintptr a = nBase & ~0xFFFFFu; a < nBase + nSize; a += 0x100000)
	{
		u32 *p = &pTable[a >> 20];
		if ((*p & 3) != 2)
		{
			continue;			// not a section
		}
		*p = (*p & ~((7u << 12) | (1u << 3) | (1u << 2))) | (1u << 12);
		__asm__ volatile ("mcr p15, 0, %0, c7, c10, 1" :: "r" (p) : "memory");	// clean the entry
	}
	DataSyncBarrier ();
	__asm__ volatile ("mcr p15, 0, %0, c8, c7, 0" :: "r" (0) : "memory");		// TLB
	DataSyncBarrier ();
}

CVideo::CVideo (void)
:	m_pFrameBuffer (0),
	m_nDispW (0),
	m_nDispH (0),
	m_pBase (0),
	m_nPitch (0),
	m_nShown (0),
	m_nLastVSync (0)
{
}

CVideo::~CVideo (void)
{
	delete m_pFrameBuffer;
}

boolean CVideo::Initialize (void)
{
	CBcmPropertyTags Tags;
	TPropertyTagDisplayDimensions Dim;
	if (Tags.GetTag (PROPTAG_GET_DISPLAY_DIMENSIONS, &Dim, sizeof Dim))
	{
		m_nDispW = Dim.nWidth;
		m_nDispH = Dim.nHeight;
	}

	m_pFrameBuffer = new CBcmFrameBuffer (FB_W, FB_H, 16, FB_W, FB_H * 2);
	if (m_pFrameBuffer == 0 || !m_pFrameBuffer->Initialize ())
	{
		return FALSE;
	}
	m_pBase = (u16 *) (uintptr) m_pFrameBuffer->GetBuffer ();
	m_nPitch = m_pFrameBuffer->GetPitch () / 2;
	if (   m_pBase == 0 || m_pFrameBuffer->GetWidth () != FB_W
	    || m_pFrameBuffer->GetVirtHeight () < 2 * FB_H)
	{
		return FALSE;
	}
	WriteCombine ((uintptr) m_pBase, (size_t) m_nPitch * 2 * FB_H * 2);
	m_Scanlines.SetFrameBuffer ((uintptr) m_pBase, (size_t) m_nPitch * 2 * FB_H * 2);
	Clear (0);
	Clear (1);
	Show (0);
	return TRUE;
}

// scanlines on: by the plane's address (scanlines.h); else the firmware
void CVideo::Show (unsigned nPage)
{
	if (!m_Scanlines.Flip (nPage, (size_t) m_nPitch * 2 * FB_H))
	{
		m_pFrameBuffer->SetVirtualOffset (0, nPage * FB_H);
	}
	m_nShown = nPage;
}

// firmware wait; if none (QEMU), the timer: 59.94 Hz
void CVideo::WaitForVSync (void)
{
	m_pFrameBuffer->WaitForVerticalSync ();
	m_Scanlines.Keep ();
	unsigned nNow = CTimer::GetClockTicks ();
	if (nNow - m_nLastVSync < 8000)
	{
		while ((nNow = CTimer::GetClockTicks ()) - m_nLastVSync < 16683)
		{
		}
	}
	m_nLastVSync = nNow;
}

void CVideo::Clear (unsigned nPage)
{
	memset (Page (nPage), 0, (size_t) m_nPitch * 2 * FB_H);
}

void CVideo::Present (const u32 *pPicture)
{
	u16 *pPage = Back ();
	for (unsigned y = 0; y < GAME_H; y++)
	{
		u16 *pDst = pPage + (GAME_Y + y) * m_nPitch + GAME_X;
		const u32 *pSrc = pPicture + y * GAME_W;
		for (unsigned x = 0; x < GAME_W; x++)
		{
			pDst[x] = Rgb565 (pSrc[x]);
		}
	}
	Flip ();
}
