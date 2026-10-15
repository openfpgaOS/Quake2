/* A local 10 Hz server must not sleep on the client's render thread. */
#include <assert.h>
#include "../../src/quake2/openfpga/network_of.c"

cvar_t *dedicated;
static int sleep_calls;
static int last_sleep_ns;

void
Sys_Nanosleep(int nanosec)
{
	sleep_calls++;
	last_sleep_ns = nanosec;
}

int
main(void)
{
	cvar_t mode = {0};
	/* Initialization and ordinary local gameplay never wait for a tick. */
	NET_Sleep(100);
	assert(sleep_calls == 0);
	dedicated = &mode;
	for (int msec = -1; msec <= 100; msec++)
	{
		NET_Sleep(msec);
	}
	assert(sleep_calls == 0);

	/* Dedicated-server throttling retains its existing millisecond scale. */
	mode.value = 1;
	NET_Sleep(-1);
	NET_Sleep(0);
	assert(sleep_calls == 0);
	NET_Sleep(1);
	assert(sleep_calls == 1 && last_sleep_ns == 1000000);
	NET_Sleep(37);
	assert(sleep_calls == 2 && last_sleep_ns == 37000000);
	NET_Sleep(100);
	assert(sleep_calls == 3 && last_sleep_ns == 100000000);

	/* Turning dedicated mode off must take effect without cached state. */
	mode.value = 0;
	NET_Sleep(100);
	assert(sleep_calls == 3);
	puts("PASS: local server never stalls rendering; dedicated pacing retained");
	return 0;
}
