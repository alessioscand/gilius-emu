/*
 * gilius - HVS read position, for beam racing (Pi 1, BCM2835).
 * SCALER_DISPSTATX 11:0 = output line being composed. Probe finds the
 * channel; Calibrate measures period, line time and per-line start
 * (first lines early: FIFO fill). Then all is system timer time;
 * Sample/EndFrame keep the frame origin locked while playing.
 */
#ifndef RASTER_H
#define RASTER_H

#include <circle/types.h>

#define RASTER_MAX_LINES	4096

class CRaster
{
public:
	typedef u32 TReadReg (unsigned nOffset);	// HVS register
	typedef u64 TReadTicks (void);			// system timer

	CRaster (TReadReg *pReadReg, TReadTicks *pReadTicks, u64 nTicksPerSec);

	// channel showing nDispW x nDispH
	boolean Probe (unsigned nDispW, unsigned nDispH, char *pReport, size_t nSize);
	// busy for nFrames; FALSE: don't race
	boolean Calibrate (unsigned nFrames, char *pReport, size_t nSize);

	u64 Ticks (void) const			{ return (*m_pReadTicks) (); }
	s64 TicksToUs (s64 nTicks) const	{ return nTicks * 1000000 / (s64) m_nTicksPerSec; }
	s64 TicksToNs (s64 nTicks) const	{ return nTicks * 1000000000 / (s64) m_nTicksPerSec; }
	unsigned ReadLine (void) const;

	// time model, after Calibrate
	u64 Period (void) const			{ return m_nPeriod; }
	u64 LineTicks (void) const		{ return (m_nLine16 + 0x8000) >> 16; }
	u64 Origin (s64 nFrame) const		{ return m_nT0 + (u64) (nFrame * (s64) m_nPeriod); }
	s64 FrameAt (u64 nTicks) const;		// last origin <= nTicks
	s64 ComposeOffset (unsigned nLine) const;	// ticks from origin

	void Sample (void);			// cheap, any time
	void EndFrame (void);			// apply the correction

private:
	boolean MeasureLine (unsigned nFrames, char *pReport, size_t nSize);
	unsigned MeasureOffsets (unsigned nFrames, unsigned *pMaxSeen);
	boolean Check (unsigned nOrigins, unsigned nMaxSeen, char *pReport, size_t nSize);
	u64 Linear (unsigned nLine) const	{ return (nLine * m_nLine16) >> 16; }

	TReadReg	*m_pReadReg;
	TReadTicks	*m_pReadTicks;
	u64		 m_nTicksPerSec;

	unsigned	 m_nChannel;
	unsigned	 m_nDispH;
	unsigned	 m_nLo, m_nHi;		// linear counter window

	u64		 m_nPeriod;		// ticks per frame
	u64		 m_nLine16;		// ticks per line, 16.16
	u64		 m_nT0;			// frame 0 origin
	s32		 m_Offset[RASTER_MAX_LINES];

	// lock: best sample of the frame
	boolean		 m_bHaveErr;
	s64		 m_nMinErr;
	s64		 m_nErrFrame;
};

#endif
