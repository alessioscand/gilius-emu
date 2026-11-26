/*
 * gilius - beam racing, one core. PicoDrive draws into the shown page.
 * D(n, y): HVS reads row y in TV frame n (raster.h). Emulated frame
 * shown in TV frame n:
 * - row y not written before D(n - 1, y): RowBegin waits;
 * - after the last row, wait until D(n + 1, top) - budget, then vblank
 *   (game reads the pads there);
 * - row done after D(n, y): late (tear).
 * Budget: peak need of recent frames + 1/4 + margin; step up when late.
 * Idle work only in the last-row wait, never between release and row 0.
 */
#ifndef RACE_H
#define RACE_H

#include <circle/types.h>
#include "raster.h"

#define NTSC_PERIOD_US	16683

// between frames: status, plug and play
typedef void TRaceIdle (void);

class CRace
{
public:
	CRace (void);

	// probe + calibrate (about 1 s); FALSE: vsync. nTop, nK: the game's
	// plane from the HVS (first line, lines per row); nK 0: guess
	boolean Setup (unsigned nDispW, unsigned nDispH, unsigned nFbH, unsigned nTop, unsigned nK,
		       char *pReport, size_t nSize);
	boolean IsReady (void) const		{ return m_bReady; }
	unsigned GetTop (void) const		{ return m_nTop; }
	unsigned GetK (void) const		{ return m_nK; }

	void Start (boolean bResume = FALSE);	// resume keeps the budget
	void SetIdle (TRaceIdle *pIdle)		{ m_pIdle = pIdle; }
	void RowBegin (unsigned y);		// framebuffer rows
	boolean RowEnd (unsigned y);		// TRUE: last row, vblank next
	void FrameEnd (void);			// after PicoFrame
	void PadsRead (void)			{ m_nPadsAt = Ticks (); }	// stats
	unsigned TakeWaitUs (void)		{ unsigned n = (unsigned) m_nWait; m_nWait = 0; return n; }

	static u64 Ticks (void);		// system timer, us

	// PicoDrive makes rate / 60 per frame: scale to the real TV rate
	int SoundRate (unsigned nRate) const
	{
		const u64 nPeriod = m_bReady ? m_Raster.Period () : NTSC_PERIOD_US;
		return (int) ((u64) nRate * 60 * nPeriod / 1000000);
	}

	// reset by TakeStats
	struct TStats
	{
		unsigned nFrames, nLateFrames, nSkips;
		unsigned nBudgetUs;
		unsigned nLateUs, nLateRow;		// worst row
		unsigned nIdleUs;			// longest idle
		unsigned nPadsUs, nPadsN;		// pads read -> row 0 (average)
	};
	void TakeStats (TStats *pStats);

private:
	// framebuffer row y: its first HVS line
	unsigned Line (unsigned y) const	{ return m_nTop + y * m_nK; }
	u64 Deadline (s64 nFrame, unsigned y) const
	{
		return m_Raster.Origin (nFrame) + (u64) m_Raster.ComposeOffset (Line (y));
	}
	void WaitUntil (u64 nTime);
	void RowStats (unsigned y, u64 nNow);
	void UpdateBudget (void);
	void NextFrame (void);

	CRaster		m_Raster;
	boolean		m_bReady;
	unsigned	m_nTop;			// HVS line of row 0
	unsigned	m_nK;			// HVS lines per row
	s64		m_nFrame;		// TV frame being emulated
	u64		m_nRelease;		// vblank start
	boolean		m_bReleased;		// this frame
	boolean		m_bLate;
	u64		m_nBudget, m_nBudgetPeak;
	u64		m_nWait;			// beam wait, us
	TRaceIdle	*m_pIdle;
	s64		m_nNeed;			// this frame's peak
	u64		m_nPadsAt;
	TStats		m_Stats;
};

#endif
