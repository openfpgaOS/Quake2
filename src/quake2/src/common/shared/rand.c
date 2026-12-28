/*
 * KISS PRNG (c) 2011 Shinobu
 *
 * This file was optained from zuttobenkyou.wordpress.com
 * and modified by the Yamagi Quake II developers.
 *
 * LICENSE: Public domain
 *
 * =======================================================================
 *
 * KISS PRNG, as devised by Dr. George Marsaglia
 *
 * =======================================================================
 */

#include <stdint.h>
#include <stddef.h>

#ifdef YQ2_OPENFPGA
/* The upstream 2M-entry (16 MB!) lag table eats a third of the app's
 * SDRAM window. 128K entries (1 MB) still gives an astronomically long
 * MWC period — far beyond anything gameplay can consume — and seeds
 * 16x faster at boot. */
#define QSIZE 0x20000
#else
#define QSIZE 0x200000
#endif
#define CNG (cng = 6906969069ULL * cng + 13579)
/* xs was static-zero-initialized and was never assigned a nonzero seed.
 * Its xorshift recurrence therefore returned zero on every call, including
 * every reseed. Omit that dead component while preserving the complete MWC
 * and CNG state (and thus the exact sequence across future randk_seed calls). */
#define KISS (B64MWC() + CNG)

static uint64_t QARY[QSIZE] __attribute__((aligned(64)));
static int j;
static uint64_t carry;
static uint64_t cng;

#ifndef YQ2_OPENFPGA
static uint64_t
B64MWC(void)
{
	uint64_t t, x;

	j = (j + 1) & (QSIZE - 1);
	x = QARY[j];
	t = (x << 28) + carry;
	carry = (x >> 36) - (t < x);
	return QARY[j] = t - x;
}
#endif

/* Preserve the original RV32 two's-complement result for INT32_MIN
 * without invoking signed-negation overflow. The bit copy also avoids an
 * implementation-defined out-of-range unsigned-to-signed conversion. */
static inline int
randk_abs(uint32_t value)
{
	uint32_t magnitude = (value >> 31) ? 0u - value : value;
	int32_t result;
	__builtin_memcpy(&result, &magnitude, sizeof result);
	return result;
}

#ifdef YQ2_OPENFPGA
/* The table is far larger than the data cache. Make the numbers of one cache
 * line of it in one go and hand them out from here; the sequence and, for
 * randk_seed(), the state are those of one number at a time. */
#define BATCH 8
static int32_t batch[BATCH];
static unsigned batch_used = BATCH;	/* handed out, counted from batch[0] */
static uint64_t batch_carry, batch_cng;	/* the state before batch[batch_first] */
static unsigned batch_first;

/* CNG eight times. */
#define CNG_A1 6906969069ULL
#define CNG_A2 (CNG_A1 * CNG_A1)
#define CNG_A4 (CNG_A2 * CNG_A2)
#define CNG_C8 (13579ULL * (CNG_A1 + 1) * (CNG_A2 + 1) * (CNG_A4 + 1))

/* B64MWC() + CNG in 32-bit steps. The carry is below 2^28: x >> 36 is, and
 * the borrow is only taken when x has more than 36 bits. So it just fills the
 * low bits of x << 28. */
static void __attribute__((noinline))
randk_fill(void)
{
	unsigned i = (unsigned)(j + 1) & (BATCH - 1);
	size_t line = (size_t)(j + 1) & (QSIZE - 1) & ~(size_t)(BATCH - 1);
	uint64_t *q = &QARY[line];
	uint32_t c = (uint32_t)carry, g = (uint32_t)cng;

	batch_first = batch_used = i;
	batch_carry = carry;
	batch_cng = cng;
	j = (int)(line + BATCH - 1);
	if (i == 0)
	{
		cng = CNG_A4 * CNG_A4 * cng + CNG_C8;
	}
	else
	{
		for (unsigned k = i; k < BATCH; k++)
			(void)CNG;
	}
	for (; i < BATCH; i++)
	{
		uint32_t xl = (uint32_t)q[i], xh = (uint32_t)(q[i] >> 32);
		uint32_t tl = (xl << 28) | c;			/* t = (x << 28) + c */
		uint32_t th = (xh << 28) | (xl >> 4);
		uint32_t borrow = tl < xl, rh = th - xh;	/* t - x */

		c = (xh >> 4) - ((th < xh) | (rh < borrow));
		tl -= xl;
		q[i] = (uint64_t)(rh - borrow) << 32 | tl;
		g = (uint32_t)CNG_A1 * g + 13579u;
		batch[i] = randk_abs(tl + g);
	}
	carry = c;
}

/* Take back the numbers that were made but not handed out. x * 2^28 + carry - x
 * is what the table holds now, and -(1 + 2^28 + 2^56) is the inverse of
 * 2^28 - 1. */
static void
randk_rewind(void)
{
	uint64_t *q = &QARY[j & ~(BATCH - 1)];
	uint64_t c = batch_carry;

	if (batch_used >= BATCH)
	{
		return;
	}
	carry = batch_carry;
	cng = batch_cng;
	for (unsigned i = batch_first; i < BATCH; i++)
	{
		uint64_t x = (c - q[i]) * (1ULL + (1ULL << 28) + (1ULL << 56));
		uint64_t t = (x << 28) + c;

		c = (x >> 36) - (t < x);
		if (i < batch_used)
		{
			carry = c;
			(void)CNG;
		}
		else
		{
			q[i] = x;
		}
	}
	j = (int)((size_t)(q - QARY) + batch_used + QSIZE - 1) & (QSIZE - 1);
	batch_used = BATCH;
}
#endif

/*
 * Generate a pseudorandom
 * integer >0.
 */
/* Preserve the existing call boundary: inlining the smaller generator under
 * fast-math can unroll particle loops and change their float reassociation. */
int __attribute__((noinline))
randk(void)
{
#ifdef YQ2_OPENFPGA
	if (batch_used >= BATCH)
	{
		randk_fill();
	}
	return batch[batch_used++];
#else
	return randk_abs((uint32_t)KISS);
#endif
}

/*
 * Generate a pseudorandom
 * signed float between
 * 0 and 1.
 */
float
frandk(void)
{
	return (randk()&32767)* (1.0/32767);
}

/* Generate a pseudorandom
 * float between -1 and 1.
 */
float
crandk(void)
{
	return (randk()&32767)* (2.0/32767) - 1;
}

/*
 * Seeds the PRNG
 */
void
randk_seed(void)
{
	uint64_t i;

#ifdef YQ2_OPENFPGA
	randk_rewind();
#endif
	/* Seed QARY[] with CNG (the original XS component was always zero): */
	for (i = 0; i < QSIZE; i++)
	{
		QARY[i] = CNG;
	}

	/* Run through several rounds
	   to warm up the state */
	for (i = 0; i < 256; i++)
	{
		randk();
	}
}

