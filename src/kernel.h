/*
 * gilius - CKernel, split by area:
 * kernel.cpp start-up, files, log; menus.cpp; game.cpp game loop.
 */
#ifndef KERNEL_H
#define KERNEL_H

#include <circle/actled.h>
#include <circle/koptions.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/timer.h>
#include <circle/logger.h>
#include <circle/cputhrottle.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/device.h>
#include <circle/serial.h>
#include <SDCard/emmc.h>
#include <fatfs/ff.h>
#include <circle/types.h>
#include <string.h>
#include "video.h"
#include "audio.h"
#include "input.h"
#include "ui.h"
#include "race.h"
#include "project.h"

extern "C" int snprintf (char *pBuffer, size_t nSize, const char *pFormat, ...);
void Log (const char *pFormat, ...);

#define LOG_PATH	PROJECT_DIR "/LOG.TXT"
#define LAST_PATH	PROJECT_DIR "/LAST.TXT"
#define CFG_PATH	PROJECT_DIR "/gilius.cfg"
#define PADS_PATH	PROJECT_DIR "/pads.cfg"
#define SAVE_DIR	PROJECT_DIR "/saves"
#define SHOT_DIR	PROJECT_DIR "/shots"

#define FPS		60		// UI frames per second
#define POLL_FRAMES	15		// USB plug and play check

// Circle's messages -> our log
class CLogSink : public CDevice
{
public:
	int Write (const void *pBuffer, size_t nCount) override;
};

class CKernel
{
public:
	CKernel (void);

	boolean Initialize (void);
	void Run (void);

	void AddLog (const char *pLine);
	void SaveLog (void);
	static CKernel *Get (void)		{ return s_pThis; }

	void ReadPads (void);			// once a frame
	void ShowLoading (const char *pName, unsigned nPercent);
	void Housekeeping (void);		// once a frame

private:
	// kernel.cpp
	void SetupRace (void);
	void ScanGames (void);
	unsigned LastPlayed (void);
	void SaveLastPlayed (unsigned nIndex);
	boolean HDMIChosen (void);
	void LoadConfig (void);
	void SaveConfig (void);
	void LoadPads (void);
	void SavePads (void);
	void PowerOff (void);
	static boolean WriteFile (const char *pPath, const void *pData, unsigned nSize);
	static char *ReadText (const char *pPath);

	// menus.cpp
	void ShowUI (void);
	int RunList (unsigned nSel);		// -1: nothing started
	void RunOptions (void);
	unsigned OptionItems (unsigned *pOps);
	void OptionChange (unsigned nOp, u32 nNew, const char **ppMsg);
	void DrawOptions (const unsigned *pOps, unsigned nItems, unsigned nSel, const char *pMsg);
	int ChoosePad (void);
	struct TMapping;
	void RunMapping (unsigned nSlot);
	boolean CaptureMapping (unsigned nSlot, TMapping *pM);	// FALSE: cancelled
	boolean PowerOffCountdown (void);
	void RunCredits (void);

	// game.cpp
	void RunGame (unsigned nIndex);
	boolean LoadGame (unsigned nIndex);
	void PlayFrame (void);
	boolean OpenMenus (void);		// FALSE: to the list
	boolean PlayMenu (void);		// FALSE: to the list
	int PlayAction (unsigned nItem, const char **ppMsg, u32 *pColor);
	void UpdateStatus (unsigned nNow);
	void DrawStatus (unsigned nFps, unsigned nLoad, const CRace::TStats &S);
	void SelectCombos (unsigned p, u32 n, u32 nNew);
	u16 PadBits (unsigned p, u32 n);
	void ShowToast (const char *pText);
	boolean SaveShot (void);
	void SavePath (unsigned nGame, const char *pExt, char *pOut, size_t nSize) const;

private:
	CActLED			m_ActLED;
	CKernelOptions		m_Options;
	CDeviceNameService	m_DeviceNameService;
	CLogSink		m_LogSink;
#ifdef PROJECT_QEMU
	CSerialDevice		m_Serial;		// log echo
#endif
	CExceptionHandler	m_ExceptionHandler;
	CInterruptSystem	m_Interrupt;
	CTimer			m_Timer;
	CLogger			m_Logger;
	CCPUThrottle		m_CPUThrottle;
	CUSBHCIDevice		m_USBHCI;
	CEMMCDevice		m_EMMC;
	FATFS			m_FileSystem;
	CVideo			m_Video;
	CRace			m_Race;
	CAudio			m_Audio;
	CInput			*m_pInput;
	CUI			*m_pUI;

	enum { MaxGames = 512, LogSize = 32768 };
	TGameEntry		*m_pGames;
	unsigned		 m_nGames;
	int			 m_nLoaded;	// index in m_pGames, -1 none

	// settings (gilius.cfg)
	unsigned		 m_nModel;	// 1 or 2 (sound chip)
	boolean			 m_bSixButtons;
	boolean			 m_bHDMI;
	boolean			 m_bScanlines;		// HDMI
	boolean			 m_bSpriteLimit;	// as the console

	// playing
	struct TPlay
	{
		u32	 nPrev[2];		// ~0: wait for release
		boolean	 bSelectCombo[2];	// Select used as shift
		unsigned nSelectHeld[2];	// frames, Select alone
		unsigned nMode[2];		// frames left, MODE press
		boolean	 bLazy[2];		// lazy finger (Select+B)
		unsigned nLazyCount[2][6];
		boolean	 bOpenMenu, bOpenCredits;
		boolean	 bStatus;		// status line (Select+C)
		boolean	 bShot;			// screenshot (Select+A), next frame
		unsigned nShots;		// last shot number tried
		unsigned nToast;		// frames left
		unsigned nFrames, nWorkSum, nSecond;	// per second
		unsigned nHouse;			// Housekeeping calls
		unsigned nMinute, nMinLoad, nMinLate, nMinSkips;	// per minute
	};
	TPlay			 m_Play;

	char			 m_Log[LogSize];
	unsigned		 m_nLog;
	unsigned		 m_nLogKeep;	// boot lines, never dropped

	static CKernel		*s_pThis;
};

#endif
