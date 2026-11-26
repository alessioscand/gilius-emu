/*
 * gilius - menu screens: UI_W x UI_H, centred, 0xRRGGBB;
 * over the paused game (dimmed) or black.
 */
#ifndef GILIUS_UI_H
#define GILIUS_UI_H

#include <circle/types.h>
#include "project.h"

#define UI_W		304
#define UI_H		224
#define UI_ELLIPSIS	"\x1F"		// "..." as one char

#define UI_WHITE	0xF8F8F8u
#define UI_OK		0x6EBE6Eu
#define UI_WARN		0xF0C828u
#define UI_ERR		0xFF6E6Eu
#define UI_VALUE	0x37D6D6u

struct TMenuItem
{
	const char	*pLabel;
	const char	*pValue;	// 0 none
	boolean		 bDisabled;
};

struct TButtonHint
{
	char		 cButton;	// A B C X Y Z, 'S' = SELECT
	const char	*pText;
};

struct TGameEntry
{
	char	Name[64];		// shown
	char	File[80];		// on SD
};

class CUI
{
public:
	CUI (void);

	u32 *GetBuffer (void)		{ return m_Buf; }

	void DrawList (const TGameEntry *pGames, unsigned nCount, unsigned nSel,
		       boolean bOverGame, unsigned nTicks);
	void SnapshotGame (const u16 *pPage, unsigned nPitch);	// backdrop
	void DrawPanelMenu (boolean bOverGame, const char *pTitle,
			    const TMenuItem *pItems, unsigned nItems, unsigned nSel,
			    const char *pMessage, u32 nMessageColor,
			    const TButtonHint *pHints, unsigned nHints);
	void DrawBox (boolean bOverGame, const char *pLine, const TButtonHint *pHint);
	// nStep: slot asked (A B C X START SELECT Y Z); 8 = saved
	void DrawMapping (boolean bOverGame, const char *pTitle, int nStep,
			  const char *const *pValues, const char *pFooter);
	void DrawLoading (const char *pName, unsigned nPercent);
	void DrawCredits (void);
	void DrawMessage (const char *pTitle, const char *pLine1, const char *pLine2);	// pLine2 may be 0

	static u32 Dim (u32 c, unsigned nPercent);

	static const unsigned char (*InfoFont (void))[8];	// status, toasts

private:
	void Pixel (int x, int y, u32 c);
	void Fill (int x, int y, int w, int h, u32 c);
	void Backdrop (boolean bOverGame);
	void Panel (int x0, int y0, int x1, int y1);
	void Separator (int x0, int x1, int y);
	void Text (int x, int y, const char *s, u32 c, unsigned nTall = 1, boolean bList = FALSE);
	void CText (int y, const char *s, u32 c, unsigned nTall = 1, boolean bList = FALSE);
	void Buttons (int y, const TButtonHint *pHints, unsigned nHints);
	void ButtonIcon (int x, int y, char cButton);
	int SelectedY (int y0) const;
	void ListFrame (int y0, int nListH);
	void ListSelected (int y0, const char *pName, unsigned nTicks);

	u32	m_Buf[GAME_W * GAME_H];
	u32	m_Snapshot[GAME_W * GAME_H];
	int	m_nClipX0, m_nClipX1;
};

#endif
