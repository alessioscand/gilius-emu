/*
 * gilius - USB pads and keyboard (see input.h)
 */
#include "input.h"
#include <circle/usb/usbdevice.h>
#include <circle/util.h>

extern "C" int snprintf (char *pBuffer, size_t nSize, const char *pFormat, ...);
void Log (const char *pFormat, ...);

// USB HID key codes
#define KEY_RIGHT	0x4F
#define KEY_LEFT	0x50
#define KEY_DOWN	0x51
#define KEY_UP		0x52
#define KEY_ENTER	0x28
#define KEY_ESC		0x29
#define KEY_SPACE	0x2C

#define HAT_NONE	8		// hat: 0 up, clockwise, 8 centred
#define STICK_DEAD	3		// stick dead zone, tenths of range

volatile u32 CInput::s_PadState[MAX_PADS];
volatile u32 CInput::s_KeyState;
unsigned CInput::s_PadProps[MAX_PADS];
TGamePadState CInput::s_Last[MAX_PADS];
volatile boolean CInput::s_bGotReport[MAX_PADS];
CInput::TPadMap CInput::s_Maps[MAX_MAPS];
unsigned CInput::s_nMaps = 0;
volatile int CInput::s_SlotMap[MAX_PADS];

static const char *const MapKeys[MAP_COUNT] =
	{"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "C", "X", "START", "SELECT", "Y", "Z"};

// ---- QEMU: fake pad in slot 0 from keyboard ---------------------------------
// arrows; Q W E R T Y U I O P = buttons 1-10; id 1234:5678
#ifdef PROJECT_FAKEPAD
#define FAKE_PAD	((CUSBGamePadDevice *) 1)
#define FAKE_VENDOR	0x1234
#define FAKE_PRODUCT	0x5678
static TGamePadState s_Fake;

static void FakeInit (void)
{
	memset (&s_Fake, 0, sizeof s_Fake);
	s_Fake.nbuttons = 12;
	s_Fake.nhats = 1;
	s_Fake.hats[0] = HAT_NONE;
}

static void FakeKeys (const unsigned char RawKeys[6], TGamePadState *pState)
{
	static const unsigned char Btn[10] =
		{0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13};
	*pState = s_Fake;
	pState->buttons = 0;
	int u = 0, d = 0, l = 0, r = 0;
	for (unsigned i = 0; i < 6; i++)
	{
		for (unsigned k = 0; k < 10; k++)
		{
			if (RawKeys[i] == Btn[k]) pState->buttons |= 1u << k;
		}
		u |= RawKeys[i] == KEY_UP;   d |= RawKeys[i] == KEY_DOWN;
		l |= RawKeys[i] == KEY_LEFT; r |= RawKeys[i] == KEY_RIGHT;
	}
	pState->hats[0] = u ? (r ? 1 : l ? 7 : 0) : d ? (r ? 3 : l ? 5 : 4)
			: r ? 2 : l ? 6 : HAT_NONE;
}
#endif

// ---- devices -----------------------------------------------------------------

CInput::CInput (CUSBHCIDevice *pUSB, CDeviceNameService *pNames)
:	m_pUSB (pUSB),
	m_pNames (pNames),
	m_pKeyboard (0)
{
	for (unsigned i = 0; i < MAX_PADS; i++)
	{
		m_pPad[i] = 0;
		m_bAsked[i] = FALSE;
		s_PadState[i] = 0;
		s_SlotMap[i] = -1;
	}
	s_KeyState = 0;
}

void CInput::UpdateDevices (void)
{
#ifdef PROJECT_FAKEPAD
	if (m_pPad[0] == 0)
	{
		FakeInit ();
		m_pPad[0] = FAKE_PAD;
		s_Last[0] = s_Fake;
		UpdateSlotMap (0);
	}
#endif
	if (!m_pUSB->UpdatePlugAndPlay ())
	{
		return;
	}
	for (unsigned i = 0; i < MAX_PADS; i++)
	{
		if (m_pPad[i] == 0)
		{
			AddPad (i);
		}
	}
	if (m_pKeyboard == 0)
	{
		m_pKeyboard = (CUSBKeyboardDevice *) m_pNames->GetDevice ("ukbd1", FALSE);
		if (m_pKeyboard != 0)
		{
			Log ("USB keyboard");
			m_pKeyboard->RegisterRemovedHandler (KeyRemovedHandler, this);
			m_pKeyboard->RegisterKeyStatusHandlerRaw (KeyHandler);
		}
	}
}

void CInput::AddPad (unsigned i)
{
	m_pPad[i] = (CUSBGamePadDevice *) m_pNames->GetDevice ("upad", i + 1, FALSE);
	if (m_pPad[i] == 0)
	{
		return;
	}
	s_PadProps[i] = m_pPad[i]->GetProperties ();
	const TGamePadState *pState = m_pPad[i]->GetInitialState ();
	memset (&s_Last[i], 0, sizeof s_Last[i]);
	if (pState)
	{
		s_Last[i] = *pState;
	}
	s_bGotReport[i] = FALSE;
	UpdateSlotMap (i);
	Log ("Pad %u: %04x:%04x, %s, %s", i + 1, GetVendor (i), GetProduct (i),
	     (s_PadProps[i] & GamePadPropertyIsKnown) ? "known layout" : "generic HID",
	     s_SlotMap[i] >= 0 ? "set up" : "to set up");
	m_pPad[i]->RegisterRemovedHandler (RemovedHandler, this);
	m_pPad[i]->RegisterStatusHandler (StatusHandler);
}

void CInput::RemovedHandler (CDevice *pDevice, void *pContext)
{
	CInput *pThis = (CInput *) pContext;
	for (unsigned i = 0; i < MAX_PADS; i++)
	{
		if (pThis->m_pPad[i] == (CUSBGamePadDevice *) pDevice)
		{
			pThis->m_pPad[i] = 0;
			pThis->m_bAsked[i] = FALSE;
			s_PadState[i] = 0;
			s_SlotMap[i] = -1;
		}
	}
}

void CInput::KeyRemovedHandler (CDevice *, void *pContext)
{
	((CInput *) pContext)->m_pKeyboard = 0;
	s_KeyState = 0;
}

unsigned CInput::GetPadCount (void) const
{
	return GetPlayerOfPad (MAX_PADS);
}

u32 CInput::Get (unsigned nPlayer) const
{
	u32 n = 0;
	for (unsigned i = 0, nFound = 0; i < MAX_PADS; i++)
	{
		if (m_pPad[i] != 0 && nFound++ == nPlayer)
		{
			n = s_PadState[i];
			break;
		}
	}
	return nPlayer == 0 ? n | s_KeyState : n;
}

// ---- reports -> buttons ------------------------------------------------------

static int AxisDir (const TGamePadState *pState, int nAxis)
{
	if (nAxis >= pState->naxes) return 0;
	const int nMin = pState->axes[nAxis].minimum, nMax = pState->axes[nAxis].maximum;
	if (nMax <= nMin) return 0;
	const int nCentre = (nMin + nMax) / 2, nDead = (nMax - nMin) * STICK_DEAD / 10;
	const int v = pState->axes[nAxis].value;
	return v < nCentre - nDead ? -1 : v > nCentre + nDead ? 1 : 0;
}

// known layout, Xbox names: A B X Y = A B C X, LB RB = Y Z
static u32 MapKnown (u32 b)
{
	u32 n = 0;
	if (b & GamePadButtonUp)	n |= BTN_UP;
	if (b & GamePadButtonDown)	n |= BTN_DOWN;
	if (b & GamePadButtonLeft)	n |= BTN_LEFT;
	if (b & GamePadButtonRight)	n |= BTN_RIGHT;
	if (b & GamePadButtonA)		n |= BTN_A;
	if (b & GamePadButtonB)		n |= BTN_B;
	if (b & GamePadButtonX)		n |= BTN_C;
	if (b & GamePadButtonY)		n |= BTN_X;
	if (b & GamePadButtonLB)	n |= BTN_Y;
	if (b & GamePadButtonRB)	n |= BTN_Z;
	if (b & (GamePadButtonStart | GamePadButtonPlus))	n |= BTN_START;
	if (b & (GamePadButtonSelect | GamePadButtonMinus))	n |= BTN_SELECT;
	return n;
}

// generic HID: buttons 1-6 = A B C X Y Z, 9 SELECT, 10 START; hat
static u32 MapGeneric (const TGamePadState *pState)
{
	static const u32 Btn[6] = {BTN_A, BTN_B, BTN_C, BTN_X, BTN_Y, BTN_Z};
	const u32 b = pState->buttons;
	u32 n = 0;
	for (unsigned i = 0; i < 6; i++)
	{
		if (b & (1u << i)) n |= Btn[i];
	}
	if (b & (1u << 8)) n |= BTN_SELECT;
	if (b & (1u << 9)) n |= BTN_START;
	if (pState->nhats > 0)
	{
		const int h = pState->hats[0];
		if (h == 7 || h == 0 || h == 1)	n |= BTN_UP;
		if (h >= 1 && h <= 3)		n |= BTN_RIGHT;
		if (h >= 3 && h <= 5)		n |= BTN_DOWN;
		if (h >= 5 && h <= 7)		n |= BTN_LEFT;
	}
	return n;
}

u32 CInput::MapPad (unsigned nIndex, const TGamePadState *pState)
{
	u32 n = (s_PadProps[nIndex] & GamePadPropertyIsKnown)
	      ? MapKnown (pState->buttons) : MapGeneric (pState);

	const int x = AxisDir (pState, 0), y = AxisDir (pState, 1);	// left stick
	if (x < 0) n |= BTN_LEFT;
	if (x > 0) n |= BTN_RIGHT;
	if (y < 0) n |= BTN_UP;
	if (y > 0) n |= BTN_DOWN;

	const int nMap = s_SlotMap[nIndex];		// set-up overrides buttons
	if (nMap >= 0)
	{
		n &= BTN_DPAD;
		for (unsigned i = MAP_FIRST_BUTTON; i < MAP_COUNT; i++)
		{
			const u8 k = s_Maps[nMap].Button[i];
			if (k != NO_BUTTON && ((pState->buttons >> k) & 1)) n |= 1u << i;
		}
	}
	return n;
}

void CInput::StatusHandler (unsigned nIndex, const TGamePadState *pState)
{
	if (nIndex >= MAX_PADS || pState == 0)
	{
		return;
	}
	s_PadState[nIndex] = MapPad (nIndex, pState);
	s_Last[nIndex] = *pState;
	s_bGotReport[nIndex] = TRUE;
}

// arrows, Z X C = A B C, A S D = X Y Z, Enter START, Space SELECT, Esc menu
void CInput::KeyHandler (unsigned char, const unsigned char RawKeys[6])
{
	u32 n = 0;
	for (unsigned i = 0; i < 6; i++)
	{
		switch (RawKeys[i])
		{
		case KEY_UP:	n |= BTN_UP;	break;
		case KEY_DOWN:	n |= BTN_DOWN;	break;
		case KEY_LEFT:	n |= BTN_LEFT;	break;
		case KEY_RIGHT:	n |= BTN_RIGHT;	break;
		case 0x1D:	n |= BTN_A;	break;	// Z
		case 0x1B:	n |= BTN_B;	break;	// X
		case 0x06:	n |= BTN_C;	break;	// C
		case 0x04:	n |= BTN_X;	break;	// A
		case 0x16:	n |= BTN_Y;	break;	// S
		case 0x07:	n |= BTN_Z;	break;	// D
		case KEY_ENTER:	n |= BTN_START;	break;
		case KEY_SPACE:	n |= BTN_SELECT; break;
		case KEY_ESC:	n |= BTN_MENU;	break;
		default:			break;
		}
	}
	s_KeyState = n;
#ifdef PROJECT_FAKEPAD
	TGamePadState S;
	FakeKeys (RawKeys, &S);
	StatusHandler (0, &S);
#endif
}

// ---- set-up ------------------------------------------------------------------

const TUSBDeviceDescriptor *CInput::GetDescriptor (unsigned i) const
{
	if (i >= MAX_PADS || m_pPad[i] == 0) return 0;
	return m_pPad[i]->GetDevice ()->GetDeviceDescriptor ();
}

u16 CInput::GetVendor (unsigned i) const
{
#ifdef PROJECT_FAKEPAD
	if (i < MAX_PADS && m_pPad[i] == FAKE_PAD) return FAKE_VENDOR;
#endif
	const TUSBDeviceDescriptor *p = GetDescriptor (i);
	return p ? p->idVendor : 0;
}

u16 CInput::GetProduct (unsigned i) const
{
#ifdef PROJECT_FAKEPAD
	if (i < MAX_PADS && m_pPad[i] == FAKE_PAD) return FAKE_PRODUCT;
#endif
	const TUSBDeviceDescriptor *p = GetDescriptor (i);
	return p ? p->idProduct : 0;
}

unsigned CInput::GetPlayerOfPad (unsigned i) const
{
	unsigned n = 0;
	for (unsigned k = 0; k < i && k < MAX_PADS; k++)
	{
		n += m_pPad[k] != 0;
	}
	return n;
}

int CInput::GetUnmappedPad (void)
{
	for (unsigned i = 0; i < MAX_PADS; i++)
	{
		if (m_pPad[i] != 0 && s_SlotMap[i] < 0 && !m_bAsked[i])
		{
			m_bAsked[i] = TRUE;
			return (int) i;
		}
	}
	return -1;
}

int CInput::GetActivePad (void) const
{
	for (unsigned i = 0; i < MAX_PADS; i++)
	{
		if (!IsReleased (i)) return (int) i;
	}
	return -1;
}

boolean CInput::IsReleased (unsigned i) const
{
	return i >= MAX_PADS || m_pPad[i] == 0 || !s_bGotReport[i] || s_Last[i].buttons == 0;
}

int CInput::CaptureButton (unsigned i) const
{
	if (i >= MAX_PADS || m_pPad[i] == 0 || !s_bGotReport[i])
	{
		return -1;
	}
	const u32 b = s_Last[i].buttons;
	for (int k = 0; k < 32; k++)
	{
		if (b & (1u << k)) return k;
	}
	return -1;
}

boolean CInput::IsButtonBound (const u8 *pMap, int nButton)
{
	for (unsigned i = MAP_FIRST_BUTTON; i < MAP_COUNT; i++)
	{
		if (pMap[i] == (u8) nButton) return TRUE;
	}
	return FALSE;
}

int CInput::FindMap (u16 usVendor, u16 usProduct)
{
	for (unsigned i = 0; i < s_nMaps; i++)
	{
		if (s_Maps[i].usVendor == usVendor && s_Maps[i].usProduct == usProduct) return (int) i;
	}
	return -1;
}

void CInput::UpdateSlotMap (unsigned i)
{
	s_SlotMap[i] = m_pPad[i] ? FindMap (GetVendor (i), GetProduct (i)) : -1;
}

void CInput::SetMap (unsigned i, const u8 *pMap)
{
	const u16 v = GetVendor (i), p = GetProduct (i);
	int n = FindMap (v, p);
	if (n < 0)
	{
		if (s_nMaps >= MAX_MAPS)		// full: drop the oldest
		{
			memmove (&s_Maps[0], &s_Maps[1], sizeof s_Maps[0] * (MAX_MAPS - 1));
			s_nMaps--;
		}
		n = (int) s_nMaps++;
	}
	s_Maps[n].usVendor = v;
	s_Maps[n].usProduct = p;
	memcpy (s_Maps[n].Button, pMap, sizeof s_Maps[n].Button);
	for (unsigned k = 0; k < MAX_PADS; k++)	// all pads of the model
	{
		UpdateSlotMap (k);
		s_PadState[k] = 0;
	}
}

// ---- pads.cfg: "vvvv:pppp A=b0 B=b1 ... Z=-" per line ------------------------

static int Hex (char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
	     : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static unsigned Num (const char **pp)
{
	unsigned n = 0;
	while (**pp >= '0' && **pp <= '9') n = n * 10 + (unsigned) (*(*pp)++ - '0');
	return n;
}

// "vvvv:pppp": 0 if malformed
static boolean ParseId (const char *p, u16 *pVendor, u16 *pProduct)
{
	unsigned v = 0, pr = 0;
	int x;
	for (int i = 0; i < 4; i++)
	{
		if ((x = Hex (p[i])) < 0) return FALSE;
		v = v * 16 + (unsigned) x;
	}
	if (p[4] != ':') return FALSE;
	for (int i = 5; i < 9; i++)
	{
		if ((x = Hex (p[i])) < 0) return FALSE;
		pr = pr * 16 + (unsigned) x;
	}
	*pVendor = (u16) v;
	*pProduct = (u16) pr;
	return TRUE;
}

// "KEY=bN" pairs up to pEnd
static void ParseButtons (const char *q, const char *pEnd, u8 *pButton)
{
	while (q < pEnd)
	{
		while (q < pEnd && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
		const char *pKey = q;
		while (q < pEnd && *q != '=' && *q != ' ') q++;
		if (q >= pEnd || *q != '=') return;
		const size_t nKey = (size_t) (q++ - pKey);
		unsigned k = 0;
		while (k < MAP_COUNT && (strlen (MapKeys[k]) != nKey || strncmp (MapKeys[k], pKey, nKey))) k++;
		if (k < MAP_COUNT && *q == 'b')
		{
			q++;
			pButton[k] = (u8) Num (&q);
		}
		while (q < pEnd && *q != ' ' && *q != '\r') q++;
	}
}

void CInput::LoadMaps (const char *p)
{
	s_nMaps = 0;
	while (*p && s_nMaps < MAX_MAPS)
	{
		const char *pEnd = p;
		while (*pEnd && *pEnd != '\n') pEnd++;
		TPadMap &M = s_Maps[s_nMaps];
		if (ParseId (p, &M.usVendor, &M.usProduct))
		{
			memset (M.Button, NO_BUTTON, sizeof M.Button);
			ParseButtons (p + 9, pEnd, M.Button);
			s_nMaps++;
		}
		p = *pEnd ? pEnd + 1 : pEnd;
	}
	for (unsigned i = 0; i < MAX_PADS; i++)
	{
		UpdateSlotMap (i);
	}
}

void CInput::FormatMaps (char *pOut, size_t nSize) const
{
	size_t n = (size_t) snprintf (pOut, nSize, "# gilius: buttons per pad model (vendor:product)\r\n");
	for (unsigned m = 0; m < s_nMaps && n < nSize; m++)
	{
		n += (size_t) snprintf (pOut + n, nSize - n, "%04x:%04x", s_Maps[m].usVendor, s_Maps[m].usProduct);
		for (unsigned i = MAP_FIRST_BUTTON; i < MAP_COUNT && n < nSize; i++)
		{
			const u8 k = s_Maps[m].Button[i];
			n += (size_t) (k != NO_BUTTON ? snprintf (pOut + n, nSize - n, " %s=b%u", MapKeys[i], k)
						      : snprintf (pOut + n, nSize - n, " %s=-", MapKeys[i]));
		}
		if (n < nSize) n += (size_t) snprintf (pOut + n, nSize - n, "\r\n");
	}
}
