/*
 * gilius - sound (see audio.h)
 */
#include "audio.h"
#include <circle/sound/pwmsoundbasedevice.h>
#include <circle/sound/hdmisoundbasedevice.h>
#include <circle/util.h>

#define CHUNK		(384 * 2)	// words per DMA chunk: 8 ms
#define QUEUE		4800		// frames: 100 ms
#define TARGET		1600		// two video frames
#define BAND		400

CAudio::CAudio (CInterruptSystem *pInterrupt)
:	m_pInterrupt (pInterrupt),
	m_pDevice (0)
{
}

CAudio::~CAudio (void)
{
	delete m_pDevice;
}

boolean CAudio::Begin (boolean bHDMI)
{
#ifdef PROJECT_QEMU
	(void) bHDMI;
	return FALSE;				// no sound in QEMU
#else
	if (bHDMI)
	{
		m_pDevice = new CHDMISoundBaseDevice (m_pInterrupt, AUDIO_RATE, CHUNK);
	}
	else
	{
		m_pDevice = new CPWMSoundBaseDevice (m_pInterrupt, AUDIO_RATE, CHUNK);
	}
	if (   m_pDevice == 0
	    || !m_pDevice->AllocateQueueFrames (QUEUE)
	    || (m_pDevice->SetWriteFormat (SoundFormatSigned16, 2), !m_pDevice->Start ()))
	{
		delete m_pDevice;
		m_pDevice = 0;
		return FALSE;
	}
	Refill ();
	return TRUE;
#endif
}

void CAudio::Refill (void)
{
	if (m_pDevice == 0)
	{
		return;
	}
	static const s16 Zero[2 * 256] = {0};
	for (unsigned n = m_pDevice->GetQueueFramesAvail (); n < TARGET; n += 256)
	{
		m_pDevice->Write (Zero, sizeof Zero);
	}
}

void CAudio::Write (const s16 *pStereo, unsigned nFrames)
{
	if (m_pDevice == 0 || nFrames < 2 || nFrames > sizeof m_Block / 4 - 1)
	{
		return;
	}
	const unsigned nQueued = m_pDevice->GetQueueFramesAvail ();
	if (nQueued + BAND < TARGET)			// low: last sample twice
	{
		memcpy (m_Block, pStereo, nFrames * 4);
		m_Block[2 * nFrames] = pStereo[2 * nFrames - 2];
		m_Block[2 * nFrames + 1] = pStereo[2 * nFrames - 1];
		m_pDevice->Write (m_Block, (nFrames + 1) * 4);
	}
	else if (nQueued > TARGET + BAND)		// high: one fewer
	{
		m_pDevice->Write (pStereo, (nFrames - 1) * 4);
	}
	else
	{
		m_pDevice->Write (pStereo, nFrames * 4);
	}
}
