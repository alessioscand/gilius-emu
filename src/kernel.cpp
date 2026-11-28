/*
 * gilius - start-up, files, settings, the log
 */
#include "kernel.h"
#include "emu.h"
#include <circle/startup.h>
#include <circle/machineinfo.h>
#include <circle/usb/usb.h>
#include <circle/util.h>
#include <stdarg.h>
#include <strings.h>

extern "C" int vsnprintf (char *pBuffer, size_t nSize, const char *pFormat, va_list Args);
extern "C" void qsort (void *pBase, size_t nCount, size_t nSize, int (*pCompare) (const void *, const void *));

CKernel *CKernel::s_pThis = 0;

void Log (const char *pFormat, ...)
{
	char Line[240];
	va_list Args;
	va_start (Args, pFormat);
	vsnprintf (Line, sizeof Line, pFormat, Args);
	va_end (Args);
	if (CKernel::Get ())
	{
		CKernel::Get ()->AddLog (Line);
	}
}

int CLogSink::Write (const void *pBuffer, size_t nCount)
{
	char Line[160];
	size_t n = nCount < sizeof Line - 1 ? nCount : sizeof Line - 1;
	memcpy (Line, pBuffer, n);
	while (n > 0 && (Line[n - 1] == '\n' || Line[n - 1] == '\r')) n--;
	Line[n] = '\0';
	if (n > 0 && CKernel::Get ())
	{
		CKernel::Get ()->AddLog (Line);
	}
	return (int) nCount;
}

CKernel::CKernel (void)
:	m_Timer (&m_Interrupt),
	m_Logger (LogWarning, &m_Timer),	// Circle: warnings and errors only
	m_USBHCI (&m_Interrupt, &m_Timer, TRUE),
	m_EMMC (&m_Interrupt, &m_Timer, &m_ActLED),
	m_Audio (&m_Interrupt),
	m_pInput (0),
	m_pUI (0),
	m_pGames (0),
	m_nGames (0),
	m_nLoaded (-1),
	m_nModel (1),
	m_bSixButtons (TRUE),
	m_bHDMI (FALSE),
	m_bScanlines (FALSE),
	m_bSpriteLimit (TRUE),
	m_nLog (0),
	m_nLogKeep (0)
{
	s_pThis = this;
	memset (&m_Play, 0, sizeof m_Play);
	m_Log[0] = '\0';
}

void CKernel::AddLog (const char *pLine)
{
	char Line[260];
	const unsigned nMs = CTimer::GetClockTicks () / 1000;
	const unsigned n = (unsigned) snprintf (Line, sizeof Line, "%6u.%03u %s\r\n", nMs / 1000, nMs % 1000, pLine);
#ifdef PROJECT_QEMU
	m_Serial.Write (Line, n);
#endif
	if (m_nLog + n >= LogSize && m_nLogKeep > 0)	// full: drop the older half after boot
	{
		static const char Gap[] = "...\r\n";
		unsigned nCut = m_nLogKeep + (m_nLog - m_nLogKeep) / 2;
		while (nCut < m_nLog && m_Log[nCut - 1] != '\n') nCut++;
		memcpy (m_Log + m_nLogKeep, Gap, sizeof Gap - 1);
		memmove (m_Log + m_nLogKeep + sizeof Gap - 1, m_Log + nCut, m_nLog - nCut + 1);
		m_nLog = m_nLogKeep + sizeof Gap - 1 + (m_nLog - nCut);
	}
	if (m_nLog + n < LogSize)
	{
		memcpy (m_Log + m_nLog, Line, n + 1);
		m_nLog += n;
	}
}

void CKernel::SaveLog (void)
{
	WriteFile (LOG_PATH, m_Log, m_nLog);
}

boolean CKernel::WriteFile (const char *pPath, const void *pData, unsigned nSize)
{
	FIL File;
	if (f_open (&File, pPath, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
	{
		return FALSE;
	}
	UINT nDone = 0;
	const boolean bOK = f_write (&File, pData, nSize, &nDone) == FR_OK && nDone == nSize;
	f_close (&File);
	return bOK;
}

// whole file, zero-terminated (delete []); 0 if none
char *CKernel::ReadText (const char *pPath)
{
	FIL File;
	if (f_open (&File, pPath, FA_READ) != FR_OK)
	{
		return 0;
	}
	const UINT nSize = (UINT) f_size (&File);
	char *p = new char[nSize + 1];
	UINT nDone = 0;
	if (p == 0 || f_read (&File, p, nSize, &nDone) != FR_OK)
	{
		nDone = 0;
	}
	f_close (&File);
	if (p) p[nDone] = '\0';
	return p;
}

boolean CKernel::Initialize (void)
{
#ifdef PROJECT_QEMU
	m_Serial.Initialize (115200);
	m_Serial.Write ("gilius: start\n", 14);
#endif
	if (   !m_Interrupt.Initialize ()
	    || !m_Timer.Initialize ()
	    || !m_Logger.Initialize (&m_LogSink))
	{
		return FALSE;
	}
	m_CPUThrottle.SetSpeed (CPUSpeedMaximum);
	Log ("gilius " PROJECT_VERSION " on %s %uMB, CPU %u MHz", CMachineInfo::Get ()->GetMachineName (),
	     CMachineInfo::Get ()->GetRAMSize (), m_CPUThrottle.GetClockRate () / 1000000);

	if (!m_Video.Initialize ())
	{
		return FALSE;
	}
	m_pUI = new CUI;
	m_pUI->DrawBox (FALSE, "STARTING", 0);
	m_Video.Present (m_pUI->GetBuffer ());

	if (!m_EMMC.Initialize () || f_mount (&m_FileSystem, "SD:", 1) != FR_OK)
	{
		m_pUI->DrawMessage ("NO SD CARD", "THE CARD COULD NOT BE READ", 0);
		m_Video.Present (m_pUI->GetBuffer ());
		return FALSE;
	}
	f_mkdir (PROJECT_DIR);
	f_mkdir (SAVE_DIR);
	f_mkdir (SHOT_DIR);
	m_bHDMI = HDMIChosen ();		// sound follows the picture
	Log ("%s %ux%u", m_bHDMI ? "HDMI" : "Composite", m_Video.GetDisplayWidth (), m_Video.GetDisplayHeight ());

	SetupRace ();
	LoadConfig ();				// usbpoll: before the pads are found
	if (m_bHDMI && m_bScanlines)
	{
		m_Video.SetScanlines (TRUE);
	}
	if (!m_USBHCI.Initialize ())
	{
		Log ("USB: not started");
	}
	m_pInput = new CInput (&m_USBHCI, &m_DeviceNameService);
	LoadPads ();

	emu_init (AUDIO_RATE);
	emu_set_model ((int) m_nModel);
	emu_set_six_buttons (m_bSixButtons);
	emu_set_sprite_limit (m_bSpriteLimit);
	Log (m_Audio.Begin (m_bHDMI) ? "Sound: %s" : "Sound: not started (%s)", m_bHDMI ? "HDMI" : "jack");
	ScanGames ();
	if (m_nLog < LogSize / 2)
	{
		m_nLogKeep = m_nLog;		// boot lines: always kept
	}
	SaveLog ();
	return TRUE;
}

// beam racing if the HVS channel is found, else vsync
void CKernel::SetupRace (void)
{
#ifdef PROJECT_QEMU
	Log ("Beam racing: not in QEMU (no HVS)");
	return;
#endif
	static char Report[600];
	unsigned nTop = 0, nK = 0;
	if (!m_Video.GetPlane (&nTop, &nK))
	{
		Log ("HVS: game plane not found, its lines guessed");
		nK = 0;
	}
	const boolean bOK = m_Race.Setup (m_Video.GetDisplayWidth (), m_Video.GetDisplayHeight (), FB_H,
					  nTop, nK, Report, sizeof Report);
	if (bOK)
	{
		Log ("Beam racing: ready");
		return;
	}
	if (nK)					// details: only when it fails
	{
		Log ("HVS: game plane from line %u, %u lines a row", nTop, nK);
	}
	for (const char *p = Report; *p; )		// long: split lines
	{
		char Line[120];
		size_t n = strlen (p);
		if (n > sizeof Line - 1) n = sizeof Line - 1;
		memcpy (Line, p, n);
		Line[n] = '\0';
		Log ("%s", Line);
		p += n;
	}
	Log ("Beam racing: not available, vsync");
}

void CKernel::Run (void)
{
	unsigned nSel = LastPlayed ();
	while (1)
	{
		const int nGame = RunList (nSel);
		if (nGame < 0)
		{
			continue;
		}
		nSel = (unsigned) nGame;
		SaveLastPlayed (nSel);
		RunGame (nSel);
		SaveLog ();
	}
}

// ---- games -----------------------------------------------------------------

static boolean IsGameFile (const char *pName)
{
	const char *pExt = strrchr (pName, '.');
	if (pExt == 0) return FALSE;
	static const char *const Ext[] = {".md", ".bin", ".gen", ".smd", ".zip"};
	for (const char *e : Ext)
	{
		if (strcasecmp (pExt, e) == 0) return TRUE;
	}
	return FALSE;
}

static int CompareGames (const void *a, const void *b)
{
	return strcasecmp (((const TGameEntry *) a)->Name, ((const TGameEntry *) b)->Name);
}

// ROMs in PROJECT_DIR, sorted by name
void CKernel::ScanGames (void)
{
	m_pGames = new TGameEntry[MaxGames];
	m_nGames = 0;
	DIR Dir;
	FILINFO Info;
	if (f_opendir (&Dir, PROJECT_DIR) != FR_OK)
	{
		return;
	}
	while (m_nGames < MaxGames && f_readdir (&Dir, &Info) == FR_OK && Info.fname[0] != '\0')
	{
		if ((Info.fattrib & AM_DIR) || !IsGameFile (Info.fname) || strlen (Info.fname) >= sizeof m_pGames[0].File)
		{
			continue;
		}
		TGameEntry &G = m_pGames[m_nGames++];
		strcpy (G.File, Info.fname);
		// name: cut at extension or " (" (No-Intro tags)
		strncpy (G.Name, Info.fname, sizeof G.Name - 1);
		G.Name[sizeof G.Name - 1] = '\0';
		char *p = strrchr (G.Name, '.');
		if (p) *p = '\0';
		if ((p = strstr (G.Name, " (")) != 0) *p = '\0';
	}
	f_closedir (&Dir);
	qsort (m_pGames, m_nGames, sizeof m_pGames[0], CompareGames);
	Log ("Games in " PROJECT_DIR ": %u", m_nGames);
}

unsigned CKernel::LastPlayed (void)
{
	char *p = ReadText (LAST_PATH);
	unsigned nSel = 0;
	if (p)
	{
		p[strcspn (p, "\r\n")] = '\0';
		for (unsigned i = 0; i < m_nGames; i++)
		{
			if (strcmp (m_pGames[i].File, p) == 0) nSel = i;
		}
		delete [] p;
	}
	return nSel;
}

void CKernel::SaveLastPlayed (unsigned nIndex)
{
	WriteFile (LAST_PATH, m_pGames[nIndex].File, (unsigned) strlen (m_pGames[nIndex].File));
}

// ---- settings: gilius.cfg, pads.cfg ------------------------------------------

// Pi Zero: always HDMI. Pi 1: config.txt has "include hdmi.txt" without
// the #, outside the [pi0] section
boolean CKernel::HDMIChosen (void)
{
	const TMachineModel Model = CMachineInfo::Get ()->GetMachineModel ();
	if (Model == MachineModelZero || Model == MachineModelZeroW)
	{
		return TRUE;
	}
	char *p = ReadText ("SD:/config.txt");
	boolean bHDMI = FALSE, bPi0 = FALSE;
	for (const char *q = p; q && *q; )
	{
		while (*q == ' ' || *q == '\t') q++;
		if (*q == '[')
		{
			bPi0 = strncmp (q, "[pi0]", 5) == 0;
		}
		else if (!bPi0 && strncmp (q, "include hdmi.txt", 16) == 0)
		{
			bHDMI = TRUE;
		}
		while (*q && *q != '\n') q++;
		if (*q) q++;
	}
	delete [] p;
	return bHDMI;
}

// usbpoll value: 1000, 500, 250 or native
static const char *UsbPoll (void)
{
	switch (g_nUSBInterruptPollMs)
	{
	case 0:		return "native";
	case 2:		return "500";
	case 4:		return "250";
	default:	return "1000";
	}
}

// lines starting with '#' -> spaces (comments must not match)
static void BlankComments (char *p)
{
	boolean bLineStart = TRUE, bComment = FALSE;
	for (; *p; p++)
	{
		if (*p == '\n')
		{
			bLineStart = TRUE;
			bComment = FALSE;
			continue;
		}
		if (bLineStart && *p != ' ' && *p != '\t')
		{
			bComment = *p == '#';
			bLineStart = FALSE;
		}
		if (bComment)
		{
			*p = ' ';
		}
	}
}

void CKernel::LoadConfig (void)
{
	char *p = ReadText (CFG_PATH);
	if (p == 0)
	{
		return;
	}
	BlankComments (p);
	if (strstr (p, "model=2")) m_nModel = 2;
	if (strstr (p, "pad=3")) m_bSixButtons = FALSE;
	// pads read every 1 ms; 500: 2 ms, 250: 4 ms, native: as the pad asks
	if (strstr (p, "usbpoll=500"))		g_nUSBInterruptPollMs = 2;
	else if (strstr (p, "usbpoll=250"))	g_nUSBInterruptPollMs = 4;
	else if (strstr (p, "usbpoll=native"))	g_nUSBInterruptPollMs = 0;
	if (strstr (p, "scanlines=1"))		m_bScanlines = TRUE;
	if (strstr (p, "spritelimit=0"))	m_bSpriteLimit = FALSE;
	delete [] p;
	Log ("Settings: model %u, %u buttons, scanlines %s, sprite limit %s, USB polling %s",
	     m_nModel, m_bSixButtons ? 6 : 3, m_bScanlines ? "on" : "off",
	     m_bSpriteLimit ? "on" : "off", UsbPoll ());
}

void CKernel::SaveConfig (void)
{
	char Text[320];
	unsigned n = (unsigned) snprintf (Text, sizeof Text,
		"# gilius: model=1 (YM2612, filter) or 2 (YM3438); pad=6 or 3 buttons;\r\n"
		"# scanlines=1 on, 0 off (HDMI); spritelimit=1 as the console, 0 off\r\n"
		"# usbpoll=500, 250 or native if a pad misbehaves (default 1000 Hz)\r\n"
		"model=%u\r\npad=%u\r\nscanlines=%u\r\nspritelimit=%u\r\n", m_nModel,
		m_bSixButtons ? 6 : 3, m_bScanlines ? 1 : 0, m_bSpriteLimit ? 1 : 0);
	if (g_nUSBInterruptPollMs != 1)		// kept as the user wrote it
	{
		n += (unsigned) snprintf (Text + n, sizeof Text - n, "usbpoll=%s\r\n", UsbPoll ());
	}
	WriteFile (CFG_PATH, Text, n);
}

void CKernel::LoadPads (void)
{
	char *p = ReadText (PADS_PATH);
	if (p)
	{
		m_pInput->LoadMaps (p);
		delete [] p;
	}
}

void CKernel::SavePads (void)
{
	static char Text[MAX_MAPS * 160];
	m_pInput->FormatMaps (Text, sizeof Text);
	WriteFile (PADS_PATH, Text, (unsigned) strlen (Text));
}

void CKernel::PowerOff (void)
{
	if (m_nLoaded >= 0)
	{
		emu_save_sram ();
	}
	Log ("Power off");
	SaveLog ();
	f_unmount ("SD:");
	m_Video.Clear (0);
	m_Video.Clear (1);
	m_ActLED.Off ();
	halt ();
}
