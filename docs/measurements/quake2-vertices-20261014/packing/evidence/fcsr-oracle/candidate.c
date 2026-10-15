#include "packet_oracle.h"
#include <math.h>
#include <string.h>
#define OFGL_ZI_TARGET 8192.0f
#define OFGL_ZI_FALLBACK 64.0f
typedef struct {float value;} cvar_t;
static cvar_t debug_var;
static cvar_t *ofgl_bisect_cv=&debug_var;
static int ofgl_dbg_big,ofgl_blend_on,ofgl_batch_alpha;
static const void *ofgl_batch_tex;
static float ofgl_inv_tw,ofgl_inv_th;
static packet_output *output;
static int emit_success;
static void ofgl_setup_tri_state(const void *texture,int alpha)
{(void)texture;output->state_calls++;output->alpha=alpha;output->order=output->order*10+2;}
static void ofgl_report_big_tri(const ofgl_cvert_t *a,const ofgl_cvert_t *b,
const ofgl_cvert_t *c,float tw,float th)
{(void)a;(void)b;(void)c;(void)tw;(void)th;output->report_calls++;output->order=output->order*10+1;}
static int OFQ2_DrawVertTriRGBPacked(const uint32_t words[17])
{output->emit_calls++;memcpy(output->words,words,68);output->order=output->order*10+3;return emit_success;}
static inline int
ofgl_finite(float v)
{
	uint32_t b;

	memcpy(&b, &v, sizeof(b));
	return (b & 0x7F800000u) != 0x7F800000u;
}

static inline float
ofgl_uv_floor(float v)
{
#if defined(__riscv) && defined(__riscv_flen) && __riscv_flen >= 32
	uint32_t bits;
	memcpy(&bits, &v, sizeof(bits));
	uint32_t magnitude = bits & 0x7fffffffu;
	if (magnitude != 0 && magnitude < 0x4b000000u)
	{
		int32_t integral;
		__asm__("fcvt.w.s %0, %1, rdn" : "=r"(integral) : "f"(v));
		return (float)integral;
	}
	return v;
#else
	return floorf(v);
#endif
}

static int
ofgl_emit_ctri(const ofgl_cvert_t *v0, const ofgl_cvert_t *v1,
	const ofgl_cvert_t *v2, float tw, float th)
{
	const ofgl_cvert_t *v[3];
	float iw[3], rebased_s[3], rebased_t[3];
	/* The submit owner accepts the final wire layout directly: XY, S, T,
	 * ZI, packed RGB565, then independent depth. */
	uint32_t words[17];
	float base_s, base_t, mag = 0.0f, zscale;
	int k;
	int alpha = ofgl_blend_on ? (v0->a + v1->a + v2->a + 1) / 3 : 255;

	/* Particle batches carry a different alpha for each triangle. A fully
	 * faded particle must not become an opaque, depth-writing triangle. */
	if (alpha == 0)
	{
		return 0;
	}

	v[0] = v0; v[1] = v1; v[2] = v2;

	for (k = 0; k < 3; k++)
	{
		iw[k] = v[k]->iw;
	}

	/* Texcoord rebase. The sampler wraps modulo the (power-of-two) texture
	 * size, so subtracting a whole multiple of it leaves every sampled texel
	 * identical -- while removing the arbitrary, potentially huge texinfo
	 * offset a Quake2 surface carries. That keeps the derived s*zi / t*zi
	 * planes inside the hardware's 33-bit difference saturation, and lets the
	 * per-triangle scale below spend its range on precision instead of
	 * absorbing an offset nobody can see. */
	base_s = v0->s;
	base_t = v0->t;
	for (k = 1; k < 3; k++)
	{
		if (v[k]->s < base_s) base_s = v[k]->s;
		if (v[k]->t < base_t) base_t = v[k]->t;
	}
	base_s = ofgl_uv_floor(base_s * ofgl_inv_tw) * tw;
	base_t = ofgl_uv_floor(base_t * ofgl_inv_th) * th;

	for (k = 0; k < 3; k++)
	{
		float a;

		/* Bound the three derived attribute planes: szi = (s-base)*iw,
		 * tzi = (t-base)*iw, zi = iw. */
		a = fabsf(iw[k]);
		if (a > mag) mag = a;
		rebased_s[k] = v[k]->s - base_s;
		a = fabsf(rebased_s[k] * iw[k]);
		if (a > mag) mag = a;
		rebased_t[k] = v[k]->t - base_t;
		a = fabsf(rebased_t[k] * iw[k]);
		if (a > mag) mag = a;
	}

	if (!ofgl_finite(mag) || !ofgl_finite(base_s) || !ofgl_finite(base_t))
	{
		return 0;
	}

	/* zi = iw*zscale and szi/tzi = (s-base)*iw*zscale are all <= mag*zscale =
	 * OFGL_ZI_TARGET by construction, so the emitted Q16.16 tops out at 2^29 --
	 * inside the derive's 33-bit difference saturation. The upper clamp only
	 * exists so a pathological near-zero magnitude can't overflow the float
	 * 65536*zscale product on the way there. */
	if (ofgl_bisect_cv && ofgl_bisect_cv->value && ofgl_dbg_big < 20)
	{
		ofgl_report_big_tri(v0, v1, v2, tw, th);
	}

	zscale = (mag > 0.0f) ? (OFGL_ZI_TARGET / mag) : OFGL_ZI_FALLBACK;
	if (zscale < 1.0f)
	{
		zscale = 1.0f;		/* never shrink below 1:1 */
	}
	else if (zscale > 1.0e12f)
	{
		zscale = 1.0e12f;
	}

	for (k = 0; k < 3; k++)
	{
		int32_t z;

		words[k] = ((uint32_t)(uint16_t)v[k]->py << 16) | (uint16_t)v[k]->px;
		words[3 + k] = (uint32_t)(int32_t)lrintf(rebased_s[k] * 65536.0f);
		words[6 + k] = (uint32_t)(int32_t)lrintf(rebased_t[k] * 65536.0f);

		z = (int32_t)lrintf(iw[k] * (65536.0f * zscale));
		words[9 + k] = (uint32_t)((z < 1) ? 1 : z);

		/* Depth is decoupled from zi (0x4E words 14-16): a fixed 1/z * 2^30
		 * that the GPU float-compresses, so the per-triangle zi scale above
		 * can't perturb z ordering between triangles. */
		words[14 + k] = (uint32_t)v[k]->depth;
	}
	words[12] = ((uint32_t)v1->rgb << 16) | v0->rgb;
	words[13] = v2->rgb;

	if (alpha != ofgl_batch_alpha)
	{
		ofgl_setup_tri_state(ofgl_batch_tex, alpha);
		ofgl_batch_alpha = alpha;
	}
	return OFQ2_DrawVertTriRGBPacked(words);
}

void __attribute__((noinline,noclone)) packet_candidate(const packet_input *in,packet_output *out)
{output=out;ofgl_blend_on=in->blend;ofgl_batch_alpha=in->batch_alpha;
out->alpha=in->batch_alpha;debug_var.value=in->report;ofgl_dbg_big=0;
emit_success=in->emit_success;ofgl_inv_tw=1.0f/in->tw;ofgl_inv_th=1.0f/in->th;
out->result=ofgl_emit_ctri(&in->v[0],&in->v[1],&in->v[2],in->tw,in->th);}
