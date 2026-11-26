/*
 * gilius - USB pads and keyboard -> buttons of two players.
 * Status handlers keep the state mapped: reading it is a load.
 * pads.cfg: buttons per pad model.
 */
#ifndef INPUT_H
#define INPUT_H

#include <circle/usb/usbhcidevice.h>
#include <circle/usb/usbgamepad.h>
#include <circle/usb/usbkeyboard.h>
#include <circle/devicenameservice.h>
#include <circle/types.h>
#include "project.h"

// bit order = map order (MapKeys)
#define BTN_UP		(1u << 0)
#define BTN_DOWN	(1u << 1)
#define BTN_LEFT	(1u << 2)
#define BTN_RIGHT	(1u << 3)
#define BTN_A		(1u << 4)
#define BTN_B		(1u << 5)
#define BTN_C		(1u << 6)
#define BTN_X		(1u << 7)
#define BTN_START	(1u << 8)
#define BTN_SELECT	(1u << 9)
#define BTN_Y		(1u << 10)
#define BTN_Z		(1u << 11)
#define BTN_MENU	(1u << 12)	// keyboard Esc
#define BTN_DPAD	(BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)

#define MAX_PADS	PROJECT_PLAYERS
#define MAP_COUNT	12		// UP .. Z
#define MAP_FIRST_BUTTON 4		// d-pad not remappable
#define MAX_MAPS	32		// pad models in pads.cfg
#define NO_BUTTON	0xFF

class CInput
{
public:
	CInput (CUSBHCIDevice *pUSB, CDeviceNameService *pNames);

	void UpdateDevices (void);			// plug and play

	u32 Get (unsigned nPlayer) const;		// players in connection order
	u32 GetAny (void) const				{ return Get (0) | Get (1); }
	u32 GetKeyboard (void) const			{ return s_KeyState; }
	unsigned GetPadCount (void) const;

	// set-up menu
	int GetUnmappedPad (void);			// once per pad, -1 none
	int GetActivePad (void) const;			// -1 none
	boolean IsPadConnected (unsigned i) const	{ return i < MAX_PADS && m_pPad[i] != 0; }
	unsigned GetPlayerOfPad (unsigned i) const;
	u16 GetVendor (unsigned i) const;
	u16 GetProduct (unsigned i) const;
	boolean IsReleased (unsigned i) const;
	int CaptureButton (unsigned i) const;		// lowest pressed, -1 none
	static boolean IsButtonBound (const u8 *pMap, int nButton);
	void SetMap (unsigned i, const u8 *pMap);	// pMap[MAP_COUNT]

	void LoadMaps (const char *pText);
	void FormatMaps (char *pOut, size_t nSize) const;

private:
	static void StatusHandler (unsigned nIndex, const TGamePadState *pState);
	static void RemovedHandler (CDevice *pDevice, void *pContext);
	static void KeyHandler (unsigned char ucModifiers, const unsigned char RawKeys[6]);
	static void KeyRemovedHandler (CDevice *pDevice, void *pContext);
	static u32 MapPad (unsigned nIndex, const TGamePadState *pState);
	static int FindMap (u16 usVendor, u16 usProduct);
	void UpdateSlotMap (unsigned i);
	void AddPad (unsigned i);
	const TUSBDeviceDescriptor *GetDescriptor (unsigned i) const;

	struct TPadMap { u16 usVendor, usProduct; u8 Button[MAP_COUNT]; };

	CUSBHCIDevice		*m_pUSB;
	CDeviceNameService	*m_pNames;
	CUSBGamePadDevice	*m_pPad[MAX_PADS];
	CUSBKeyboardDevice	*m_pKeyboard;
	boolean			 m_bAsked[MAX_PADS];	// set-up offered

	static volatile u32	 s_PadState[MAX_PADS];
	static volatile u32	 s_KeyState;
	static unsigned		 s_PadProps[MAX_PADS];
	static TGamePadState	 s_Last[MAX_PADS];	// raw, for set-up
	static volatile boolean	 s_bGotReport[MAX_PADS];
	static TPadMap		 s_Maps[MAX_MAPS];
	static unsigned		 s_nMaps;
	static volatile int	 s_SlotMap[MAX_PADS];	// s_Maps index, -1 default
};

#endif
