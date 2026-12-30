/* Real pad backend: migration, rebinding, menu transitions and analog options. */
#include <assert.h>
#include "../../src/quake2/openfpga/input_of.c"

client_static_t cls;
client_state_t cl;
cvar_t *cl_run;
char *keybindings[K_LAST];
static cvar_t vars[32];
static int num_vars, now, event_count, menu_confirm_closes;
static of_input_state_t sample;
static int pressed[K_LAST], events[K_LAST];
static const char *last_binding;

cvar_t *Cvar_Get(const char *name, const char *value, int flags)
{
	for (int i = 0; i < num_vars; i++)
		if (!strcmp(vars[i].name, name)) { vars[i].flags |= flags; return &vars[i]; }
	assert(num_vars < 32);
	cvar_t *v = &vars[num_vars++];
	v->name = strdup(name); v->string = strdup(value); v->value = atof(value); v->flags = flags;
	return v;
}
cvar_t *Cvar_Set(const char *name, const char *value)
{
	cvar_t *v = Cvar_Get(name, value, 0);
	free(v->string); v->string = strdup(value); v->value = atof(value); return v;
}
void Cvar_SetValue(const char *name, float value)
{
	char text[32]; snprintf(text, sizeof(text), "%.9g", value); Cvar_Set(name, text);
}
void Key_SetBinding(int key, char *binding)
{
	free(keybindings[key]); keybindings[key] = binding ? strdup(binding) : NULL;
}
void Key_Event(int key, qboolean down, qboolean special)
{
	(void)special;
	event_count++; events[key]++; pressed[key] = down;
	if (down && key == K_ESCAPE) cls.key_dest = cls.key_dest == key_menu ? key_game : key_menu;
	else if (down && cls.key_dest == key_menu && key == K_BTN_SOUTH && menu_confirm_closes)
		cls.key_dest = key_game;
	else if (down && cls.key_dest == key_game) last_binding = keybindings[key];
}
void Char_Event(int key) { (void)key; }
int Sys_Milliseconds(void) { return now; }
void of_input_poll(void) { now += 16; }
uint32_t of_input_state(int player, of_input_state_t *out) { assert(player == 0); *out = sample; return sample.buttons; }
void of_input_keyboard_state(of_keyboard_state_t *out) { memset(out, 0, sizeof(*out)); }
static of_mouse_state_t mouse_sample;
kbutton_t in_strafe;
void of_input_mouse_state(of_mouse_state_t *out)
{
	*out = mouse_sample;
	mouse_sample.dx = mouse_sample.dy = 0; mouse_sample.buttons_pressed = mouse_sample.buttons_released = 0;
}

static void poll(uint32_t buttons) { sample.buttons = buttons; IN_Update(); }
static void migration(void)
{
	Key_SetBinding(K_BTN_SOUTH, "weapprev");
	Key_SetBinding(K_BTN_NORTH, "");
	IN_Init();
	assert(!strcmp(keybindings[K_BTN_SOUTH], "weapprev"));
	assert(!strcmp(keybindings[K_BTN_NORTH], ""));
	assert(!strcmp(keybindings[K_BTN_WEST], "+moveup"));
	assert(!strcmp(keybindings[K_TRIG_RIGHT], "+attack"));
	assert(!strcmp(keybindings[K_DPAD_LEFT], "+left"));
	assert(!strcmp(keybindings[K_DPAD_LEFT_ALT], "+moveleft"));
	assert(!strcmp(keybindings[K_BTN_SOUTH_ALT], "+lookup"));
	assert(!strcmp(keybindings[K_SHOULDER_RIGHT], ""));
	assert(Cvar_Get("of_pad_bindings", "0", 0)->value == 2);
	assert(Cvar_Get("of_pad_bindings", "0", 0)->flags & CVAR_ARCHIVE);
	Key_SetBinding(K_TRIG_RIGHT, NULL);
	IN_Init();
	assert(!keybindings[K_TRIG_RIGHT]); /* An intentional unbind survives restart. */
	for (int i = 0; i < K_LAST; i++) Key_SetBinding(i, NULL);
	Cvar_SetValue("of_pad_bindings", 0);
	IN_Init();
	assert(!strcmp(keybindings[K_BTN_SOUTH], "+attack"));
	assert(!strcmp(keybindings[K_BTN_NORTH], "+movedown"));
	/* The version 1 layout is replaced, custom bindings included. */
	Key_SetBinding(K_DPAD_LEFT, "+moveleft");
	Key_SetBinding(K_BTN_EAST, "weapnext");
	Key_SetBinding(K_SHOULDER_LEFT, "+left");
	Cvar_SetValue("of_pad_bindings", 1);
	IN_Init();
	assert(!strcmp(keybindings[K_DPAD_LEFT], "+left"));
	assert(!strcmp(keybindings[K_BTN_EAST], "invuse"));
	assert(!strcmp(keybindings[K_SHOULDER_LEFT], ""));
	assert(!strcmp(keybindings[K_TRIG_LEFT], "+speed"));
	assert(!strcmp(keybindings[K_BTN_WEST_ALT], "weapnext"));
	assert(!strcmp(keybindings[K_BTN_NORTH_ALT], "weapprev"));
}
/* L1 strafes with the d-pad, R1 gives the face buttons their second action,
 * read every poll; menus get the plain keys. */
static void
modifiers(void)
{
	poll(OF_BTN_LEFT);
	assert(pressed[K_DPAD_LEFT] && !pressed[K_DPAD_LEFT_ALT]);
	poll(OF_BTN_LEFT | OF_BTN_L1);
	assert(!pressed[K_DPAD_LEFT] && pressed[K_DPAD_LEFT_ALT] && pressed[K_SHOULDER_LEFT]);
	poll(OF_BTN_LEFT);
	assert(pressed[K_DPAD_LEFT] && !pressed[K_DPAD_LEFT_ALT]);
	poll(0);
	poll(OF_BTN_R1);
	poll(OF_BTN_R1 | OF_BTN_A);
	assert(pressed[K_BTN_SOUTH_ALT] && !pressed[K_BTN_SOUTH]);
	assert(!strcmp(last_binding, "+lookup"));
	poll(OF_BTN_A);
	assert(pressed[K_BTN_SOUTH] && !pressed[K_BTN_SOUTH_ALT]);
	poll(0);
	assert(!pressed[K_BTN_SOUTH] && !pressed[K_BTN_SOUTH_ALT]);
	poll(OF_BTN_R1); poll(OF_BTN_R1 | OF_BTN_X); assert(!strcmp(last_binding, "weapnext"));
	poll(OF_BTN_R1); poll(OF_BTN_R1 | OF_BTN_Y); assert(!strcmp(last_binding, "weapprev"));
	poll(0);
	cls.key_dest = key_menu; poll(0);
	poll(OF_BTN_R1 | OF_BTN_A);
	assert(pressed[K_BTN_SOUTH] && !pressed[K_BTN_SOUTH_ALT]);
	poll(0); cls.key_dest = key_game; poll(0); poll(0);
}
static void digital_and_menus(void)
{
	poll(OF_BTN_UP | OF_BTN_A | OF_BTN_X);
	assert(pressed[K_DPAD_UP] && pressed[K_BTN_SOUTH] && pressed[K_BTN_WEST]);
	assert(!events[K_UPARROW]);
	int before = event_count; poll(OF_BTN_UP | OF_BTN_A | OF_BTN_X); assert(event_count == before);
	usercmd_t cmd = {.forwardmove = 123, .upmove = 42, .buttons = BUTTON_ATTACK};
	usercmd_t expected = cmd; IN_Move(&cmd); assert(!memcmp(&cmd, &expected, sizeof(cmd)));
	poll(0);
	Key_SetBinding(K_BTN_SOUTH, "weapnext");
	poll(OF_BTN_A); assert(!strcmp(last_binding, "weapnext"));
	cmd = (usercmd_t){0}; IN_Move(&cmd); assert(cmd.buttons == 0 && cmd.upmove == 0);
	poll(OF_BTN_START | OF_BTN_A);
	assert(cls.key_dest == key_menu && !pressed[K_BTN_SOUTH]);
	poll(OF_BTN_A); assert(!pressed[K_BTN_SOUTH]);
	poll(OF_BTN_START | OF_BTN_A);
	assert(cls.key_dest == key_game && !pressed[K_BTN_SOUTH]);
	poll(0); poll(OF_BTN_A); assert(pressed[K_BTN_SOUTH]);
	poll(0);
	/* A menu callback closes the menu during dispatch: release its confirm. */
	cls.key_dest = key_menu; poll(0); menu_confirm_closes = 1; last_binding = NULL;
	poll(OF_BTN_A | OF_BTN_B | OF_BTN_R2);
	assert(cls.key_dest == key_game && !pressed[K_BTN_SOUTH]);
	assert(!pressed[K_BTN_EAST] && !pressed[K_TRIG_RIGHT] && !last_binding);
	menu_confirm_closes = 0; poll(0);
}
static void analog(void)
{
	sample.joy_lx = 32767; sample.joy_ly = -32768;
	sample.joy_rx = 16384; sample.joy_ry = 16384;
	cls.rframetime = .1f; poll(0);
	Cvar_SetValue("cl_run", 1); Cvar_SetValue("joy_yawspeed", 180); Cvar_SetValue("joy_pitchspeed", 120);
	memset(cl.viewangles, 0, sizeof(cl.viewangles));
	usercmd_t cmd = {0}; IN_Move(&cmd);
	assert(cmd.sidemove == 299 && cmd.forwardmove == 300);
	assert(fabsf(cl.viewangles[YAW] - 9) < .0001f && fabsf(cl.viewangles[PITCH] - 6) < .0001f);
	Cvar_SetValue("cl_run", 0); Cvar_SetValue("joy_yawspeed", 360); Cvar_SetValue("joy_pitchspeed", -240);
	memset(cl.viewangles, 0, sizeof(cl.viewangles)); cmd = (usercmd_t){0}; IN_Move(&cmd);
	assert(cmd.sidemove == 149 && cmd.forwardmove == 150);
	assert(fabsf(cl.viewangles[YAW] - 18) < .0001f && fabsf(cl.viewangles[PITCH] + 12) < .0001f);
	for (int dest = key_console; dest <= key_menu; dest++)
	{
		cls.key_dest = dest; usercmd_t expected = cmd; vec3_t angles; VectorCopy(cl.viewangles, angles);
		IN_Move(&cmd); assert(!memcmp(&cmd, &expected, sizeof(cmd))); assert(!memcmp(angles, cl.viewangles, sizeof(angles)));
	}
	cls.key_dest = key_game; cl.attractloop = true;
	usercmd_t expected = cmd; IN_Move(&cmd); assert(!memcmp(&cmd, &expected, sizeof(cmd))); cl.attractloop = false;
	sample.joy_lx = sample.joy_ly = sample.joy_rx = sample.joy_ry = 2000; poll(0);
	cmd = (usercmd_t){0}; IN_Move(&cmd); assert(cmd.sidemove == 0 && cmd.forwardmove == 0);
}
/* Mouse at the dock: default keys once, clicks, look, strafe, and nothing outside the game. */
static void mouse(void)
{
	usercmd_t cmd = {0};
	assert(!keybindings[K_MOUSE1]);
	mouse_sample.present = 1; poll(0);
	assert(!strcmp(keybindings[K_MOUSE1], "+attack"));
	Key_SetBinding(K_MOUSE1, NULL); poll(0); assert(!keybindings[K_MOUSE1]);
	int before = events[K_MOUSE1];
	mouse_sample.buttons_pressed = 1; poll(0);	/* a click shorter than a frame */
	assert(events[K_MOUSE1] == before + 2 && !pressed[K_MOUSE1]);
	mouse_sample.buttons = mouse_sample.buttons_pressed = 2; poll(0); assert(pressed[K_MOUSE2]);
	poll(0); assert(pressed[K_MOUSE2]);
	mouse_sample.buttons = 0; poll(0); assert(!pressed[K_MOUSE2]);
	Cvar_SetValue("sensitivity", 3);
	memset(cl.viewangles, 0, sizeof(cl.viewangles));
	mouse_sample.dx = 60; poll(0); mouse_sample.dx = 40; mouse_sample.dy = 50; poll(0); IN_Move(&cmd);
	assert(fabsf(cl.viewangles[YAW] + 6.6f) < .0001f && fabsf(cl.viewangles[PITCH] - 3.3f) < .0001f);
	assert(!cmd.sidemove && !cmd.forwardmove);
	IN_Move(&cmd); assert(fabsf(cl.viewangles[YAW] + 6.6f) < .0001f);	/* used once */
	in_strafe.state = 1; mouse_sample.dx = 100; poll(0); IN_Move(&cmd); in_strafe.state = 0;
	assert(cmd.sidemove == 240 && fabsf(cl.viewangles[YAW] + 6.6f) < .0001f);
	cls.key_dest = key_menu; mouse_sample.dx = 100; poll(0); cls.key_dest = key_game; poll(0);
	cmd = (usercmd_t){0}; IN_Move(&cmd); assert(fabsf(cl.viewangles[YAW] + 6.6f) < .0001f);
}
int main(void)
{
	cls.key_dest = key_game; cls.state = ca_active;
	cl_run = Cvar_Get("cl_run", "1", CVAR_ARCHIVE);
	migration(); digital_and_menus(); modifiers(); analog(); mouse();
	puts("PASS: pad binding migration/rebinding, L1/R1 modifiers, menu release/suppression, no duplicate digital input, sensitivity/inversion/run and menu gating");
}
