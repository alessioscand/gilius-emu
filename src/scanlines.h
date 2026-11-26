/*
 * gilius - SCANLINES on HDMI, by the HVS alone: a transparent plane over
 * the game's, dark on each row's last lines. While on, pages flip by the
 * plane's address (the firmware's own flips rewrote the list under us).
 * Also tells where the game's plane is (beam racing).
 */
#ifndef SCANLINES_H
#define SCANLINES_H

#include <circle/types.h>

class CScanlines
{
public:
	CScanlines (void);
	~CScanlines (void);

	// the framebuffer, to find its plane
	void SetFrameBuffer (uintptr nFb, size_t nSize);

	// the game's plane: first line, lines per framebuffer row; FALSE: not found
	boolean GetGeometry (unsigned *pTop, unsigned *pK);

	void Set (boolean bOn);
	void Keep (void)			{ if (m_bOn) Apply (FALSE); }

	// on: show page nPage (of nPageBytes) by the plane's address;
	// FALSE: off or not found, the firmware flips
	boolean Flip (unsigned nPage, size_t nPageBytes);

private:
	struct TPlane
	{
		unsigned nChannel;
		unsigned nGame, nOver, nEnd;	// words; nOver 0: none
		unsigned nPtr;			// the game's address word
		u32 nPos0;
		unsigned nW, nH, nKy;
	};
	boolean Find (TPlane *pP);
	boolean Apply (boolean bLog);
	boolean Fill (const TPlane &P);

private:
	u32		 m_nFbLo, m_nFbHi;	// bus, without the alias bits
	boolean		 m_bOn;
	u8		*m_pAlloc;
	u32		*m_pPixels;
	unsigned	 m_nW, m_nH, m_nKy;	// of the picture made
};

#endif
