/*
 * gilius - framebuffer 360x240 RGB565, two pages; game 320x224 centred.
 * HVS scales it: composite 2x across (MD pixel width), HDMI 4x (1080p) or 3x (720p).
 * Playing: PicoDrive draws into the shown page (beam racing).
 * Menus: back page, then flip.
 */
#ifndef VIDEO_H
#define VIDEO_H

#include <circle/bcmframebuffer.h>
#include <circle/types.h>
#include "project.h"
#include "scanlines.h"

#define FB_W		360
#define FB_H		240
#define GAME_X		((FB_W - GAME_W) / 2)
#define GAME_Y		((FB_H - GAME_H) / 2)

class CVideo
{
public:
	CVideo (void);
	~CVideo (void);

	boolean Initialize (void);
	unsigned GetDisplayWidth (void) const	{ return m_nDispW; }
	unsigned GetDisplayHeight (void) const	{ return m_nDispH; }

	// pitch in pixels
	u16 *Page (unsigned nPage) const	{ return m_pBase + nPage * FB_H * m_nPitch; }
	unsigned GetPitch (void) const		{ return m_nPitch; }
	u16 *Shown (void) const			{ return Page (m_nShown); }
	u16 *Back (void) const			{ return Page (m_nShown ^ 1); }

	void Show (unsigned nPage);
	void Flip (void)			{ Show (m_nShown ^ 1); }
	void WaitForVSync (void);
	void Clear (unsigned nPage);

	// GAME_W x GAME_H, 0xRRGGBB: to the back page, then shown
	void Present (const u32 *pPicture);

	// HDMI (scanlines.h)
	void SetScanlines (boolean bOn)		{ m_Scanlines.Set (bOn); }
	void KeepScanlines (void)		{ m_Scanlines.Keep (); }	// back if a list lost it
	void PollScanlines (void)		{ m_Scanlines.Poll (); }	// each game row
	boolean GetPlane (unsigned *pTop, unsigned *pK)	{ return m_Scanlines.GetGeometry (pTop, pK); }

private:
	CBcmFrameBuffer	*m_pFrameBuffer;
	unsigned	 m_nDispW, m_nDispH;
	u16		*m_pBase;
	unsigned	 m_nPitch;
	unsigned	 m_nShown;
	unsigned	 m_nLastVSync;
	CScanlines	 m_Scanlines;
};

static inline u16 Rgb565 (u32 c)
{
	return (u16) (((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static inline u32 Rgb888 (u16 c)
{
	u32 r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
	return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

#endif
