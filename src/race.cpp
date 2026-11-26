/*
 * gilius - beam racing (see race.h)
 */
#include "race.h"
#include "video.h"
#include <circle/bcm2835.h>
#include <circle/memio.h>
#include <circle/util.h>

#define HVS_BASE	(ARM_IO_BASE + 0x400000)	// bus 0x7E400000
#define CAL_FRAMES	40
#define MARGIN		300				// us, budget
#define LATE_STEP	1000				// us, after a late row
#define BUDGET_MAX	12000
#define START_PEAK	3000				// new game
#define PEAK_DECAY	10				// peak -= peak >> n per frame
#define IDLE_SLACK	3000				// us before release
#define SAMPLE_ROWS	32				// raster sample every n rows

static u32 HvsRead (unsigned nOffset)
{
	return read32 (HVS_BASE + nOffset);
}

// 1 MHz system timer, 64 bit
u64 CRace::Ticks (void)
{
	u32 nHi = read32 (ARM_SYSTIMER_CHI), nLo = read32 (ARM_SYSTIMER_CLO);
	const u32 nHi2 = read32 (ARM_SYSTIMER_CHI);
	if (nHi2 != nHi)
	{
		nHi = nHi2;
		nLo = read32 (ARM_SYSTIMER_CLO);
	}
	return (u64) nHi << 32 | nLo;
}

static u64 ReadTicks (void)
{
	return CRace::Ticks ();
}

CRace::CRace (void)
:	m_Raster (HvsRead, ReadTicks, 1000000),
	m_bReady (FALSE),
	m_nTop (0),
	m_nK (1),
	m_nFrame (0),
	m_nRelease (0),
	m_bReleased (FALSE),
	m_bLate (FALSE),
	m_nBudget (START_PEAK),
	m_nBudgetPeak (0),
	m_nWait (0),
	m_pIdle (0),
	m_nNeed (0),
	m_nPadsAt (0)
{
	memset (&m_Stats, 0, sizeof m_Stats);
}

// channel lines: composite 240/480, HDMI 720 or 960 (1080p, borders off)
boolean CRace::Setup (unsigned nDispW, unsigned nDispH, unsigned nFbH, unsigned nTop, unsigned nK,
		      char *pReport, size_t nSize)
{
	unsigned nLines = nDispH;
	boolean bOK = m_Raster.Probe (nDispW, nLines, pReport, nSize);
	if (!bOK)
	{
		nLines = nFbH;
		bOK = m_Raster.Probe (nDispW, nLines, pReport, nSize);
	}
	if (bOK)
	{
		// from the HVS when its plane is the picture the firmware reports
		// (1080p: 960 lines from line 60, 4 a row; nLines is then 960)
		if (nK && nK * nFbH == nLines)
		{
			m_nTop = nTop;
			m_nK = nK;
		}
		else						// 720p: 3
		{
			m_nTop = 0;
			m_nK = nLines >= 2 * nFbH ? nLines / nFbH : 1;
		}
		bOK = m_Raster.Calibrate (CAL_FRAMES, pReport, nSize);
	}
	m_bReady = bOK;
	return bOK;
}

void CRace::WaitUntil (u64 nTime)
{
	const u64 nStart = Ticks ();
	if ((s64) (nStart - nTime) >= 0)
	{
		return;
	}
	while ((s64) (Ticks () - nTime) < 0)
	{
		m_Raster.Sample ();
	}
	m_nWait += Ticks () - nStart;
}

// first frame: TV frame after next
void CRace::Start (boolean bResume)
{
	m_nFrame = m_Raster.FrameAt (Ticks ()) + 2;
	m_bReleased = FALSE;
	if (!bResume)
	{
		m_nBudgetPeak = START_PEAK;
		m_nBudget = m_nBudgetPeak + m_nBudgetPeak / 4 + MARGIN;
	}
	m_nRelease = 0;
	m_nNeed = 0;
	m_nPadsAt = 0;
}

void CRace::RowBegin (unsigned y)
{
	if (y < GAME_Y || y >= GAME_Y + GAME_H)
	{
		return;
	}
	// all its HVS lines read: the next row's first line begun
	WaitUntil (m_Raster.Origin (m_nFrame - 1) + (u64) m_Raster.ComposeOffset (Line (y + 1)));
}

boolean CRace::RowEnd (unsigned y)
{
	if (y < GAME_Y || y >= GAME_Y + GAME_H)
	{
		return FALSE;
	}
	RowStats (y, Ticks ());
	if (y % SAMPLE_ROWS == 0)
	{
		m_Raster.Sample ();
	}
	if (y != GAME_Y + GAME_H - 1)
	{
		return FALSE;
	}
	UpdateBudget ();
	m_Raster.EndFrame ();
	NextFrame ();
	return TRUE;
}

// late rows, pads latency, this frame's need
void CRace::RowStats (unsigned y, u64 nNow)
{
	if (y == GAME_Y && m_nPadsAt)
	{
		const s64 nPads = (s64) (Deadline (m_nFrame, y) - m_nPadsAt);
		m_Stats.nPadsUs += nPads > 0 ? (unsigned) nPads : 0;
		m_Stats.nPadsN++;
		m_nPadsAt = 0;
	}
	const s64 nLate = (s64) (nNow - Deadline (m_nFrame, y));
	if (nLate > 0)
	{
		m_bLate = TRUE;
		if ((unsigned) nLate > m_Stats.nLateUs)
		{
			m_Stats.nLateUs = (unsigned) nLate;
			m_Stats.nLateRow = y;
		}
	}
	if (m_nRelease)
	{
		// need: release lead over row 0's deadline for this row to be in time
		const s64 nNeed = (s64) (nNow - m_nRelease)
				- (s64) (m_Raster.ComposeOffset (Line (y)) - m_Raster.ComposeOffset (Line (GAME_Y)));
		if (nNeed > m_nNeed)
		{
			m_nNeed = nNeed;
		}
	}
}

// peak: up at once, decays ~17 s; late: step up
void CRace::UpdateBudget (void)
{
	if (m_nRelease)
	{
		const u64 nNeed = m_nNeed > 0 ? (u64) m_nNeed : 0;
		m_nBudgetPeak -= m_nBudgetPeak >> PEAK_DECAY;
		if (nNeed > m_nBudgetPeak) m_nBudgetPeak = nNeed;
	}
	m_nNeed = 0;
	m_Stats.nFrames++;
	if (m_bLate)
	{
		m_Stats.nLateFrames++;
		if (m_nBudgetPeak < m_nBudget + LATE_STEP) m_nBudgetPeak = m_nBudget + LATE_STEP;
	}
	m_bLate = FALSE;
	m_nBudget = m_nBudgetPeak + m_nBudgetPeak / 4 + MARGIN;
	if (m_nBudget > BUDGET_MAX) m_nBudget = BUDGET_MAX;
}

// idle work if time, then wait for the release; too late: skip a TV frame
void CRace::NextFrame (void)
{
	s64 nNext = m_nFrame + 1;
	u64 nGo = Deadline (nNext, GAME_Y) - m_nBudget;
	if (m_pIdle && (s64) (nGo - Ticks ()) > IDLE_SLACK)
	{
		const u64 nStart = Ticks ();
		m_pIdle ();
		const unsigned nIdle = (unsigned) (Ticks () - nStart);
		m_Stats.nIdleUs = nIdle > m_Stats.nIdleUs ? nIdle : m_Stats.nIdleUs;
	}
	if ((s64) (Ticks () - (nGo + m_nBudget / 2)) > 0)
	{
		nNext++;
		m_Stats.nSkips++;
		nGo += m_Raster.Period ();
	}
	WaitUntil (nGo);
	m_nFrame = nNext;
	m_nRelease = Ticks ();
	m_bReleased = TRUE;
}

// no last row (mode change): restart
void CRace::FrameEnd (void)
{
	if (!m_bReleased)
	{
		Start ();
	}
	m_bReleased = FALSE;
}

void CRace::TakeStats (TStats *pStats)
{
	*pStats = m_Stats;
	pStats->nBudgetUs = (unsigned) m_nBudget;
	pStats->nPadsUs = m_Stats.nPadsN ? m_Stats.nPadsUs / m_Stats.nPadsN : 0;
	memset (&m_Stats, 0, sizeof m_Stats);
}
