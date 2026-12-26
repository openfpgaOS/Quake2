/* Persistent world surfaces for the openfpga mini-GL renderer. */
#ifndef OPENFPGA_OF_WORLD_H
#define OPENFPGA_OF_WORLD_H

#include <stddef.h>
#include <stdint.h>

typedef struct ofgl_world_poly_s ofgl_world_poly_t;

/* Storage belongs to the model hunk and is released with the BSP. Oversized
 * polygons return zero and continue through the ordinary GL array path. */
size_t OFGL_WorldPolyBytes(int numverts);
ofgl_world_poly_t *OFGL_BuildWorldPoly(void *storage, const float *verts, int numverts);
/* Call before freeing a model hunk that holds world polygons. */
void OFGL_WorldStorageRelease(void);
int OFGL_WorldPolysEnabled(void);
void OFGL_DrawWorldPolys(ofgl_world_poly_t *const *polys, int count);

/* Lightmap copy IDs share one CPU page. Strides are in RGBA pixels. */
void OFGL_UpdateLightmapRect(int texnum, int x, int y, int w, int h,
    const uint32_t *src, int source_stride);
void OFGL_UpdateLightmapSamples(int texnum, const uint32_t *rgba_page,
    const uint16_t *indices, int count);

/* Per-pixel lightmaps (GPU lightmap unit + material shader, cvar ofgl_shader).
 * Call once per frame before updating lightmaps. 0: lighting stays per vertex
 * (the backend samples the CPU pages); 1: the GPU samples a copy of every page,
 * so a changed surface must be rebuilt whole (R_BuildLightMap565 into
 * OFGL_LightmapPage, then OFGL_LightmapPageChanged); 2: as 1, and that copy was just switched on, so
 * every page must be rebuilt and sent once. */
int OFGL_LightmapUnitFrame(void);
/* The backend's RGB565 copy of a lightmap page (128 x 128 luxels), or NULL.
 * After writing luxels into it, report the rectangle. */
uint16_t *OFGL_LightmapPage(int texnum);
void OFGL_LightmapPageChanged(int texnum, int x, int y, int w, int h);

/* GPU dynamic lights (cvar ofgl_gpudlights, needs the per-pixel lightmaps of
 * OFGL_LightmapUnitFrame): world lightmaps stay static (rebuilt only for light
 * style changes, without dynamic lights) and each dynamic light is drawn as
 * an additive pass over the world surfaces it marks. Valid after
 * OFGL_LightmapUnitFrame for the rest of the frame. */
int OFGL_GPUDynamicLights(void);
typedef struct
{
	ofgl_world_poly_t *poly;	/* the surface's only polygon */
	const float *normal;	/* its plane */
	float dist;
	int texnum;		/* its texture, for the pass's colour */
} ofgl_dlight_surface_t;
/* One light over its marked, drawn world surfaces (after the opaque world
 * pass, before anything translucent). */
void OFGL_DrawDynamicLight(const float origin[3], const float color[3],
	float intensity, const ofgl_dlight_surface_t *surfaces, int count);
/* Before the world is drawn: this polygon gets a dynamic-light pass this
 * frame, so keep its projected vertices for it. */
void OFGL_WorldPolyLit(ofgl_world_poly_t *poly);

/* gl1_intensity in the material instead of a load-time prescale (cvar
 * ofgl_shader_intensity, read when a texture is uploaded): 1 = the caller
 * should skip the intensity prescale for the texture it uploads next. */
int OFGL_ShaderIntensity(void);

/* Screen blend (v_blend) folded into every 3D draw's material: returns 1 if
 * the backend applies it; the full-screen R_PolyBlend pass is then skipped
 * while OFGL_PolyBlendFolded() is set. NULL ends it; 2D never gets it. */
int OFGL_SetPolyBlend(const float rgba[4]);
int OFGL_PolyBlendFolded(void);

/* The next draw's colour array holds this one RGBA colour on every vertex
 * (powerup shells). Lets the material take it as a constant; consumed by the
 * next draw. */
void OFGL_SetConstantColor(const unsigned char rgba[4]);

/* Mark one actual generic submission as BSP world geometry so raw GPU surfaces
 * and their CPU neighbours use identical original-vertex screen/depth values.
 * Begin3d consumes the hint even if drawing fails. Clear after submission too. */
void OFGL_SetWorldDraw(int enabled);

/* Conservative model-space bounds for the next explicit submission. Copies
 * the values; NULL,NULL disables the hint. Call only after buffer construction
 * (which can flush earlier draws), then disable immediately after drawing. */
void OFGL_SetDrawBounds(const float mins[3], const float maxs[3]);

/* Source indices identify tightly packed XYZW interpolation entries; UV and
 * color arrays keep their seam indices. Only standalone immediate alias draws
 * may borrow this storage. Raw world offload leaves this CPU alias path active. */
int OFGL_AliasPositionsEnabled(void);
void OFGL_DrawAliasElements(const int *source_indices, int index_stride,
    const float *positions, const unsigned short *indices, int count);

/* Strided particle fields are consumed synchronously. Uses the same ordered
 * clipping and emission as the generic arrays, with constant UV/color per
 * billboard. Returns zero when the caller should use its ordinary GL path. */
int OFGL_DrawParticleBillboards(const float *origins, const int *colours,
    const float *alphas, size_t stride, int count, const float up[3],
    const float right[3], const float view_origin[3], const float forward[3],
    const uint32_t palette[256], const uint8_t gamma[256]);


#endif
