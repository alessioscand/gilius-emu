/*
 * gilius - the menus (see ui.h)
 */
#include "ui.h"
#include "fonts.h"
#include "video.h"
#include <circle/util.h>

extern "C" int snprintf (char *pBuffer, size_t nSize, const char *pFormat, ...);

#define OX	((GAME_W - UI_W) / 2)		// UI origin in the buffer
#define OY	((GAME_H - UI_H) / 2)

// petrol panels, teal band
#define C_FRAME1	0xC8D6D8u		// panel frame
#define C_FRAME2	0x4E6468u		// outline, separators
#define C_PANEL		0x05161Au
#define C_BAND		0x13525Au		// selected row
#define C_CURSOR	0xFF5050u
#define C_TITLE		0xF8F8F8u
#define C_DIM		0x96A8ABu		// labels, other rows
#define C_POWER		0xFF5050u
#define C_HINT		0xD2D2D2u		// button hint text
#define MENU_FONT	g_FontYouSquared
#define LIST_FONT	g_FontCyberwire

#define BACKDROP_DIM	30			// % of the paused game
#define FOOTER_DIM	60			// % of C_DIM
#define MENU_GAP	7			// between blocks
#define ROW_STEP	15			// menu row pitch
#define BUTTONS_H	13			// button disc, px
// panel heights; PANEL_FIT rounds up; all in the CRT title safe area
#define LIST_H		147
#define BOX_H		71
#define LOADING_H	67
#define MESSAGE_H	91
#define MAPPING_H	177
#define PANEL_STEP	20
#define PANEL_FIT(n)	(((n) + PANEL_STEP - 1) / PANEL_STEP * PANEL_STEP)

// game list
#define LIST_X		42			// scroll window
#define LIST_W		(UI_W - 2 * LIST_X)
#define LIST_CHARS	28			// other rows cut here
#define LIST_ROWS	4			// above and below
#define BAND_Y		67			// from the panel top
#define BAND_H		23
#define FADE_W		12			// edge fade: 3 steps
#define SCROLL_PAUSE	90			// frames

static const u8 s_Ellipsis[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x92, 0x00};

static const char *const s_Credits[][2] =
{
	{"PICODRIVE", "NOTAZ, IRIXXXX"},
	{"68000",  "CYCLONE - DAVE, NOTAZ"},
	{"Z80",    "DRZ80 - REESY, FLUBBA"},
	{"FM",     "MAME - T.SATOH"},
	{"CIRCLE", "R.STANGE"},
	{"FONT",   "ZX ORIGINS - D.GUARD"},
};
#define CREDITS	(sizeof s_Credits / sizeof s_Credits[0])

CUI::CUI (void)
:	m_nClipX0 (0),
	m_nClipX1 (UI_W)
{
	memset (m_Buf, 0, sizeof m_Buf);
	memset (m_Snapshot, 0, sizeof m_Snapshot);
}

const unsigned char (*CUI::InfoFont (void))[8]
{
	return g_FontLander;
}

void CUI::Pixel (int x, int y, u32 c)
{
	if (x >= m_nClipX0 && x < m_nClipX1 && y >= 0 && y < UI_H)
	{
		m_Buf[(y + OY) * GAME_W + x + OX] = c;
	}
}

void CUI::Fill (int x, int y, int w, int h, u32 c)
{
	for (int j = y; j < y + h; j++)
	{
		for (int i = x; i < x + w; i++)
		{
			Pixel (i, j, c);
		}
	}
}

u32 CUI::Dim (u32 c, unsigned nPercent)
{
	return ((((c >> 16) & 0xFF) * nPercent / 100) << 16)
	     | ((((c >> 8) & 0xFF) * nPercent / 100) << 8)
	     | (((c & 0xFF) * nPercent / 100));
}

// c over b, nPercent of c
static u32 Mix (u32 c, u32 b, unsigned nPercent)
{
	return CUI::Dim (c, nPercent) + CUI::Dim (b, 100 - nPercent);
}

// paused game (dimmed) or black
void CUI::Backdrop (boolean bOverGame)
{
	if (bOverGame)
	{
		memcpy (m_Buf, m_Snapshot, sizeof m_Buf);
	}
	else
	{
		memset (m_Buf, 0, sizeof m_Buf);
	}
}

void CUI::SnapshotGame (const u16 *pPage, unsigned nPitch)
{
	for (unsigned y = 0; y < GAME_H; y++)
	{
		for (unsigned x = 0; x < GAME_W; x++)
		{
			m_Snapshot[y * GAME_W + x] = Dim (Rgb888 (pPage[y * nPitch + x]), BACKDROP_DIM);
		}
	}
}

void CUI::Panel (int x0, int y0, int x1, int y1)
{
	Fill (x0, y0, x1 - x0 + 1, y1 - y0 + 1, C_FRAME1);
	Fill (x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1, C_PANEL);
}

void CUI::Separator (int x0, int x1, int y)
{
	Fill (x0 + 8, y, x1 - x0 - 15, 1, C_FRAME2);
}

// menu or list font, capitals; black shadow
void CUI::Text (int x, int y, const char *s, u32 c, unsigned nTall, boolean bList)
{
	for (unsigned i = 0; s[i] != '\0'; i++)
	{
		unsigned ch = (unsigned char) s[i];
		const boolean bEllipsis = ch == (unsigned char) UI_ELLIPSIS[0];
		if (!bEllipsis && (ch < 32 || ch >= 128)) ch = '?';
		if (ch >= 'a' && ch <= 'z') ch -= 32;
		const u8 *pGlyph = bEllipsis ? s_Ellipsis : (bList ? LIST_FONT[ch - 32] : MENU_FONT[ch - 32]);
		for (int pass = 0; pass < 2; pass++)		// shadow, then glyph
		{
			const int d = pass == 0 ? 1 : 0;
			const u32 col = pass == 0 ? 0x000000 : c;
			for (unsigned r = 0; r < 8; r++)
			{
				for (unsigned k = 0; k < 8; k++)
				{
					if (pGlyph[r] & (0x80 >> k))
					{
						for (unsigned t = 0; t < nTall; t++)
						{
							Pixel (x + (int) (i * 8 + k) + d, y + (int) (r * nTall + t) + d, col);
						}
					}
				}
			}
		}
	}
}

void CUI::CText (int y, const char *s, u32 c, unsigned nTall, boolean bList)
{
	Text ((UI_W - (int) strlen (s) * 8) / 2, y, s, c, nTall, bList);
}

// selected title (double height) centred in the band on caps and digits
int CUI::SelectedY (int y0) const
{
	int nTop = 7, nBottom = 0;
	for (const char *p = "0123456789ABCDEFGHIKLMNOPRSTUVWXYZ"; *p != '\0'; p++)
	{
		for (int r = 0; r < 8; r++)
		{
			if (LIST_FONT[(unsigned char) *p - 32][r])
			{
				if (r < nTop) nTop = r;
				if (r > nBottom) nBottom = r;
			}
		}
	}
	const int nH = (nBottom - nTop + 1) * 2 + 1;
	return y0 + BAND_Y + 1 + (BAND_H - 2 - nH) / 2 - nTop * 2;
}

// button icons: disc + letter; A red, B yellow, C green, X blue, Y violet, Z orange
static const char s_Letters[] = "ABCXYZ";
static const u32 ButtonColor[6] = {0xDC2828, 0xF0C81E, 0x28B446, 0x325AE6, 0x9646D2, 0xF07828};
static const u32 ButtonInk[6]   = {0xFFFFFF, 0x281E00, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
static const char *const ButtonGlyph[6][7] =
{
	{".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"},
	{"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."},
	{".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."},
	{"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"},
	{"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."},
	{"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}
};

static int ButtonOf (char c)
{
	const char *p = c ? strchr (s_Letters, c) : 0;
	return p ? (int) (p - s_Letters) : -1;
}

void CUI::ButtonIcon (int x, int y, char cButton)
{
	const int b = ButtonOf (cButton);
	if (b < 0)
	{
		return;
	}
	static const char *const Disc[13] =
	{
		"....#####....", "..##ooooo##..", ".#ooooooooo#.", ".#ooooooooo#.",
		"#ooooooooooo#", "#ooooooooooo#", "#ooooooooooo#", "#ooooooooooo#",
		"#ooooooooooo#", ".#ooooooooo#.", ".#ooooooooo#.", "..##ooooo##..",
		"....#####....",
	};
	for (int j = 0; j < 13; j++)
	{
		for (int i = 0; i < 13; i++)
		{
			if (Disc[j][i] != '.')
			{
				Pixel (x + i, y + j, Disc[j][i] == '#' ? 0x000000 : ButtonColor[b]);
			}
		}
	}
	for (int r = 0; r < 7; r++)
	{
		for (int k = 0; k < 5; k++)
		{
			if (ButtonGlyph[b][r][k] == '#')
			{
				Pixel (x + 4 + k, y + 3 + r, ButtonInk[b]);
			}
		}
	}
}

// hint bar: icon + text per button
void CUI::Buttons (int y, const TButtonHint *pHints, unsigned nHints)
{
	const int nGap = 24;
	int nW = 0;
	for (unsigned i = 0; i < nHints; i++)
	{
		const int nIcon = pHints[i].cButton == 'S' ? 6 * 8 + 4 : 13;
		nW += nIcon + 4 + (int) strlen (pHints[i].pText) * 8 + (i ? nGap : 0);
	}
	int x = (UI_W - nW) / 2;
	for (unsigned i = 0; i < nHints; i++)
	{
		int nIcon = 13;
		if (pHints[i].cButton == 'S')
		{
			Text (x, y + 3, "SELECT", UI_VALUE);
			nIcon = 6 * 8 + 4;
		}
		else
		{
			ButtonIcon (x, y, pHints[i].cButton);
		}
		Text (x + nIcon + 4, y + 3, pHints[i].pText, C_HINT);
		x += nIcon + 4 + (int) strlen (pHints[i].pText) * 8 + nGap;
	}
}

// ---- the game list ---------------------------------------------------------

// > nMax chars: cut at a word, then "..."
static void CutAtWord (char *pOut, const char *pName, unsigned nMax)
{
	const size_t nLen = strlen (pName);
	if (nLen <= nMax)
	{
		memcpy (pOut, pName, nLen + 1);
		return;
	}
	unsigned nCut = nMax - 1;
	while (nCut > 0 && pName[nCut] != ' ') nCut--;
	if (nCut == 0) nCut = nMax - 1;
	while (nCut > 0 && strchr (" -,:", pName[nCut - 1])) nCut--;
	memcpy (pOut, pName, nCut);
	pOut[nCut] = UI_ELLIPSIS[0];
	pOut[nCut + 1] = '\0';
}

// pause, 1 px per 2 frames, pause, back
static int ScrollOffset (int nExtra, unsigned nTicks)
{
	const unsigned nPause = SCROLL_PAUSE, nRun = (unsigned) nExtra * 2;
	unsigned t = nTicks % (2 * (nPause + nRun));
	if (t < nPause) return 0;
	t -= nPause;
	if (t < nRun) return (int) (t / 2);
	t -= nRun;
	if (t < nPause) return nExtra;
	return nExtra - (int) ((t - nPause) / 2);
}

// double frame, band
void CUI::ListFrame (int y0, int nListH)
{
	Panel (32, y0, UI_W - 33, y0 + nListH - 1);
	Fill (33, y0 + 1, UI_W - 66, 1, C_FRAME1);
	Fill (33, y0 + nListH - 2, UI_W - 66, 1, C_FRAME1);
	Fill (33, y0 + 1, 1, nListH - 2, C_FRAME1);
	Fill (UI_W - 34, y0 + 1, 1, nListH - 2, C_FRAME1);
	Fill (34, y0 + BAND_Y, UI_W - 68, BAND_H, C_BAND);
	Fill (34, y0 + BAND_Y, UI_W - 68, 1, C_FRAME2);
	Fill (34, y0 + BAND_Y + BAND_H - 1, UI_W - 68, 1, C_FRAME2);
}

// double height; too long: scrolls in LIST_X..LIST_W, edges fade 25/50/75%
void CUI::ListSelected (int y0, const char *pName, unsigned nTicks)
{
	const int yT = SelectedY (y0);
	const int nExtra = (int) strlen (pName) * 8 - LIST_W;
	if (nExtra <= 0)
	{
		CText (yT, pName, UI_WHITE, 2, TRUE);
		return;
	}
	m_nClipX0 = LIST_X;
	m_nClipX1 = LIST_X + LIST_W;
	Text (LIST_X - ScrollOffset (nExtra, nTicks), yT, pName, UI_WHITE, 2, TRUE);
	m_nClipX0 = 0;
	m_nClipX1 = UI_W;
	for (int y = y0 + BAND_Y + 1; y < y0 + BAND_Y + BAND_H - 1; y++)
	{
		u32 *pRow = &m_Buf[(y + OY) * GAME_W + OX];
		for (int i = 0; i < FADE_W; i++)
		{
			const unsigned nPct = (unsigned) (i / (FADE_W / 3) + 1) * 25;
			u32 *pL = &pRow[LIST_X + i], *pR = &pRow[LIST_X + LIST_W - 1 - i];
			*pL = Mix (*pL, C_BAND, nPct);
			*pR = Mix (*pR, C_BAND, nPct);
		}
	}
}

void CUI::DrawList (const TGameEntry *pGames, unsigned nCount, unsigned nSel,
		    boolean bOverGame, unsigned nTicks)
{
	Backdrop (bOverGame);
	const int nListH = PANEL_FIT (LIST_H);
	const int y0 = (UI_H - (nListH + MENU_GAP + BUTTONS_H)) / 2;
	ListFrame (y0, nListH);

	for (int k = -LIST_ROWS; k <= LIST_ROWS; k++)
	{
		const int i = (int) nSel + k;
		if (i < 0 || i >= (int) nCount)
		{
			continue;
		}
		if (k == 0)
		{
			ListSelected (y0, pGames[i].Name, nTicks);
			continue;
		}
		char Name[sizeof pGames[0].Name + 1];		// others: cut, fading out
		CutAtWord (Name, pGames[i].Name, LIST_CHARS);
		const int nFade = 100 - (k < 0 ? -k : k) * 18;
		CText (y0 + 78 + k * 11 + (k > 0 ? 8 : -8) - 4, Name, Dim (C_DIM, (unsigned) nFade), 1, TRUE);
	}

	// version, position
	char Count[16];
	snprintf (Count, sizeof Count, "%u/%u", nSel + 1, nCount);
	Text (UI_W - 38 - (int) strlen (Count) * 8, y0 + 147, Count, UI_VALUE, 1, TRUE);
	Text (38, y0 + 147, "GILIUS " PROJECT_VERSION, UI_VALUE, 1, TRUE);

	static const TButtonHint Hints[2] = {{'A', "START GAME"}, {'S', "OPTIONS"}};
	Buttons (y0 + nListH + MENU_GAP, Hints, 2);
}

// ---- panels ----------------------------------------------------------------

void CUI::DrawPanelMenu (boolean bOverGame, const char *pTitle,
			 const TMenuItem *pItems, unsigned nItems, unsigned nSel,
			 const char *pMessage, u32 nMessageColor,
			 const TButtonHint *pHints, unsigned nHints)
{
	Backdrop (bOverGame);

	const int nStep = ROW_STEP;
	const int nInner = 22 + (int) nItems * nStep + 22 + 9;	// title, rows, message
	const int nPanelH = PANEL_FIT (nInner);
	const int yP = (UI_H - (nPanelH + MENU_GAP + BUTTONS_H)) / 2;
	const int y0 = yP + (nPanelH - nInner) / 2;
	const int x0 = 42, x1 = UI_W - 43;
	Panel (x0, yP, x1, yP + nPanelH - 1);

	char Title[34];
	CutAtWord (Title, pTitle, 25);
	CText (y0 + 10, Title, C_TITLE);
	Separator (x0, x1, y0 + 22);

	for (unsigned n = 0; n < nItems; n++)
	{
		const int y = y0 + 32 + (int) n * nStep;
		const boolean bSel = n == nSel;
		if (bSel)
		{
			Fill (x0 + 8, y - 3, x1 - x0 - 15, 13, C_BAND);
			for (int t = 0; t < 4; t++)		// cursor
			{
				Fill (x0 + 12 + t, y + t, 1, 8 - 2 * t, C_CURSOR);
			}
		}
		u32 nColor = pItems[n].bDisabled ? Dim (C_DIM, 55) : (bSel ? UI_WHITE : C_DIM);
		if (!pItems[n].bDisabled && !bSel && strcmp (pItems[n].pLabel, "POWER OFF") == 0)
		{
			nColor = C_POWER;
		}
		Text (x0 + 22, y, pItems[n].pLabel, nColor);
		if (pItems[n].pValue)
		{
			const u32 nVal = pItems[n].bDisabled ? Dim (C_DIM, 45) : (bSel ? UI_WHITE : Dim (C_DIM, 75));
			Text (x1 - 10 - (int) strlen (pItems[n].pValue) * 8, y, pItems[n].pValue, nVal);
		}
	}

	if (pMessage && pMessage[0])
	{
		Text (x0 + 22, y0 + 32 + (int) nItems * nStep + 4, pMessage, nMessageColor);
	}
	Buttons (yP + nPanelH + MENU_GAP, pHints, nHints);
}

void CUI::DrawBox (boolean bOverGame, const char *pLine, const TButtonHint *pHint)
{
	Backdrop (bOverGame);
	const int y0 = (UI_H - BOX_H) / 2;
	const int yP = (UI_H - PANEL_FIT (BOX_H)) / 2;
	Panel (62, yP, UI_W - 63, yP + PANEL_FIT (BOX_H) - 1);
	CText (y0 + (pHint ? 19 : 31), pLine, UI_WHITE);
	if (pHint) Buttons (y0 + 37, pHint, 1);
}

void CUI::DrawLoading (const char *pName, unsigned nPercent)
{
	Backdrop (FALSE);

	// long title: two lines of 26, split at a space
	const unsigned nMax = 26;
	char Line1[34], Line2[34];
	Line2[0] = '\0';
	if (strlen (pName) <= nMax)
	{
		strncpy (Line1, pName, sizeof Line1 - 1);
		Line1[sizeof Line1 - 1] = '\0';
	}
	else
	{
		unsigned nCut = nMax;
		while (nCut > 0 && pName[nCut] != ' ') nCut--;
		if (nCut == 0) nCut = nMax;
		memcpy (Line1, pName, nCut);
		Line1[nCut] = '\0';
		const char *pRest = pName + nCut;
		while (*pRest == ' ') pRest++;
		strncpy (Line2, pRest, nMax);
		Line2[nMax] = '\0';
	}
	const int dy = Line2[0] ? 6 : 0, y0 = (UI_H - LOADING_H) / 2, nPanelH = PANEL_FIT (LOADING_H + 2 * dy);
	const int yP = (UI_H - nPanelH) / 2;
	Panel (32, yP, UI_W - 33, yP + nPanelH - 1);
	CText (y0 + 14 - dy, "LOADING", C_TITLE);
	CText (y0 + 28 - dy, Line1, UI_WHITE);
	if (Line2[0])
	{
		CText (y0 + 40 - dy, Line2, UI_WHITE);
	}
	const int nBarW = UI_W - 96, yBar = y0 + 46 + dy;
	Fill (48, yBar, nBarW, 8, C_FRAME2);
	Fill (49, yBar + 1, nBarW - 2, 6, C_PANEL);
	Fill (49, yBar + 1, (nBarW - 2) * (int) (nPercent > 100 ? 100 : nPercent) / 100, 6, C_TITLE);
}

void CUI::DrawMessage (const char *pTitle, const char *pLine1, const char *pLine2)
{
	Backdrop (FALSE);
	const int y0 = (UI_H - MESSAGE_H) / 2;
	const int yP = (UI_H - PANEL_FIT (MESSAGE_H)) / 2;
	Panel (32, yP, UI_W - 33, yP + PANEL_FIT (MESSAGE_H) - 1);
	int nH = 8;
	if (pLine1) nH += 22;
	if (pLine2) nH += pLine1 ? 16 : 22;
	int y = y0 + 45 - nH / 2;
	CText (y, pTitle, UI_ERR);
	y += 22;
	if (pLine1)
	{
		CText (y, pLine1, UI_WHITE);
		y += 16;
	}
	if (pLine2) CText (y, pLine2, C_DIM);
}

// ---- controls set-up -------------------------------------------------------

void CUI::DrawMapping (boolean bOverGame, const char *pTitle, int nStep,
		       const char *const *pValues, const char *pFooter)
{
	Backdrop (bOverGame);

	const int x0 = 42, x1 = UI_W - 43, y0 = (UI_H - MAPPING_H) / 2;
	const int yP = (UI_H - PANEL_FIT (MAPPING_H)) / 2;
	Panel (x0, yP, x1, yP + PANEL_FIT (MAPPING_H) - 1);
	CText (y0 + 10, pTitle, C_TITLE);
	Separator (x0, x1, y0 + 22);

	// slots in bit order, rows in asking order
	static const char *const Names[8] = {"A", "B", "C", "X", "START", "SELECT", "Y", "Z"};
	static const char cButton[8] = {'A', 'B', 'C', 'X', 0, 0, 'Y', 'Z'};
	static const int SlotOfRow[8] = {0, 1, 2, 3, 6, 7, 5, 4};
	const int nRowY = y0 + 52, nPitch = 13, nPressY = y0 + 30;

	if (nStep >= 0 && nStep < 8)
	{
		const char *pName = Names[nStep];
		const int x = (UI_W - (6 + (int) strlen (pName)) * 8) / 2;
		const int b = ButtonOf (cButton[nStep]);
		Text (x, nPressY, "PRESS ", UI_WHITE, 2);
		Text (x + 48, nPressY, pName, b >= 0 ? ButtonColor[b] : UI_VALUE, 2);
	}
	else
	{
		CText (nPressY, "SAVED", UI_OK, 2);
	}
	for (int r = 0; r < 8; r++)
	{
		const int y = nRowY + r * nPitch, i = SlotOfRow[r];
		const boolean bSel = i == nStep;
		if (bSel)
		{
			Fill (x0 + 8, y - 1, x1 - x0 - 15, nPitch - 1, C_BAND);
		}
		if (cButton[i])
		{
			ButtonIcon (x0 + 20, y, cButton[i]);
		}
		else
		{
			Text (x0 + 20, y + 3, i == 4 ? "START" : "SELECT / MODE", bSel ? UI_WHITE : C_DIM);
		}
		const char *pValue = bSel ? "?" : pValues[i];
		if (pValue && pValue[0])
		{
			Text (x1 - 10 - (int) strlen (pValue) * 8, y + 3, pValue, bSel ? UI_VALUE : Dim (C_DIM, 85));
		}
	}
	if (pFooter && pFooter[0])
	{
		CText (y0 + 163, pFooter, Dim (C_DIM, FOOTER_DIM));
	}
}

// ---- credits ---------------------------------------------------------------

void CUI::DrawCredits (void)
{
	memcpy (m_Buf, m_Snapshot, sizeof m_Buf);

	const int nContent = 30 + 12 * (int) (CREDITS + 1) + 4;
	const int nPanelH = PANEL_FIT (nContent);
	const int yP = (UI_H - (nPanelH + MENU_GAP + BUTTONS_H)) / 2;
	int nRow = 14 + 1 + 6;			// widest row, chars
	for (unsigned i = 0; i < CREDITS; i++)
	{
		const int n = (int) (strlen (s_Credits[i][0]) + 2 + strlen (s_Credits[i][1]));
		if (n > nRow) nRow = n;
	}
	int x0 = (UI_W - (nRow * 8 + 20)) / 2;
	if (x0 > 20) x0 = 20;
	if (x0 < 4) x0 = 4;
	const int x1 = UI_W - 1 - x0, y0 = yP + (nPanelH - nContent) / 2;
	Panel (x0, yP, x1, yP + nPanelH - 1);

	CText (y0 + 8, "GILIUS " PROJECT_VERSION, C_TITLE);
	Separator (x0, x1, y0 + 20);
	Text (x0 + 10, y0 + 30, "AUTHOR", C_TITLE);
	Text (x1 - 9 - 8 * 14, y0 + 30, "A.SCANDEREBECH", C_DIM);
	for (unsigned i = 0; i < CREDITS; i++)
	{
		const int y = y0 + 42 + (int) i * 12;
		Text (x0 + 10, y, s_Credits[i][0], C_TITLE);
		Text (x1 - 9 - 8 * (int) strlen (s_Credits[i][1]), y, s_Credits[i][1], C_DIM);
	}
	static const TButtonHint Close = {'B', "CLOSE"};
	Buttons (yP + nPanelH + MENU_GAP, &Close, 1);
}
