/* RMS analysis must keep its result without per-sample double arithmetic. */
#include "../../src/quake2/src/client/sound/sound.c"
#include <assert.h>

short LittleShort(short value) { return value; }

static void check_volume(const byte *data, int count, int width)
{
	double expected = 0, actual;
	for (int i = 0; i < count; i++)
	{
		/* Match the original engine's interpretation of 8-bit sound. */
		int sample = width == 2 ? ((const short *)data)[i] : (short)(data[i] << 8);
		expected += sample * sample;
	}
	if (count) expected = sqrtf(expected / count);
	S_GetVolume(data, count, width, &actual);
	assert(actual == expected);
}

int main(void)
{
	short pcm16[65536];
	byte pcm8[256];
	for (int i = 0; i < 65536; i++) pcm16[i] = i - 32768;
	for (int i = 0; i < 256; i++) pcm8[i] = i;
	check_volume((const byte *)pcm16, 65536, 2);
	check_volume(pcm8, 256, 1);
	check_volume((const byte *)pcm16, 1, 2);
	check_volume(pcm8, 0, 1);
	/* Repeated full-scale samples overflow a 32-bit energy accumulator. */
	for (int i = 0; i < 65536; i++) pcm16[i] = -32768;
	check_volume((const byte *)pcm16, 65536, 2);
	memset(pcm16, 0, sizeof(pcm16));
	check_volume((const byte *)pcm16, 65536, 2);
	puts("PASS: sound RMS results and accumulator range");
	return 0;
}
