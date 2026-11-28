/*
 * gilius - SCANLINES on HDMI, by the HVS alone: a transparent plane over
 * the game's, dark on each row's last lines. While on, pages flip by the
 * plane's address (the firmware's own flips rewrote the list under us).
 * The firmware still rewrites it now and then: ours is checked at each
 * frame's end, found by polling while the game draws, never waited for.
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

	// a frame: lost to a firmware rewrite? back now if safe, else pending
	void Keep (void);
	// often (each game row): at each frame's end, ours checked, back if
	// lost: never waited for, lost at most for the rest of a frame
	void Poll (void)			{ if (m_bOn) PollEnd (); }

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
	void Insert (const TPlane &P);
	boolean AtEnd (void) const;
	void PollEnd (void);

private:
	u32		 m_nFbLo, m_nFbHi;	// bus, without the alias bits
	boolean		 m_bOn;
	u8		*m_pAlloc;
	u32		*m_pPixels;
	unsigned	 m_nW, m_nH, m_nKy;	// of the picture made
	unsigned	 m_nChannel;		// of the game's plane
	unsigned	 m_nPending;		// frames lost; 0: shown
	boolean		 m_bEndDone;		// this frame's end checked
};

#endif
