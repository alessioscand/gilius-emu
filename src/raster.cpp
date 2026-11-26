/*
 * gilius - HVS read position (see raster.h)
 */
#include "raster.h"
#include <circle/util.h>

extern "C" int snprintf (char *pBuffer, size_t nSize, const char *pFormat, ...);

// HVS registers (Linux vc4_regs.h)
#define SCALER_DISPCTRLX(x)	(0x40 + (x) * 0x10)
#define SCALER_DISPSTATX(x)	(0x48 + (x) * 0x10)
#define DISPCTRL_ENABLE		(1u << 31)
#define DISPCTRL4_WIDTH(v)	(((v) >> 12) & 0xFFF)
#define DISPCTRL4_HEIGHT(v)	((v) & 0xFFF)
#define DISPSTAT_LINE(v)	((v) & 0xFFF)
#define HVS_CHANNELS		3

#define PROBE_CHANGES		100	// counter moves in 20 ms
#define NEW_FRAME		4	// counter drop = new frame
#define CAL_MIN_FRAMES		8
#define CAL_MAX_FRAMES		64
#define CROSS_FRAMES		12	// pass 1
#define LINE_SAMPLES		8	// pass 1, minimum
#define NO_OFFSET		0x7FFFFFFF
#define RESYNC_LINES		8	// lock error: jump
#define PHASE_DIV		4	// lock: phase gain
#define FREQ_DIV		128	// lock: frequency gain
#define FREQ_MAX_DIV		2000	// period step limit

static inline s64 Abs64 (s64 n) { return n < 0 ? -n : n; }

CRaster::CRaster (TReadReg *pReadReg, TReadTicks *pReadTicks, u64 nTicksPerSec)
:	m_pReadReg (pReadReg),
	m_pReadTicks (pReadTicks),
	m_nTicksPerSec (nTicksPerSec),
	m_nChannel (0),
	m_nDispH (0),
	m_nLo (0),
	m_nHi (0),
	m_nPeriod (0),
	m_nLine16 (0),
	m_nT0 (0),
	m_bHaveErr (FALSE),
	m_nMinErr (0),
	m_nErrFrame (0)
{
}

unsigned CRaster::ReadLine (void) const
{
	return DISPSTAT_LINE ((*m_pReadReg) (SCALER_DISPSTATX (m_nChannel)));
}

// ---- probe -------------------------------------------------------------------

// enabled, size matching, counter scanning the whole height
boolean CRaster::Probe (unsigned nDispW, unsigned nDispH, char *pReport, size_t nSize)
{
	size_t nPos = 0;
	int nFound = -1, nMoving = -1;
	unsigned nMovingCount = 0;
	m_nDispH = nDispH;
	if (nDispH < 200 || nDispH >= RASTER_MAX_LINES - 64)
	{
		snprintf (pReport, nSize, "raster: display height %u not supported", nDispH);
		return FALSE;
	}

	for (unsigned ch = 0; ch < HVS_CHANNELS; ch++)
	{
		const u32 nCtrl = (*m_pReadReg) (SCALER_DISPCTRLX (ch));
		unsigned nMin = 0xFFFF, nMax = 0, nChanges = 0;
		u32 nStat = (*m_pReadReg) (SCALER_DISPSTATX (ch));
		unsigned nPrev = DISPSTAT_LINE (nStat);
		const u64 nEnd = Ticks () + m_nTicksPerSec / 50;
		while (Ticks () < nEnd)
		{
			nStat = (*m_pReadReg) (SCALER_DISPSTATX (ch));
			const unsigned L = DISPSTAT_LINE (nStat);
			if (L < nMin) nMin = L;
			if (L > nMax) nMax = L;
			if (L != nPrev) nChanges++;
			nPrev = L;
		}

		const unsigned nW = DISPCTRL4_WIDTH (nCtrl), nH = DISPCTRL4_HEIGHT (nCtrl);
		const boolean bScanning = (nCtrl & DISPCTRL_ENABLE) && nChanges > PROBE_CHANGES
				       && nMax + 8 >= nDispH && nMin < 64;
		const boolean bMatch = bScanning && nW == nDispW && nH == nDispH;
		if (bMatch && nFound < 0)
		{
			nFound = (int) ch;
		}
		if (bScanning)
		{
			nMoving = (int) ch;
			nMovingCount++;
		}
		nPos += snprintf (pReport + nPos, nSize - nPos,
				  "%sch%u ctrl %08X (%s %ux%u) stat %08X lines %u-%u, %u changes%s",
				  ch ? " | " : "raster: ", ch, (unsigned) nCtrl,
				  (nCtrl & DISPCTRL_ENABLE) ? "on" : "off", nW, nH, (unsigned) nStat,
				  nMin, nMax, nChanges, bMatch ? " <-" : "");
		if (nPos >= nSize) nPos = nSize - 1;
	}
	if (nFound < 0 && nMovingCount == 1)	// size fields odd: the only one scanning
	{
		nFound = nMoving;
		if (nPos < nSize)
		{
			snprintf (pReport + nPos, nSize - nPos, " | using ch%d (by its line counter)", nMoving);
		}
	}
	if (nFound < 0)
	{
		return FALSE;
	}
	m_nChannel = (unsigned) nFound;
	return TRUE;
}

// ---- calibration -------------------------------------------------------------

boolean CRaster::Calibrate (unsigned nFrames, char *pReport, size_t nSize)
{
	m_nLo = m_nDispH / 8;
	m_nHi = m_nDispH - m_nDispH / 8;
	if (nFrames > CAL_MAX_FRAMES) nFrames = CAL_MAX_FRAMES;
	if (nFrames < CAL_MIN_FRAMES) nFrames = CAL_MIN_FRAMES;

	if (!MeasureLine (nFrames, pReport, nSize))
	{
		return FALSE;
	}
	unsigned nMaxSeen;
	const unsigned nOrigins = MeasureOffsets (nFrames, &nMaxSeen);
	if (nOrigins < nFrames / 2)
	{
		snprintf (pReport, nSize, "raster: calibration failed, %u complete frames", nOrigins);
		return FALSE;
	}
	m_bHaveErr = FALSE;
	return Check (nOrigins, nMaxSeen, pReport, nSize);
}

// pass 1: line time from H/4 -> 3H/4, period = median of H/4 crossings
boolean CRaster::MeasureLine (unsigned nFrames, char *pReport, size_t nSize)
{
	const unsigned A = m_nDispH / 4, B = (3 * m_nDispH) / 4;
	u64 CrossA[CROSS_FRAMES];
	unsigned nCross = 0, nLineCount = 0;
	u64 nLineSum16 = 0, tA = 0;
	unsigned nPrev = ReadLine ();
	boolean bSeenA = FALSE, bSeenB = FALSE, bStarted = FALSE;
	const u64 nTimeout = Ticks () + m_nTicksPerSec / 2 + (m_nTicksPerSec / 30) * nFrames;
	while (nCross < CROSS_FRAMES && Ticks () < nTimeout)
	{
		const u64 t = Ticks ();
		const unsigned L = ReadLine ();
		if (L + NEW_FRAME < nPrev)
		{
			bStarted = TRUE;
			bSeenA = bSeenB = FALSE;
		}
		nPrev = L;
		if (!bStarted) continue;
		if (!bSeenA && L >= A)
		{
			bSeenA = TRUE;
			tA = t;
			CrossA[nCross++] = t;
		}
		if (bSeenA && !bSeenB && L >= B)
		{
			bSeenB = TRUE;
			nLineSum16 += ((t - tA) << 16) / (B - A);
			nLineCount++;
		}
	}
	if (nCross < CROSS_FRAMES || nLineCount < LINE_SAMPLES)
	{
		snprintf (pReport, nSize, "raster: calibration failed, %u frames seen in time", nCross);
		return FALSE;
	}
	m_nLine16 = nLineSum16 / nLineCount;

	u64 Diff[CROSS_FRAMES];			// insertion sort, median
	const unsigned n = nCross - 1;
	for (unsigned i = 0; i < n; i++) Diff[i] = CrossA[i + 1] - CrossA[i];
	for (unsigned i = 1; i < n; i++)
	{
		const u64 v = Diff[i];
		int j = (int) i - 1;
		while (j >= 0 && Diff[j] > v) { Diff[j + 1] = Diff[j]; j--; }
		Diff[j + 1] = v;
	}
	m_nPeriod = Diff[n / 2];
	return TRUE;
}

// pass 2: per frame, origin and first tick of each line; keep the earliest
// offset per line. Returns complete frames; period refined, origin set.
unsigned CRaster::MeasureOffsets (unsigned nFrames, unsigned *pMaxSeen)
{
	static u64 First[RASTER_MAX_LINES];
	for (unsigned l = 0; l < RASTER_MAX_LINES; l++)
	{
		m_Offset[l] = NO_OFFSET;
	}
	u64 Origins[CAL_MAX_FRAMES];
	unsigned nOrigins = 0, nMaxSeen = 0, nTop = 0;	// nTop: highest line this frame
	unsigned nPrev = ReadLine ();
	boolean bStarted = FALSE;
	u64 nOrigin = ~0ull;
	const u64 nTimeout = Ticks () + m_nPeriod * (nFrames + 4);
	while (nOrigins < nFrames && Ticks () < nTimeout)
	{
		const unsigned L = ReadLine ();
		const u64 t = Ticks ();
		if (L + NEW_FRAME < nPrev)		// close the frame
		{
			if (bStarted && nOrigin != ~0ull && nTop >= m_nHi)
			{
				for (unsigned l = 0; l <= nTop; l++)
				{
					const s64 off = (s64) (First[l] - nOrigin);
					if (off < m_Offset[l]) m_Offset[l] = (s32) off;
				}
				if (nTop > nMaxSeen) nMaxSeen = nTop;
				Origins[nOrigins++] = nOrigin;
			}
			bStarted = TRUE;
			nOrigin = ~0ull;
			for (unsigned l = 0; l <= L; l++) First[l] = t;
			nTop = L;
		}
		else if (bStarted && L > nTop && L < RASTER_MAX_LINES)
		{
			for (unsigned l = nTop + 1; l <= L; l++) First[l] = t;
			nTop = L;
		}
		if (bStarted && L >= m_nLo && L <= m_nHi)
		{
			const u64 o = t - Linear (L);
			if (o < nOrigin) nOrigin = o;
		}
		nPrev = L;
	}
	*pMaxSeen = nMaxSeen;
	if (nOrigins < nFrames / 2)
	{
		return nOrigins;
	}

	const u64 nSpan = Origins[nOrigins - 1] - Origins[0];	// period over all frames
	const u64 nFramesIn = (nSpan + m_nPeriod / 2) / m_nPeriod;
	if (nFramesIn > 0) m_nPeriod = nSpan / nFramesIn;
	m_nT0 = Origins[nOrigins - 1];

	for (unsigned l = 0; l < RASTER_MAX_LINES; l++)		// unseen: straight line
	{
		if (l > nMaxSeen || m_Offset[l] == NO_OFFSET)
		{
			m_Offset[l] = (s32) Linear (l);
		}
	}
	return nOrigins;
}

// sane rate, active share, full height, middle on the straight line
boolean CRaster::Check (unsigned nOrigins, unsigned nMaxSeen, char *pReport, size_t nSize)
{
	const unsigned H = m_nDispH;
	const u64 nActive = Linear (H);
	unsigned nEarlyLines = 0;		// composed ahead of the straight line
	for (unsigned l = 0; l < H; l++)
	{
		if (m_Offset[l] + (s64) LineTicks () < (s64) Linear (l)) nEarlyLines = l + 1;
	}
	const s64 nMid = m_Offset[H / 2] - (s64) Linear (H / 2);
	const boolean bOK =    m_nPeriod > m_nTicksPerSec / 80 && m_nPeriod < m_nTicksPerSec / 45
			    && nActive * 100 > m_nPeriod * 75 && nActive <= m_nPeriod
			    && nMaxSeen + 8 >= H
			    && Abs64 (nMid) < (s64) (4 * LineTicks ());

	const unsigned nHz100 = (unsigned) (m_nTicksPerSec * 100 / m_nPeriod);
	snprintf (pReport, nSize,
		  "raster: ch%u, %u frames, period %u us (%u.%02u Hz), line %u ns, active %u%%, "
		  "lines composed early %u (line 0 at %d us), max line %u, middle %d ns: %s",
		  m_nChannel, nOrigins, (unsigned) TicksToUs ((s64) m_nPeriod), nHz100 / 100, nHz100 % 100,
		  (unsigned) TicksToNs ((s64) LineTicks ()),
		  (unsigned) (nActive * 100 / m_nPeriod),
		  nEarlyLines, (int) TicksToUs (m_Offset[0]), nMaxSeen,
		  (int) TicksToNs (nMid), bOK ? "OK" : "NOT USABLE");
	return bOK;
}

// ---- model, lock -------------------------------------------------------------

s64 CRaster::FrameAt (u64 nTicks) const
{
	const s64 d = (s64) (nTicks - m_nT0);
	s64 k = d / (s64) m_nPeriod;
	if (d < 0 && k * (s64) m_nPeriod != d) k--;
	return k;
}

s64 CRaster::ComposeOffset (unsigned nLine) const
{
	if (nLine >= RASTER_MAX_LINES) nLine = RASTER_MAX_LINES - 1;
	return m_Offset[nLine];
}

// keep the earliest origin seen this frame (least latency)
void CRaster::Sample (void)
{
	const unsigned L = ReadLine ();
	const u64 t = Ticks ();
	if (L < m_nLo || L > m_nHi)
	{
		return;
	}
	const u64 o = t - Linear (L);
	const s64 k = FrameAt (o + m_nPeriod / 2);
	const s64 err = (s64) (o - Origin (k));
	if (!m_bHaveErr || err < m_nMinErr)
	{
		m_nMinErr = err;
		m_nErrFrame = k;
	}
	m_bHaveErr = TRUE;
}

// small error: PLL (phase, slow frequency); large: jump
void CRaster::EndFrame (void)
{
	if (!m_bHaveErr)
	{
		return;
	}
	m_bHaveErr = FALSE;
	const s64 k = m_nErrFrame, err = m_nMinErr;
	const u64 nOrigin = Origin (k);
	if (Abs64 (err) > (s64) (RESYNC_LINES * LineTicks ()))
	{
		m_nT0 = nOrigin + (u64) err - (u64) (k * (s64) m_nPeriod);
		return;
	}
	const s64 nPhase = err / PHASE_DIV;
	const s64 nMaxFreq = (s64) (m_nPeriod / FREQ_MAX_DIV);
	s64 nFreq = err / FREQ_DIV;
	if (nFreq > nMaxFreq) nFreq = nMaxFreq;
	if (nFreq < -nMaxFreq) nFreq = -nMaxFreq;
	m_nPeriod = (u64) ((s64) m_nPeriod + nFreq);
	m_nT0 = nOrigin + (u64) nPhase - (u64) (k * (s64) m_nPeriod);
}
