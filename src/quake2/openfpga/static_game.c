/*
 * Static replacement for the platform dynamic game library loader.
 */

#include "../src/common/header/common.h"
#include "../src/game/header/game.h"

game_export_t *GetGameAPI(const game_import_t *import);

void
Sys_UnloadGame(void)
{
}

void *
Sys_GetGameAPI(void *parms)
{
	return GetGameAPI((const game_import_t *)parms);
}
