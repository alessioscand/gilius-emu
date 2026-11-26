/*
 * gilius - sound: jack (PWM) or HDMI, via Circle's queue.
 * Queue kept near two frames: one sample more or fewer per block.
 */
#ifndef AUDIO_H
#define AUDIO_H

#include <circle/sound/soundbasedevice.h>
#include <circle/interrupt.h>
#include <circle/types.h>

#define AUDIO_RATE	48000

class CAudio
{
public:
	CAudio (CInterruptSystem *pInterrupt);
	~CAudio (void);

	boolean Begin (boolean bHDMI);
	void Write (const s16 *pStereo, unsigned nFrames);
	void Refill (void);			// after a pause: silence to the target
	unsigned GetQueued (void) const		{ return m_pDevice ? m_pDevice->GetQueueFramesAvail () : 0; }

private:
	CInterruptSystem	*m_pInterrupt;
	CSoundBaseDevice	*m_pDevice;	// 0: no sound
	s16			 m_Block[2 * 1024];
};

#endif
