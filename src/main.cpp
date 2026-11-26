/*
 * gilius - entry point
 */
#include "kernel.h"
#include <circle/startup.h>

int main (void)
{
	static CKernel Kernel;			// large: off the 128 KB stack
	if (Kernel.Initialize ())
	{
		Kernel.Run ();			// never returns
	}
	halt ();
	return EXIT_HALT;
}
