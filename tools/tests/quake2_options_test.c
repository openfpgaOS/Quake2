/* Compact Options layout, supported settings, scoped defaults and persistence. */
#define main input_regressions_main
#include "quake2_input_test.c"
#undef main
#include "../../src/quake2/src/client/menu/menu.c"
#include "../../src/quake2/src/client/menu/qmenu.c"

viddef_t viddef = {.width = 320, .height = 240};
cvar_t *crosshair;
qboolean keydown[K_LAST];
static int writes;
void CL_WriteConfiguration(void) { writes++; }
float SCR_GetMenuScale(void) { return 1; }
float Cvar_VariableValue(const char *name) { return Cvar_Get(name, "0", 0)->value; }
void Key_MarkAllUp(void) { memset(pressed, 0, sizeof(pressed)); }
char *Key_KeynumToString(int key) { (void)key; return "KEY"; }
char *Key_KeynumToString_Joy(int key) { (void)key; return "A"; }
void Draw_CharScaled(int x, int y, int num, float scale)
{
    (void)num; assert(x >= 0 && y >= 0 && x + 8 * scale <= 320 && y + 8 * scale <= 240);
}
void Draw_PicScaled(int x, int y, const char *pic, float factor) { (void)x; (void)y; (void)pic; (void)factor; }
void Draw_Fill(int x, int y, int w, int h, int c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
void OGG_Init(void) {}
void OGG_InitTrackList(void) {}
void OGG_Stop(void) {}
void OGG_PlayTrack(const char *track, qboolean cdtrack, qboolean immediate) { (void)track; (void)cdtrack; (void)immediate; }
void OGG_Shutdown(void) {}
int OGG_Status(void) { return STOP; }
void S_StartLocalSound(char *name) { (void)name; }
void Com_Error(int code, const char *fmt, ...) { (void)code; (void)fmt; abort(); }
void Com_Printf(const char *fmt, ...) { (void)fmt; }
int Com_ServerState(void) { return 0; }
void Cbuf_AddText(const char *text) { (void)text; }
void Cbuf_InsertText(char *text) { (void)text; }
void SCR_EndLoadingPlaque(void) {}
void Key_ClearTyping(void) {}
void Con_ClearNotify(void) {}

int main(void)
{
	cls.state = ca_active; cls.key_dest = key_game;
	cl_run = Cvar_Get("cl_run", "0", CVAR_ARCHIVE); IN_Init();
	crosshair = Cvar_Get("crosshair", "2", CVAR_ARCHIVE);
	Options_MenuInit();
	assert(s_options_menu.nitems == 13);
	Menu_Draw(&s_options_menu);
	for (int i = 0; i < s_options_menu.nitems; i++)
	{
		menucommon_s *item = s_options_menu.items[i];
		assert(s_options_menu.x - 16 - (int)strlen(item->name) * 8 >= 0);
		assert(s_options_menu.y + item->y >= 40 && s_options_menu.y + item->y + 8 < 232);
		assert(strcmp(item->name, "sound backend") && strcmp(item->name, "mouse speed"));
	}
	Cvar_Set("vid_renderer", "of"); Cvar_Set("viewsize", "80");
	Cvar_Set("ogg_enable", "1"); Cvar_Set("joy_pitchspeed", "-240");
	Key_SetBinding(K_BTN_SOUTH, "weapnext");
	ControlsResetDefaultsFunc(NULL);
	assert(!strcmp(Cvar_Get("vid_renderer", "", 0)->string, "of"));
	assert(Cvar_VariableValue("viewsize") == 80 && !strcmp(keybindings[K_BTN_SOUTH], "weapnext"));
	assert(Cvar_VariableValue("joy_pitchspeed") == 120 && Cvar_VariableValue("cl_run") == 1);
	for (unsigned i = 0; i < ARRLEN(controller_bindnames); i++)
		assert(strlen(controller_bindnames[i][1]) <= 18);
	cls.key_dest = key_menu; M_ForceMenuOff(); assert(writes == 1);
	M_ForceMenuOff(); assert(writes == 1);
	puts("PASS: supported compact Options and pad labels fit 320x240; scoped reset preserves video/bindings; one save on menu exit");
}
