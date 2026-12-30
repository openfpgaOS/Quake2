/*
 * Direct OpenFPGAOS pad input backend.
 */

#include "../src/client/header/client.h"
#include "../src/client/header/keyboard.h"
#include "../src/client/input/header/input.h"

#include "of.h"
#include "of_input.h"
#if OFQ2_GPU_PROFILE
#include "of_emit_q2.h"
static int ofq2_profile_chord;
static uint32_t ofq2_profile_suppressed;
#endif

#include <string.h>

int sys_frame_time;
cvar_t *freelook;
cvar_t *lookstrafe;
cvar_t *joy_layout;
cvar_t *gyro_mode;
cvar_t *m_pitch;
qboolean joy_altselector_pressed = false;
qboolean japanese_confirm = false;
gamepad_labels_t joy_current_lbls = LBL_XBOX;
qboolean show_gamepad = true;
qboolean show_haptic = false;
qboolean show_gyro = false;

static of_input_state_t pad;
static uint32_t prev_buttons;
static uint32_t pad_suppressed;
static keydest_t pad_dest;
static cvar_t *pad_yawspeed, *pad_pitchspeed;
static cvar_t *sensitivity, *m_yaw_scale, *m_forward_scale, *m_side_scale;
static int mouse_dx, mouse_dy;	/* counts since the last IN_Move */

/* The Quake port's layout. L1 and R1 are held modifiers: L1 turns the
 * d-pad's turn into a strafe, and R1 gives the face buttons a second
 * action (look up/down, next/previous weapon). Each modified action is a
 * separate _ALT key with its own binding, so the menu rebinds it like any
 * other key. The modifier is read every poll, as in Quake: pressing or
 * releasing it under a held button releases one key and presses the other. */
static const struct {
	uint32_t mask;
	int key;
	char *binding;
	uint32_t modifier;
	int alt_key;
	char *alt_binding;
} pad_keys[] = {
	{OF_BTN_SELECT, K_BTN_BACK, "inven"},
	{OF_BTN_UP, K_DPAD_UP, "+forward"},
	{OF_BTN_DOWN, K_DPAD_DOWN, "+back"},
	{OF_BTN_LEFT, K_DPAD_LEFT, "+left", OF_BTN_L1, K_DPAD_LEFT_ALT, "+moveleft"},
	{OF_BTN_RIGHT, K_DPAD_RIGHT, "+right", OF_BTN_L1, K_DPAD_RIGHT_ALT, "+moveright"},
	{OF_BTN_A, K_BTN_SOUTH, "+attack", OF_BTN_R1, K_BTN_SOUTH_ALT, "+lookup"},
	{OF_BTN_B, K_BTN_EAST, "invuse", OF_BTN_R1, K_BTN_EAST_ALT, "+lookdown"},
	{OF_BTN_X, K_BTN_WEST, "+moveup", OF_BTN_R1, K_BTN_WEST_ALT, "weapnext"},
	{OF_BTN_Y, K_BTN_NORTH, "+movedown", OF_BTN_R1, K_BTN_NORTH_ALT, "weapprev"},
	{OF_BTN_L1, K_SHOULDER_LEFT, ""},
	{OF_BTN_R1, K_SHOULDER_RIGHT, ""},
	{OF_BTN_L2, K_TRIG_LEFT, "+speed"},
	{OF_BTN_R2, K_TRIG_RIGHT, "+attack"},
};
#define PAD_KEYS (sizeof(pad_keys) / sizeof(pad_keys[0]))
#define PAD_BINDINGS_VERSION 2
static int pad_sent[PAD_KEYS];	/* key each button holds down, 0 if none */

static void
edge_key(uint32_t buttons, uint32_t changed, uint32_t mask, int key)
{
	if (changed & mask)
	{
		Key_Event(key, (buttons & mask) ? true : false, true);
	}
}

static void
pad_check_destination(uint32_t buttons)
{
	if (pad_dest != cls.key_dest)
	{
		/* Release held gameplay actions on opening a menu, and require a
		 * fresh press after closing it. The confirm button must not fire. */
		pad_suppressed |= buttons & ~OF_BTN_START;
		pad_dest = cls.key_dest;
	}
}

/* Modifiers apply in play only; menus and the console see the plain keys. */
static int
pad_wanted_key(unsigned i, uint32_t buttons)
{
	if (!(buttons & pad_keys[i].mask))
	{
		return 0;
	}
	if (pad_keys[i].modifier && (buttons & pad_keys[i].modifier) &&
		cls.key_dest == key_game)
	{
		return pad_keys[i].alt_key;
	}
	return pad_keys[i].key;
}

static void
pad_key_events(uint32_t buttons)
{
	for (unsigned i = 0; i < PAD_KEYS; i++)
	{
		int want = pad_wanted_key(i, buttons & ~pad_suppressed);
		if (want != pad_sent[i])
		{
			if (pad_sent[i])
			{
				Key_Event(pad_sent[i], false, true);
			}
			pad_sent[i] = want;
			if (want)
			{
				Key_Event(want, true, true);
			}
		}
		/* A callback can leave a menu on this individual button. Block the
		 * rest of the same input sample before any one-shot game binding. */
		pad_check_destination(buttons);
	}
}

/* ── Real keyboard: Pocket dock, or MiSTer USB via hps_keyboard.v ─────
 *
 * of_keyboard_state_t reports USB HID usage IDs -- a level-triggered
 * 256-bit map plus pressed/released edge masks already computed by the
 * input HAL -- so this only translates and forwards.
 *
 * Quake2 splits the two roles a keypress plays: Key_Event() with
 * special=true drives commands and bindings, while a PRINTABLE key passes
 * special=false and its character is delivered separately by Char_Event()
 * (see the "Everything that's not a special char" gate in cl_keyboard.c).
 * Getting that split wrong is what makes the console accept movement keys
 * but refuse typed text, so is_char below tracks it per key.
 *
 * Both the HID function-key block and Quake2's K_F1..K_F12 are contiguous,
 * so that range maps arithmetically.  Q2 has real keypad codes, so the HID
 * keypad maps 1:1 instead of being folded onto the main row. */
static int
hid_to_q2key(unsigned usage, int *is_char)
{
	*is_char = 0;

	if (usage >= 0x04u && usage <= 0x1Du)
	{
		*is_char = 1;
		return 'a' + (int)(usage - 0x04u);
	}
	if (usage >= 0x1Eu && usage <= 0x26u)
	{
		*is_char = 1;
		return '1' + (int)(usage - 0x1Eu);
	}
	if (usage >= 0x3Au && usage <= 0x45u)
	{
		return K_F1 + (int)(usage - 0x3Au);
	}

	switch (usage)
	{
		/* Printable ASCII: Char_Event() also gets these. */
		case 0x27u: *is_char = 1; return '0';
		case 0x2Cu: *is_char = 1; return K_SPACE;
		case 0x2Du: *is_char = 1; return '-';
		case 0x2Eu: *is_char = 1; return '=';
		case 0x2Fu: *is_char = 1; return '[';
		case 0x30u: *is_char = 1; return ']';
		case 0x31u: *is_char = 1; return '\\';
		case 0x33u: *is_char = 1; return ';';
		case 0x34u: *is_char = 1; return '\'';
		case 0x35u: *is_char = 1; return '`';
		case 0x36u: *is_char = 1; return ',';
		case 0x37u: *is_char = 1; return '.';
		case 0x38u: *is_char = 1; return '/';

		/* Command keys. */
		case 0x28u: return K_ENTER;
		case 0x29u: return K_ESCAPE;
		case 0x2Au: return K_BACKSPACE;
		case 0x2Bu: return K_TAB;
		case 0x39u: return K_CAPSLOCK;
		case 0x48u: return K_PAUSE;
		case 0x49u: return K_INS;
		case 0x4Au: return K_HOME;
		case 0x4Bu: return K_PGUP;
		case 0x4Cu: return K_DEL;
		case 0x4Du: return K_END;
		case 0x4Eu: return K_PGDN;
		case 0x4Fu: return K_RIGHTARROW;
		case 0x50u: return K_LEFTARROW;
		case 0x51u: return K_DOWNARROW;
		case 0x52u: return K_UPARROW;

		/* Keypad. */
		case 0x53u: return K_KP_NUMLOCK;
		case 0x54u: return K_KP_SLASH;
		case 0x55u: return K_KP_STAR;
		case 0x56u: return K_KP_MINUS;
		case 0x57u: return K_KP_PLUS;
		case 0x58u: return K_KP_ENTER;
		case 0x59u: return K_KP_END;
		case 0x5Au: return K_KP_DOWNARROW;
		case 0x5Bu: return K_KP_PGDN;
		case 0x5Cu: return K_KP_LEFTARROW;
		case 0x5Du: return K_KP_5;
		case 0x5Eu: return K_KP_RIGHTARROW;
		case 0x5Fu: return K_KP_HOME;
		case 0x60u: return K_KP_UPARROW;
		case 0x61u: return K_KP_PGUP;
		case 0x62u: return K_KP_INS;
		case 0x63u: return K_KP_DEL;
		case 0x67u: return K_KP_EQUALS;
		default:    return 0;
	}
}

/* US-layout shift, for the character Char_Event() receives. */
static int
shift_char(int c)
{
	if (c >= 'a' && c <= 'z')
	{
		return c - 'a' + 'A';
	}

	switch (c)
	{
		case '1': return '!';
		case '2': return '@';
		case '3': return '#';
		case '4': return '$';
		case '5': return '%';
		case '6': return '^';
		case '7': return '&';
		case '8': return '*';
		case '9': return '(';
		case '0': return ')';
		case '-': return '_';
		case '=': return '+';
		case '[': return '{';
		case ']': return '}';
		case '\\': return '|';
		case ';': return ':';
		case '\'': return '"';
		case '`': return '~';
		case ',': return '<';
		case '.': return '>';
		case '/': return '?';
		default:  return c;
	}
}

static void
poll_real_keyboard(void)
{
	static int prev_ctrl, prev_shift, prev_alt;
	of_keyboard_state_t kb;
	unsigned w;
	int shifted;

	of_input_keyboard_state(&kb);

	if (!kb.present)
	{
		/* Unplugged mid-hold: release what we were reporting held. */
		if (prev_ctrl)  Key_Event(K_CTRL,  false, true);
		if (prev_shift) Key_Event(K_SHIFT, false, true);
		if (prev_alt)   Key_Event(K_ALT,   false, true);
		prev_ctrl = prev_shift = prev_alt = 0;
		/* kb.modifiers and kb.keys_pressed are 0; keys_released, below,
		   holds the keys that were down. */
	}

	shifted = (kb.modifiers & 0x22u) != 0;

	for (w = 0; w < OF_KEYBOARD_WORDS; w++)
	{
		uint32_t dn = kb.keys_pressed[w];
		uint32_t up = kb.keys_released[w];

		while (dn)
		{
			unsigned b = (unsigned)__builtin_ctz(dn);
			int is_char, k;

			dn &= dn - 1u;
			k = hid_to_q2key(w * 32u + b, &is_char);
			if (!k)
			{
				continue;
			}
			Key_Event(k, true, is_char ? false : true);
			if (is_char)
			{
				Char_Event(shifted ? shift_char(k) : k);
			}
		}

		while (up)
		{
			unsigned b = (unsigned)__builtin_ctz(up);
			int is_char, k;

			up &= up - 1u;
			k = hid_to_q2key(w * 32u + b, &is_char);
			if (k)
			{
				Key_Event(k, false, is_char ? false : true);
			}
		}
	}

	/* Collapse L/R onto one code, then edge off the collapsed level -- so
	   holding LCtrl and adding RCtrl does not send a second keydown. */
	{
		int ctrl  = (kb.modifiers & 0x11u) != 0;
		int shift = (kb.modifiers & 0x22u) != 0;
		int alt   = (kb.modifiers & 0x44u) != 0;

		if (ctrl != prev_ctrl)
		{
			Key_Event(K_CTRL, ctrl ? true : false, true);
		}
		if (shift != prev_shift)
		{
			Key_Event(K_SHIFT, shift ? true : false, true);
		}
		if (alt != prev_alt)
		{
			Key_Event(K_ALT, alt ? true : false, true);
		}
		prev_ctrl = ctrl;
		prev_shift = shift;
		prev_alt = alt;
	}
}

/* Keys for keyboard and mouse, set once, when the first mouse shows up: the
 * original defaults walk with the arrow keys. A player who already put
 * +forward on a letter keeps the whole layout. */
static void
mouse_default_bindings(void)
{
	static const struct { int key; char *binding; } keys[] = {
		{'w', "+forward"}, {'s', "+back"}, {'a', "+moveleft"}, {'d', "+moveright"},
		{K_SPACE, "+moveup"}, {'c', "+movedown"},
		{K_MOUSE1, "+attack"}, {K_MOUSE2, "+moveup"}, {K_MOUSE3, "weapnext"},
	};
	cvar_t *done = Cvar_Get("of_mouse_bindings", "0", CVAR_ARCHIVE);

	if (done->value)
	{
		return;
	}
	Cvar_SetValue("of_mouse_bindings", 1);
	for (int k = 'a'; k <= 'z'; k++)
	{
		if (keybindings[k] && !strcmp(keybindings[k], "+forward"))
		{
			return;
		}
	}
	for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
	{
		Key_SetBinding(keys[i].key, keys[i].binding);
	}
}

/* Mouse at the Pocket dock or on MiSTer. The OS adds up the movement and the
 * button edges of all reports since the last call. It has no wheel. */
static void
poll_mouse(void)
{
	static const int keys[] = {K_MOUSE1, K_MOUSE2, K_MOUSE3, K_MOUSE4, K_MOUSE5};
	static unsigned held;
	of_mouse_state_t mouse;

	of_input_mouse_state(&mouse);
	if (mouse.present)
	{
		mouse_default_bindings();
	}
	for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
	{
		unsigned bit = 1u << i;
		/* A click shorter than a frame still gives a press and a release. */
		if ((mouse.buttons_pressed & bit) && !(held & bit))
		{
			Key_Event(keys[i], true, true);
			held |= bit;
		}
		if ((held & bit) && !(mouse.buttons & bit))
		{
			Key_Event(keys[i], false, true);
			held &= ~bit;
		}
	}
	if (cls.key_dest == key_game && cls.state == ca_active)
	{
		mouse_dx += mouse.dx;
		mouse_dy += mouse.dy;
	}
	else
	{
		mouse_dx = mouse_dy = 0;
	}
}

void
IN_Init(void)
{
	memset(&pad, 0, sizeof(pad));
	prev_buttons = 0;
	pad_suppressed = 0;
	memset(pad_sent, 0, sizeof(pad_sent));
	pad_dest = cls.key_dest;
	freelook = Cvar_Get("freelook", "1", CVAR_ARCHIVE);
	lookstrafe = Cvar_Get("lookstrafe", "0", CVAR_ARCHIVE);
	joy_layout = Cvar_Get("joy_layout", "0", CVAR_ARCHIVE);
	gyro_mode = Cvar_Get("gyro_mode", "0", CVAR_ARCHIVE);
	m_pitch = Cvar_Get("m_pitch", "0.022", CVAR_ARCHIVE);
	sensitivity = Cvar_Get("sensitivity", "3", CVAR_ARCHIVE);
	m_yaw_scale = Cvar_Get("m_yaw", "0.022", CVAR_ARCHIVE);
	m_forward_scale = Cvar_Get("m_forward", "1", CVAR_ARCHIVE);
	m_side_scale = Cvar_Get("m_side", "0.8", CVAR_ARCHIVE);
	mouse_dx = mouse_dy = 0;
	pad_yawspeed = Cvar_Get("joy_yawspeed", "180", CVAR_ARCHIVE);
	pad_pitchspeed = Cvar_Get("joy_pitchspeed", "120", CVAR_ARCHIVE);
	/* Config files have already run before CL_Init calls IN_Init. Seed new
	 * pad keys only once: a saved empty binding is an intentional unbind. */
	cvar_t *binding_version = Cvar_Get("of_pad_bindings", "0", CVAR_ARCHIVE);
	if (binding_version->value < 1)
	{
		for (unsigned i = 0; i < PAD_KEYS; i++)
		{
			if (!keybindings[pad_keys[i].key])
				Key_SetBinding(pad_keys[i].key, pad_keys[i].binding);
			if (pad_keys[i].alt_key && !keybindings[pad_keys[i].alt_key])
				Key_SetBinding(pad_keys[i].alt_key, pad_keys[i].alt_binding);
		}
	}
	else if (binding_version->value < PAD_BINDINGS_VERSION)
	{
		/* Version 1 was the old layout: replace it with the Quake one. */
		for (unsigned i = 0; i < PAD_KEYS; i++)
		{
			Key_SetBinding(pad_keys[i].key, pad_keys[i].binding);
			if (pad_keys[i].alt_key)
				Key_SetBinding(pad_keys[i].alt_key, pad_keys[i].alt_binding);
		}
	}
	Cvar_SetValue("of_pad_bindings", PAD_BINDINGS_VERSION);
}

void
IN_Shutdown(void)
{
	prev_buttons = 0;
	pad_suppressed = 0;
}

void
In_FlushQueue(void)
{
	pad_key_events(0);
	pad_suppressed = pad.buttons & ~OF_BTN_START;
	prev_buttons = pad.buttons & OF_BTN_START;
	pad_dest = cls.key_dest;
}

void
IN_Update(void)
{
	uint32_t buttons;

	of_input_poll();
	of_input_state(0, &pad);
	poll_real_keyboard();
	poll_mouse();
	sys_frame_time = Sys_Milliseconds();

	buttons = pad.buttons;
#if OFQ2_GPU_PROFILE
	/* Reuse this input sample; no additional hardware poll. Release any game
	 * keys already held when the chord is completed, then suppress its keys. */
	uint32_t chord_mask = OF_BTN_SELECT | OF_BTN_L1 | OF_BTN_R1;
	int chord = (buttons & chord_mask) == chord_mask;
	if (chord && !ofq2_profile_chord) OFQ2_GPUProfileToggle();
	ofq2_profile_chord = chord;
	ofq2_profile_suppressed &= buttons;
	if (chord) ofq2_profile_suppressed = chord_mask;
	buttons &= ~ofq2_profile_suppressed;
#endif
	pad_suppressed &= buttons;
	pad_check_destination(buttons);
	edge_key(buttons, buttons ^ prev_buttons, OF_BTN_START, K_ESCAPE);
	pad_check_destination(buttons);
	pad_key_events(buttons);
	/* A menu callback can close the menu during the button events above. */
	pad_check_destination(buttons);
	pad_key_events(buttons);
	prev_buttons = buttons & ~pad_suppressed;
}

static int
axis_dead(int16_t v)
{
	int out = v;

	if (out > -2200 && out < 2200)
	{
		return 0;
	}
	return out;
}

void
IN_Move(usercmd_t *cmd)
{
	if (cls.key_dest != key_game || cls.state != ca_active || cl.attractloop)
		return;
	float dt = cls.rframetime > 0.0f ? cls.rframetime : 0.016f;
	int lx = axis_dead(pad.joy_lx);
	int ly = axis_dead(pad.joy_ly);
	int rx = axis_dead(pad.joy_rx);
	int ry = axis_dead(pad.joy_ry);

	/* Digital input is handled once by Key_Event and CL_BaseMove, including
	 * user bindings and always-run. This path adds only the analog sticks. */
	float speed = cl_run && cl_run->value ? 300.0f : 150.0f;
	cmd->sidemove += (short)(lx * (speed / 32768.0f));
	cmd->forwardmove -= (short)(ly * (speed / 32768.0f));
	float yaw = Q_clamp(pad_yawspeed->value, 0.0f, 720.0f);
	float pitch = Q_clamp(pad_pitchspeed->value, -720.0f, 720.0f);
	cl.viewangles[YAW] += (float)rx * (yaw / 32768.0f) * dt;
	cl.viewangles[PITCH] += (float)ry * (pitch / 32768.0f) * dt;

	float mx = mouse_dx * sensitivity->value, my = mouse_dy * sensitivity->value;
	int strafing = in_strafe.state & 1;
	mouse_dx = mouse_dy = 0;
	if (strafing)
	{
		cmd->sidemove += (short)Q_clamp(m_side_scale->value * mx, -400.0f, 400.0f);
	}
	else
	{
		cl.viewangles[YAW] -= m_yaw_scale->value * mx;
	}
	if (freelook->value && !strafing)
	{
		cl.viewangles[PITCH] += m_pitch->value * my;
	}
	else
	{
		cmd->forwardmove -= (short)Q_clamp(m_forward_scale->value * my, -400.0f, 400.0f);
	}

	if (cl.viewangles[PITCH] > 89.0f)
	{
		cl.viewangles[PITCH] = 89.0f;
	}
	else if (cl.viewangles[PITCH] < -89.0f)
	{
		cl.viewangles[PITCH] = -89.0f;
	}
}

void
IN_GetClipboardText(char *out, size_t n)
{
	if (out && n)
	{
		out[0] = '\0';
	}
}

int
IN_SetClipboardText(const char *s)
{
	(void)s;
	return 0;
}

qboolean
IN_NumpadIsOn(void)
{
	return false;
}

void
StartCalibration(void)
{
}

qboolean
IsCalibrationZero(void)
{
	return true;
}

void
IN_ApplyJoyPreset(void)
{
}

qboolean
IN_MatchJoyPreset(void)
{
	return true;
}

void
Haptic_Feedback(const char *name, int effect_volume, int effect_duration,
		int effect_delay, int effect_attack, int effect_fade,
		int effect_x, int effect_y, int effect_z, float effect_distance)
{
	(void)name;
	(void)effect_volume;
	(void)effect_duration;
	(void)effect_delay;
	(void)effect_attack;
	(void)effect_fade;
	(void)effect_x;
	(void)effect_y;
	(void)effect_z;
	(void)effect_distance;
}

void
Controller_Rumble(const char *name, vec3_t source, qboolean from_player,
		unsigned int duration, unsigned short int volume)
{
	(void)name;
	(void)source;
	(void)from_player;
	(void)duration;
	(void)volume;
}
