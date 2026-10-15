/*
 * OpenFPGAOS entry point for the static yquake2 port.
 */

#include "../src/common/header/common.h"

#include <stdlib.h>

int
main(void)
{
	static char arg0[] = "quake2";
	static char plus1[] = "+set";
	static char vr[] = "vid_renderer";
	static char vof[] = "of";
	static char plus2[] = "+set";
	static char mode[] = "r_mode";
	static char mode0[] = "0";
	static char plus3[] = "+set";
	static char fullscreen[] = "vid_fullscreen";
	static char fs1[] = "1";
	static char demo[] = "+d1";
	static char *argv[] = {
		arg0,
		plus1, vr, vof,
		plus2, mode, mode0,
		plus3, fullscreen, fs1,
		demo,
		NULL
	};

	/* Use the installed game data's attract loop, which selects and chains
	 * the appropriate demos for the demo or retail PAK. */
	Qcommon_Init((int)(sizeof(argv) / sizeof(argv[0])) - 1, argv);
	return 0;
}
