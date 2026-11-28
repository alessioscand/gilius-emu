/*
 * gilius - menus: list, OPTIONS, CONTROLS, power off, credits
 */
#include "kernel.h"
#include "emu.h"

#define REPEAT_DELAY	20		// frames before auto-repeat
#define REPEAT_RATE	4		// frames per repeat
#define LIST_PAGE	8		// left / right jump
#define CHOOSE_FRAMES	(10 * FPS)	// CONTROLS: wait for a pad
#define POWER_SECONDS	3
#define MAP_STEPS	(MAP_COUNT - MAP_FIRST_BUTTON)
#define MAP_DONE	MAP_STEPS	// DrawMapping: "SAVED"

void CKernel::ShowUI (void)
{
	m_Video.Present (m_pUI->GetBuffer ());
	m_Video.WaitForVSync ();
}

// ---- game list ---------------------------------------------------------------

// -1: nothing started
int CKernel::RunList (unsigned nSel)
{
	u32 nPrev = ~0u;			// wait for release
	unsigned nRepeat = 0, nFrame = 0, nTicks = 0, nShown = nSel;
	while (1)
	{
		if (nFrame++ % POLL_FRAMES == 0)
		{
			m_pInput->UpdateDevices ();
			const int nPad = m_pInput->GetUnmappedPad ();
			if (nPad >= 0)
			{
				RunMapping ((unsigned) nPad);	// new pad: set up first
				nPrev = ~0u;
				continue;
			}
		}
		if (m_nGames == 0)
		{
			m_pUI->DrawMessage ("NO GAMES", "PUT YOUR ROMS IN", "THE GILIUS FOLDER");
			ShowUI ();
			if (nFrame > FPS && (m_pInput->GetAny () & BTN_SELECT))
			{
				RunOptions ();
			}
			continue;
		}

		u32 n = m_pInput->GetAny ();
		const u32 nNew = n & ~nPrev;
		u32 nMove = nNew;
		if (n & (BTN_UP | BTN_DOWN))
		{
			if (++nRepeat > REPEAT_DELAY && nRepeat % REPEAT_RATE == 0)
			{
				nMove |= n & (BTN_UP | BTN_DOWN);
			}
		}
		else
		{
			nRepeat = 0;
		}
		if ((nMove & BTN_UP) && nSel > 0)		nSel--;
		if ((nMove & BTN_DOWN) && nSel + 1 < m_nGames)	nSel++;
		if (nNew & BTN_LEFT)	nSel = nSel >= LIST_PAGE ? nSel - LIST_PAGE : 0;
		if (nNew & BTN_RIGHT)	nSel = nSel + LIST_PAGE < m_nGames ? nSel + LIST_PAGE : m_nGames - 1;
		if (nNew & (BTN_A | BTN_START))
		{
			return (int) nSel;
		}
		if (nNew & (BTN_SELECT | BTN_MENU))
		{
			RunOptions ();
			n = ~0u;
		}
		nPrev = n;

		nTicks = nSel == nShown ? nTicks + 1 : 0;	// long title scroll
		nShown = nSel;
		m_pUI->DrawList (m_pGames, m_nGames, nSel, m_nLoaded >= 0, nTicks);
		ShowUI ();
	}
}

// ---- OPTIONS -----------------------------------------------------------------

enum { OpSound, OpPad, OpScan, OpSprites, OpControls, OpPower, OpCount };


// the menu's items: SCANLINES only on HDMI
unsigned CKernel::OptionItems (unsigned *pOps)
{
	unsigned n = 0;
	pOps[n++] = OpSound;
	pOps[n++] = OpPad;
	if (m_bHDMI) pOps[n++] = OpScan;
	pOps[n++] = OpSprites;
	pOps[n++] = OpControls;
	pOps[n++] = OpPower;
	return n;
}

void CKernel::RunOptions (void)
{
	unsigned Ops[OpCount];
	const unsigned nItems = OptionItems (Ops);
	unsigned nSel = 0;
	u32 nPrev = ~0u;
	const unsigned nOldModel = m_nModel, nOldScan = m_bScanlines;
	const boolean bOldSix = m_bSixButtons, bOldLimit = m_bSpriteLimit;
	const char *pMsg = "";

	for (unsigned nFrame = 0; ; nFrame++)
	{
		if (nFrame % POLL_FRAMES == 0)
		{
			m_pInput->UpdateDevices ();
		}
		const u32 n = m_pInput->GetAny ();
		const u32 nNew = nPrev == ~0u ? 0 : (n & ~nPrev);
		nPrev = n;
		if (nNew & BTN_UP)	{ nSel = (nSel + nItems - 1) % nItems; pMsg = ""; }
		if (nNew & BTN_DOWN)	{ nSel = (nSel + 1) % nItems; pMsg = ""; }
		if (nNew & (BTN_A | BTN_LEFT | BTN_RIGHT))
		{
			OptionChange (Ops[nSel], nNew, &pMsg);
			if (Ops[nSel] >= OpControls)
			{
				nPrev = ~0u;		// back from a sub-screen
			}
		}
		if (nNew & (BTN_B | BTN_MENU))
		{
			break;
		}
		DrawOptions (Ops, nItems, nSel, pMsg);
		ShowUI ();
	}
	if (m_nModel != nOldModel || m_bSixButtons != bOldSix || m_bScanlines != nOldScan
	    || m_bSpriteLimit != bOldLimit)
	{
		SaveConfig ();
		Log ("Settings: model %u, %u buttons, scanlines %s, sprite limit %s", m_nModel,
		     m_bSixButtons ? 6 : 3, m_bScanlines ? "on" : "off", m_bSpriteLimit ? "on" : "off");
	}
}

void CKernel::OptionChange (unsigned nOp, u32 nNew, const char **ppMsg)
{
	switch (nOp)
	{
	case OpSound:
		m_nModel = 3 - m_nModel;
		emu_set_model ((int) m_nModel);
		break;

	case OpPad:
		m_bSixButtons = !m_bSixButtons;
		emu_set_six_buttons (m_bSixButtons);
		break;

	case OpScan:
		m_bScanlines = !m_bScanlines;
		m_Video.SetScanlines (m_bScanlines);
		break;

	case OpSprites:
		m_bSpriteLimit = !m_bSpriteLimit;
		emu_set_sprite_limit (m_bSpriteLimit);
		break;

	case OpControls:
		if (nNew & BTN_A)
		{
			const int nPad = ChoosePad ();
			if (nPad >= 0)
			{
				RunMapping ((unsigned) nPad);
			}
			else if (m_pInput->GetPadCount () == 0)
			{
				*ppMsg = "CONNECT A GAMEPAD";
			}
		}
		break;

	case OpPower:
		if ((nNew & BTN_A) && PowerOffCountdown ())
		{
			PowerOff ();
		}
		break;
	}
}

void CKernel::DrawOptions (const unsigned *pOps, unsigned nItems, unsigned nSel, const char *pMsg)
{
	TMenuItem Items[OpCount];
	for (unsigned i = 0; i < nItems; i++)
	{
		static const char *const Names[OpCount] = {"SOUND", "PAD", "SCANLINES", "SPRITE LIMIT",
							     "CONTROLS", "POWER OFF"};
		const unsigned nOp = pOps[i];
		Items[i].pLabel = Names[nOp];
		Items[i].pValue = nOp == OpSound ? (m_nModel == 1 ? "MODEL 1" : "MODEL 2")
				: nOp == OpPad ? (m_bSixButtons ? "6 BUTTONS" : "3 BUTTONS")
				: nOp == OpScan ? (m_bScanlines ? "ON" : "OFF")
				: nOp == OpSprites ? (m_bSpriteLimit ? "ON" : "OFF") : 0;
		Items[i].bDisabled = FALSE;
	}
	const unsigned nOp = pOps[nSel];
	if (!pMsg[0])				// no note: help line
	{
		pMsg = nOp == OpSound ? (m_nModel == 1 ? "YM2612, LOW-PASS FILTER" : "YM3438, NO FILTER")
		     : nOp == OpPad ? (m_bSixButtons ? "SOME GAMES WANT 3" : "")
		     : nOp == OpSprites ? (m_bSpriteLimit ? "AS THE CONSOLE" : "FEWER MISSING SPRITES") : "";
	}
	static const TButtonHint Hints[2] = {{'A', "CHANGE"}, {'B', "BACK"}};
	m_pUI->DrawPanelMenu (m_nLoaded >= 0, "OPTIONS", Items, nItems, nSel, pMsg, UI_VALUE,
			      Hints, 2);
}

// ---- CONTROLS ----------------------------------------------------------------

// the only pad, or the one pressed; -1 none
int CKernel::ChoosePad (void)
{
	const unsigned nCount = m_pInput->GetPadCount ();
	if (nCount == 0)
	{
		return -1;
	}
	for (unsigned i = 0; nCount == 1 && i < MAX_PADS; i++)
	{
		if (m_pInput->IsPadConnected (i)) return (int) i;
	}
	boolean bReleased = FALSE;
	for (unsigned f = 0; f < CHOOSE_FRAMES; f++)
	{
		const int nActive = m_pInput->GetActivePad ();
		if (!bReleased)
		{
			bReleased = nActive < 0;
		}
		else if (nActive >= 0)
		{
			return nActive;
		}
		if (m_pInput->GetKeyboard () & BTN_MENU)
		{
			break;
		}
		m_pUI->DrawMessage ("CONTROLS", "PRESS A BUTTON ON THE PAD", "YOU WANT TO SET UP");
		ShowUI ();
	}
	return -1;
}

// asked in screen order; index = map slot - MAP_FIRST_BUTTON
static const unsigned SlotOfStep[MAP_STEPS] = {0, 1, 2, 3, 6, 7, 5, 4};
static const char *const SlotName[MAP_STEPS] = {"A", "B", "C", "X", "START", "SELECT", "Y", "Z"};

struct CKernel::TMapping
{
	u8		 Map[MAP_COUNT];
	char		 Values[MAP_STEPS][16];
	const char	*pValues[MAP_STEPS];
	char		 Title[32], Footer[40];
	boolean		 bOverGame;
};

// buttons in turn, directions automatic; a button already used: "-"
void CKernel::RunMapping (unsigned nSlot)
{
	static TMapping M;
	memset (M.Map, NO_BUTTON, sizeof M.Map);
	for (unsigned i = 0; i < MAP_STEPS; i++)
	{
		M.Values[i][0] = '\0';
		M.pValues[i] = M.Values[i];
	}
	const u16 v = m_pInput->GetVendor (nSlot), p = m_pInput->GetProduct (nSlot);
	snprintf (M.Title, sizeof M.Title, "CONTROLS  PLAYER %u", m_pInput->GetPlayerOfPad (nSlot) + 1);
	snprintf (M.Footer, sizeof M.Footer, "PAD %04X:%04X", v, p);
	M.bOverGame = m_nLoaded >= 0;

	if (!CaptureMapping (nSlot, &M))
	{
		return;
	}
	m_pInput->SetMap (nSlot, M.Map);
	SavePads ();
	Log ("Controls of pad %04x:%04x saved", v, p);
	for (unsigned i = 0; i < MAP_STEPS; i++)
	{
		Log ("  %s = %s", SlotName[SlotOfStep[i]], M.Values[SlotOfStep[i]]);
	}
	for (unsigned f = 0; f < FPS; f++)		// "SAVED" for a second
	{
		m_pUI->DrawMapping (M.bOverGame, M.Title, MAP_DONE, M.pValues, M.Footer);
		ShowUI ();
	}
}

// Esc or pad removed: cancel
boolean CKernel::CaptureMapping (unsigned nSlot, TMapping *pM)
{
	unsigned nStep = 0;
	boolean bWaitRelease = TRUE;
	u32 nKeyPrev = ~0u;
	for (unsigned nFrame = 0; nStep < MAP_STEPS; nFrame++)
	{
		if (nFrame % POLL_FRAMES == 0)
		{
			m_pInput->UpdateDevices ();
			if (!m_pInput->IsPadConnected (nSlot))
			{
				return FALSE;
			}
		}
		const u32 nKey = m_pInput->GetKeyboard ();
		if ((nKey & ~nKeyPrev & BTN_MENU) && nKeyPrev != ~0u)
		{
			return FALSE;
		}
		nKeyPrev = nKey;

		if (bWaitRelease)
		{
			bWaitRelease = !m_pInput->IsReleased (nSlot);
		}
		else
		{
			const int nButton = m_pInput->CaptureButton (nSlot);
			if (nButton >= 0)
			{
				const unsigned nCur = SlotOfStep[nStep];
				if (!CInput::IsButtonBound (pM->Map, nButton))
				{
					pM->Map[MAP_FIRST_BUTTON + nCur] = (u8) nButton;
					snprintf (pM->Values[nCur], sizeof pM->Values[nCur], "BUTTON %d", nButton + 1);
				}
				else
				{
					strcpy (pM->Values[nCur], "-");
				}
				nStep++;
				bWaitRelease = TRUE;
			}
		}
		m_pUI->DrawMapping (pM->bOverGame, pM->Title,
				    nStep < MAP_STEPS ? (int) SlotOfStep[nStep] : MAP_DONE,
				    pM->pValues, pM->Footer);
		ShowUI ();
	}
	return TRUE;
}

// ---- power off, credits ------------------------------------------------------

// B cancels
boolean CKernel::PowerOffCountdown (void)
{
	u32 nPrev = ~0u;
	for (unsigned f = 0; f < POWER_SECONDS * FPS; f++)
	{
		const u32 n = m_pInput->GetAny ();
		const u32 nNew = nPrev == ~0u ? 0 : (n & ~nPrev);
		nPrev = n;
		if (nNew & BTN_B)
		{
			return FALSE;
		}
		char Line[24];
		snprintf (Line, sizeof Line, "POWER OFF IN %u", POWER_SECONDS - f / FPS);
		static const TButtonHint Cancel = {'B', "CANCEL"};
		m_pUI->DrawBox (m_nLoaded >= 0, Line, &Cancel);
		ShowUI ();
	}
	return TRUE;
}

// over the paused game; B back
void CKernel::RunCredits (void)
{
	u32 nPrev = ~0u;
	while (1)
	{
		const u32 n = m_pInput->GetAny ();
		if (nPrev == ~0u)
		{
			if (n == 0) nPrev = 0;		// wait for release
		}
		else
		{
			if (n & ~nPrev & (BTN_B | BTN_MENU)) return;
			nPrev = n;
		}
		m_pUI->DrawCredits ();
		ShowUI ();
	}
}
