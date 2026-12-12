/* Exhaustive check of src/quake2/openfpga/of_trig_fast.h against the musl
 * 1.2.5 sinf/cosf sources compiled for the host (separate TU, renamed
 * symbols, -ffp-contract=off: IEEE double round-to-nearest, as libgcc's
 * soft-double on the target). For every one of the 2^32 inputs and both
 * operations: whenever the fast path answers, its bits must equal musl's and
 * the flags it reports must be exactly those musl raised. Also reports how
 * often the fast path declines inside its domain (|x| <= 2^16), and fails if
 * it answers outside it. */
#include <fenv.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "of_trig_fast.h"

extern float musl_sinf(float), musl_cosf(float);
static float (*volatile musl_fn[2])(float) = {musl_sinf, musl_cosf};

int main(void)
{
	static const char *name[2] = {"sinf", "cosf"};
	int fail = 0;
	for (unsigned op = 0; op < 2; op++)
	{
		uint64_t answered = 0, declined_domain = 0, mismatch = 0, badflags = 0;
		uint32_t first_bad = 0;
		int have_bad = 0;
#pragma omp parallel for schedule(dynamic, 1) reduction(+:answered,declined_domain,mismatch,badflags)
		for (uint32_t hi = 0; hi < 65536; hi++)
		{
			for (uint32_t lo = 0; lo < 65536; lo++)
			{
				uint32_t bits = hi << 16 | lo, fast, ref;
				uint32_t ax = bits & 0x7fffffffu;
				int domain = ax <= 0x47800000u;
				int claimed = ofq2_trig_fast(bits, op, &fast);
				if (!claimed)
				{
					declined_domain += domain;
					continue;
				}
				if (!domain)
				{
					mismatch++;
					continue;
				}
				answered++;
				float x, y;
				memcpy(&x, &bits, 4);
				feclearexcept(FE_ALL_EXCEPT);
				y = musl_fn[op](x);
				int raised = fetestexcept(FE_ALL_EXCEPT);
				/* RISC-V fflags: NX 1, UF 2, OF 4, DZ 8, NV 16 */
				int flags = (raised & FE_INEXACT ? 1 : 0) |
					(raised & FE_UNDERFLOW ? 2 : 0) |
					(raised & FE_OVERFLOW ? 4 : 0) |
					(raised & FE_DIVBYZERO ? 8 : 0) |
					(raised & FE_INVALID ? 16 : 0);
				memcpy(&ref, &y, 4);
				if (ref != fast || flags != (claimed & 31) || !(claimed & 0x100))
				{
					mismatch += ref != fast;
					badflags += flags != (claimed & 31);
#pragma omp critical
					if (!have_bad) { have_bad = 1; first_bad = bits; }
				}
			}
		}
		uint64_t domain_total = 2ull * (0x47800000u + 1);
		printf("%s: domain %" PRIu64 " answered %" PRIu64 " declined %" PRIu64
		       " (%.3g%%) mismatches %" PRIu64 " flag-mismatches %" PRIu64,
		       name[op], domain_total, answered, declined_domain,
		       100.0 * declined_domain / domain_total, mismatch, badflags);
		if (have_bad)
			printf(" first 0x%08" PRIx32, first_bad);
		printf("\n");
		fail |= mismatch || badflags || answered + declined_domain != domain_total;
	}
	printf(fail ? "FAIL\n" : "PASS: all 2^32 inputs, both operations\n");
	return fail;
}
