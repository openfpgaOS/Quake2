/* Exercise the Pocket Video menu through the real menu key/slider handlers. */
#include <assert.h>
#include <stdio.h>
#include "../../src/quake2/src/client/menu/videomenu.c"
#include "../../src/quake2/src/client/menu/qmenu.c"

viddef_t viddef = {320, 240};
static cvar_t test_vars[32];
static char names[32][48], values[32][48];
static int num_vars, restart_commands, closes, pops;
static int keep_commands, now_ms;
static menuframework_s *pushed;

cvar_t *Cvar_Get(const char *name, const char *value, int flags)
{
	for (int i = 0; i < num_vars; i++)
		if (!strcmp(test_vars[i].name, name))
		{
			test_vars[i].flags |= flags;
			return &test_vars[i];
		}
	assert(num_vars < 32);
	int i = num_vars++;
	snprintf(names[i], sizeof(names[i]), "%s", name);
	snprintf(values[i], sizeof(values[i]), "%s", value);
	test_vars[i].name = names[i]; test_vars[i].string = values[i];
	test_vars[i].value = strtof(value, NULL); test_vars[i].flags = flags;
	return &test_vars[i];
}

float Cvar_VariableValue(const char *name)
{
	for (int i = 0; i < num_vars; i++)
		if (!strcmp(test_vars[i].name, name)) return test_vars[i].value;
	return 0;
}

void Cvar_SetValue(const char *name, float value)
{
	cvar_t *var = Cvar_Get(name, "0", 0);
	var->value = value;
	snprintf(var->string, sizeof(values[0]), "%.9g", value);
}

cvar_t *Cvar_Set(const char *name, const char *value)
{
	Cvar_SetValue(name, strtof(value, NULL));
	return Cvar_Get(name, "0", 0);
}

void Cbuf_AddText(const char *text)
{
	/* The question may only come after the restart it asks about. */
	if (!strcmp(text, "vid_restart\nwait\nwait\nmenu_videokeep\n")) keep_commands++;
	else assert(!strcmp(text, "vid_restart\n"));
	restart_commands++;
}
void M_PushMenu(menuframework_s *menu) { pushed = menu; }
int Sys_Milliseconds(void) { return now_ms; }
void Draw_CharScaled(int x, int y, int num, float scale) { (void)x; (void)y; (void)num; (void)scale; }
void Draw_PicScaled(int x, int y, const char *n, float s) { (void)x; (void)y; (void)n; (void)s; }
void Com_sprintf(char *d, int n, const char *f, ...) { va_list a; va_start(a, f); vsnprintf(d, n, f, a); va_end(a); }
int Q_strlcpy(char *d, const char *s, int n) { return snprintf(d, n, "%s", s); }
void Draw_Fill(int x, int y, int w, int h, int c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
void M_ForceMenuOff(void) { closes++; }
void M_PopMenu(void) { pops++; }
float SCR_GetMenuScale(void) { return 1; }
int Key_GetMenuKey(int key) { return key; }

static void select_item(const char *name)
{
	for (int i = 0; i < s_opengl_menu.nitems; i++)
	{
		menucommon_s *item = s_opengl_menu.items[i];
		if (!strcmp(item->name, name))
		{
			s_opengl_menu.cursor = i;
			return;
		}
	}
	assert(!"menu item missing");
}

static void slide(const char *name, int key)
{
	select_item(name);
	VID_MenuKey(key);
}

static void apply(void)
{
	select_item("apply");
	VID_MenuKey(K_ENTER);
}

int main(void)
{
	Cvar_Get("vid_renderer", "of", CVAR_ARCHIVE);
	Cvar_Get("r_mode", "0", CVAR_ARCHIVE);
	Cvar_Get("vid_fullscreen", "1", CVAR_ARCHIVE);
	VID_MenuInit();
	const char *expected[] = {"brightness", "minimum light", "field of view",
		"screen size", "show fps", "texture filter", "resolution", "reset to default", "apply"};
	assert(s_opengl_menu.nitems == (int)(sizeof(expected) / sizeof(*expected)));
	for (int i = 0; i < s_opengl_menu.nitems; i++)
		assert(!strcmp(((menucommon_s *)s_opengl_menu.items[i])->name, expected[i]));
	assert(strstr(s_opengl_menu.statusbar, "320x240"));
	assert(!(Cvar_Get("of_menu_gamma", "0", 0)->flags & CVAR_ARCHIVE));
	assert(!(Cvar_Get("of_menu_minlight", "0", 0)->flags & CVAR_ARCHIVE));
	/* Opening or applying an unchanged menu must not reload game resources. */
	apply(); assert(closes == 1 && restart_commands == 0);
	VID_MenuInit();
	s_opengl_menu.cursor = 0; VID_MenuKey(K_UPARROW);
	assert(s_opengl_menu.cursor == s_opengl_menu.nitems - 1);
	VID_MenuKey(K_DOWNARROW); assert(s_opengl_menu.cursor == 0);

	/* Brightness/light-table edits are staged. Back cancels them, and a new
	 * menu starts from the actual applied values. */
	slide("brightness", K_RIGHTARROW);
	slide("minimum light", K_RIGHTARROW);
	assert(Cvar_VariableValue("vid_gamma") == 1.2f);
	assert(Cvar_VariableValue("gl1_minlight") == 0);
	assert(strstr(s_opengl_menu.statusbar, "apply"));
	VID_MenuKey(K_ESCAPE); assert(pops == 1 && restart_commands == 0);
	VID_MenuInit();
	assert(Cvar_VariableValue("of_menu_gamma") == 1.2f);
	assert(Cvar_VariableValue("of_menu_minlight") == 0);

	/* Live FOV, view size and FPS controls take effect without a restart. */
	slide("field of view", K_RIGHTARROW);
	slide("screen size", K_LEFTARROW);
	slide("show fps", K_RIGHTARROW);
	assert(Cvar_VariableValue("fov") == 91);
	assert(Cvar_VariableValue("viewsize") == 90);
	assert(Cvar_VariableValue("cl_showfps") == 1);
	slide("show fps", K_LEFTARROW);
	assert(Cvar_VariableValue("cl_showfps") == 0);
	/* The texture filter starts on, is saved, and needs no restart. */
	assert(Cvar_VariableValue("of_texfilter") == 1 && s_pocket_filter.curvalue == 1);
	assert(Cvar_Get("of_texfilter", "0", 0)->flags & CVAR_ARCHIVE);
	slide("texture filter", K_LEFTARROW);
	assert(Cvar_VariableValue("of_texfilter") == 0);
	VID_MenuInit(); assert(s_pocket_filter.curvalue == 0);
	select_item("reset to default"); VID_MenuKey(K_ENTER);
	assert(Cvar_VariableValue("of_texfilter") == 1 && s_pocket_filter.curvalue == 1);
	slide("field of view", K_RIGHTARROW);
	apply(); assert(restart_commands == 0);
	assert(Cvar_VariableValue("r_mode") == 0);
	assert(Cvar_VariableValue("vid_fullscreen") == 1);
	assert(!strcmp(Cvar_Get("vid_renderer", "of", 0)->string, "of"));

	VID_MenuInit();
	slide("brightness", K_RIGHTARROW);
	slide("minimum light", K_RIGHTARROW);
	float gamma = Cvar_VariableValue("of_menu_gamma");
	apply(); assert(restart_commands == 1);
	assert(Cvar_VariableValue("vid_gamma") == gamma);
	assert(Cvar_VariableValue("gl1_minlight") == 4);
	VID_MenuInit(); apply(); assert(restart_commands == 1);

	/* Restoring defaults really resets supported values. Reload-dependent
	 * defaults remain staged until Apply, and both edits cause one reload. */
	VID_MenuInit();
	select_item("reset to default"); VID_MenuKey(K_ENTER);
	assert(Cvar_VariableValue("fov") == 90);
	assert(Cvar_VariableValue("viewsize") == 100);
	assert(Cvar_VariableValue("cl_showfps") == 0);
	assert(Cvar_VariableValue("of_menu_gamma") == 1.2f);
	assert(Cvar_VariableValue("of_menu_minlight") == 0);
	assert(Cvar_VariableValue("vid_gamma") == gamma);
	assert(Cvar_VariableValue("gl1_minlight") == 4);
	apply(); assert(restart_commands == 2);
	assert(Cvar_VariableValue("vid_gamma") == 1.2f);
	assert(Cvar_VariableValue("gl1_minlight") == 0);

	VID_MenuInit();
	for (int i = 0; i < 100; i++) slide("screen size", K_LEFTARROW);
	assert(Cvar_VariableValue("viewsize") == 40);
	for (int i = 0; i < 100; i++) slide("field of view", K_RIGHTARROW);
	assert(Cvar_VariableValue("fov") == 120);
	assert(restart_commands == 2);
	/* 640x480: nothing changes before Apply, and backing out forgets it. */
	VID_MenuInit();
	select_item("reset to default"); VID_MenuKey(K_ENTER);
	apply(); restart_commands = 0;
	VID_MenuInit();
	slide("resolution", K_RIGHTARROW);
	assert(strstr(s_opengl_menu.statusbar, "apply"));
	assert(Cvar_VariableValue("of_mode") == 0 && Cvar_VariableValue("of_hires") == 0);
	VID_MenuKey(K_ESCAPE);
	VID_MenuInit(); apply(); assert(restart_commands == 0);

	for (int run = 0; run < 8; run++)
	{
		int way = run & 3, middle = run < 4, value = middle ? 2 : 1;
		/* Apply tries the mode without saving it. */
		restart_commands = keep_commands = 0; pushed = NULL;
		VID_MenuInit(); slide("resolution", K_RIGHTARROW); if (!middle) slide("resolution", K_RIGHTARROW); apply();
		assert(restart_commands == 1 && keep_commands == 1);
		assert(Cvar_VariableValue("of_mode") == value && Cvar_VariableValue("of_hires") == 0);
		viddef.width = middle ? 400 : 640; viddef.height = middle ? 300 : 480;
		PocketKeep_f(); assert(pushed == &s_keep_menu && s_keep_menu.cursor == 0);
		assert(!strcmp(s_keep_keep.generic.name, middle ? "keep 400x300" : "keep 640x480"));
		now_ms += 60000; s_keep_menu.draw();	/* a long load costs little of the time */
		assert(Cvar_VariableValue("of_mode") == value);
		if (way == 0)			/* no answer */
			for (int i = 0; i < 160 && Cvar_VariableValue("of_mode"); i++) { now_ms += 100; s_keep_menu.draw(); }
		else if (way == 1) s_keep_menu.key(K_ESCAPE);
		else if (way == 2) s_keep_menu.key(K_ENTER);	/* the first line goes back */
		else { s_keep_menu.key(K_DOWNARROW); s_keep_menu.key(K_ENTER); }
		assert(Cvar_VariableValue("of_mode") == (way == 3 ? value : 0) && Cvar_VariableValue("of_hires") == (way == 3 ? value : 0));
		assert(restart_commands == (way == 3 ? 1 : 2));
		if (way == 3)
		{
			/* Going back to 320x240 needs no question and is saved at once. */
			restart_commands = keep_commands = 0;
			VID_MenuInit(); slide("resolution", K_LEFTARROW); if (!middle) slide("resolution", K_LEFTARROW); apply();
			assert(restart_commands == 1 && keep_commands == 0);
			assert(Cvar_VariableValue("of_mode") == 0 && Cvar_VariableValue("of_hires") == 0);
		}
		viddef.width = 320; viddef.height = 240;
	}
	/* The mode could not be set: no question. */
	pushed = NULL; viddef.width = 320; PocketKeep_f(); assert(!pushed);
	puts("PASS: Pocket Video menu controls, staging, defaults and conditional restart");
	return 0;
}
