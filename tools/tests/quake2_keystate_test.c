/*
 * How long a key was down in a frame (CL_KeyState in cl_input.c): a key that is
 * held gives the full speed in every frame, however long the frame was. Built
 * like the game with -ffast-math, where a / b may become a * (1 / b).
 */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "src/client/cl_input.c"

client_state_t cl;
client_static_t cls;
int sys_frame_time;
int anykeydown;
void IN_Move(usercmd_t *cmd) { (void)cmd; }

static cvar_t up = {.value = 200}, forward = {.value = 200}, side = {.value = 200}, yaw = {.value = 140},
	pitch = {.value = 150}, run, anglespeed = {.value = 1.5f}, centertime;

static uint32_t state = 88172645u;

static uint32_t
rnd(uint32_t n)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;

	return (state >> 3) % n;
}

int
main(void)
{
	long parts = 0;

	cl_upspeed = &up; cl_forwardspeed = &forward; cl_sidespeed = &side; cl_yawspeed = &yaw;
	cl_pitchspeed = &pitch; cl_run = &run; cl_anglespeedkey = &anglespeed; cl_centertime = &centertime;

	for (int n = 0; n < 40000; n++)
	{
		const int length = n < 400 ? n / 2 + 1 : (int)rnd(200) + 1;
		usercmd_t cmd;

		old_sys_frame_time = sys_frame_time = 1000 + (int)rnd(1 << 20);
		run.value = n & 1;

		/* Held since before the frame, and since this frame. */
		in_forward = (kbutton_t){.down = {1}, .downtime = sys_frame_time, .state = 1};
		in_moveright = in_forward;
		in_up = in_forward;
		const int late = (int)rnd(length + 1);
		in_moveright.downtime += late;
		sys_frame_time += length;
		CL_RefreshMove();
		cmd = cl.cmds[cls.netchan.outgoing_sequence & (CMD_BACKUP - 1)];

		const int full = run.value ? 400 : 200;
		assert(frame_msec == (unsigned)length);
		assert(cmd.forwardmove == full && cmd.upmove == full);

		/* A part of the frame: to the next whole number below, as before. */
		const double part = 200.0 * (length - late) / length;
		const int moved = run.value ? cmd.sidemove / 2 : cmd.sidemove;
		assert(moved <= part && moved > part - 1.001);
		parts += late != 0;

		/* Released during the frame: its time was added by KeyUp. */
		in_up = (kbutton_t){.msec = (unsigned)rnd(2 * length)};
		const unsigned was = in_up.msec;
		const float value = CL_KeyState(&in_up);
		assert(value >= 0 && value <= 1 && in_up.msec == 0);
		assert(was >= (unsigned)length ? value == 1 : fabs(value - (double)was / length) < 1e-6);
		in_up = (kbutton_t){.msec = (unsigned)-5};
		assert(CL_KeyState(&in_up) == 0);
	}

	printf("PASS: keys held for 40000 frames of 1 to 200 ms at full speed, %ld for a part\n", parts);

	return 0;
}
