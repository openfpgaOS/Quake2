/* The compact list of the world's surfaces must be drawn as the texture chains
 * were: images by number, each chain from its last surface to the first, water
 * after the rest (with the rest on the classic path). From near to far it is
 * the exact reverse, after the solid entities and under the strict test. */
#include "../../src/quake2/src/client/refresh/gl1/gl1_surf.c"
#include <assert.h>
#include <stdlib.h>

enum {SURFACES = 3000, FRAMES = 4000};
image_t gltextures[MAX_GLTEXTURES];
int numgltextures = MAX_GLTEXTURES, r_framecount = 1, c_visible_textures, c_brush_polys;
glconfig_t gl_config;
glstate_t gl_state;
refdef_t r_newrefdef;
model_t *r_worldmodel;
static cvar_t showtris;
cvar_t *gl_showtris = &showtris;
static model_t world;
static msurface_t surfaces[SURFACES];
static mtexinfo_t info;
static glpoly_t *poly;
static unsigned rng = 983171;
static unsigned Random(void) { rng = rng * 1664525u + 1013904223u; return rng >> 4; }

typedef struct {int surf, image, page;} drawn_t;
static drawn_t drawn[SURFACES], expected[SURFACES];
static unsigned char inside[SURFACES];	/* the tag the walk gives to a surface */
static int drawns, strict, strict_ok, solid_first, solids, apart, pending = -1;
static qboolean cached = true;

qboolean R_SolidEntitiesFirst(void) { return solid_first; }
void R_DrawSolidEntities(void) { assert(!drawns && !strict); solids++; }
int OFGL_StrictDepth(qboolean on) { if (strict_ok) strict = on; return strict_ok; }
int OFGL_WorldPagesApart(void) { return apart; }
int OFGL_WorldPolysEnabled(void) { return cached; }
void R_ApplyGLBuffer(void) { }
void R_EnableMultitexture(qboolean on) { assert(!on); }
static void Colour(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { assert(r == 1 && g == 1 && b == 1 && a == 1); }
PFNGLCOLOR4FPROC glad_glColor4f = Colour;
static void Draw(int surf, int image, int page)
{
    assert(drawns < SURFACES);
    drawn[drawns++] = (drawn_t){surf, image, page};
}
void R_BufferWorld(int texnum, int page, ofgl_world_poly_t *w)
{
    /* 16 bytes for each surface, the tag in the low bits */
    uintptr_t at = (uintptr_t)w - 16;
    assert((at & 15) == inside[at >> 4]);
    Draw((int)(at >> 4), texnum, page);
}
/* The others announce themselves by the buffer's state: the flags of the
 * water and classic path or the lightmap page carry the number. */
void R_UpdateGLBuffer(buffered_draw_t type, int texnum, int page, int flags, float alpha)
{
    assert(pending < 0 && alpha == 1);
    pending = type == buf_mtex ? page : flags >> 12;
    Draw(pending, texnum, page);
}
static void Done(void) { assert(pending >= 0); pending = -1; }
/* Never reached here: a surface whose lightmap changes on the classic path. */
glbuffer_t gl_buf;
static cvar_t dynamic;
cvar_t *gl1_dynamic = &dynamic;
void R_BuildLightMap(msurface_t *s, byte *dest, int stride) { (void)s; (void)dest; (void)stride; abort(); }
void R_SetCacheState(msurface_t *s) { (void)s; abort(); }
qboolean R_Bind(int texnum) { (void)texnum; abort(); }
PFNGLTEXSUBIMAGE2DPROC glad_glTexSubImage2D;
qboolean R_BufferWorldPoly(glpoly_t *p) { assert(p == poly); Done(); return true; }
void R_EmitWaterPolys(msurface_t *s) { assert(s - surfaces == pending && (s->flags & SURF_DRAWTURB)); Done(); }
void R_SetBufferIndices(GLenum type, GLuint n) { assert(type == GL_TRIANGLE_FAN && !n); Done(); }

int main(void)
{
    static int order[SURFACES], image_of[SURFACES], count[MAX_GLTEXTURES], chain[MAX_GLTEXTURES][64];
    int reversed = 0, classic = 0, total = 0;

    poly = calloc(1, sizeof(*poly));
    r_worldmodel = &world;
    world.surfaces = surfaces;
    world.numsurfaces = SURFACES;
    world.of_draws = calloc(SURFACES, sizeof(of_draw_t));
    assert(poly && world.of_draws);
    for (int i = 0; i < SURFACES; i++) order[i] = i;
    for (int frame = 0; frame < FRAMES; frame++)
    {
        int visible = frame % 7 ? (int)(Random() % 200) : (int)(Random() % SURFACES), n = 0, touched = 0;
        int images = frame % 3 ? 1 + (int)(Random() % 40) : MAX_GLTEXTURES;
        static int used[SURFACES];

        gl_config.multitexture = frame % 5 != 0;
        showtris.value = frame % 11 == 0;
        cached = frame % 13 != 0;
        solid_first = frame % 4 != 0;
        strict_ok = frame % 9 != 0;
        apart = frame & 1;
        drawns = solids = strict = 0;
        memset(count, 0, sizeof(count));
        for (int i = 0; i < images; i++)
        {
            gltextures[i].registration_sequence = Random() % 5 != 0;
            gltextures[i].texnum = 5000 + i;
        }
        R_WorldDrawBegin();
        for (int k = 0; k < visible; k++)
        {
            /* every surface at most once */
            int j = k + (int)(Random() % (unsigned)(SURFACES - k)), id = order[j], image = (int)(Random() % (unsigned)images);
            msurface_t *s = &surfaces[id];
            order[j] = order[k]; order[k] = id;
            if (count[image] == 64) continue;
            s->flags = id << 12 | (Random() % 6 ? 0 : SURF_DRAWTURB);
            s->texinfo = &info; s->polys = poly; s->styles[0] = 255; s->dlightframe = -1;
            s->lightmaptexturenum = gl_config.multitexture ? id : 1 + id % (MAX_LIGHTMAPS - 1);
            s->of_world = (s->flags & SURF_DRAWTURB) || Random() % 4 == 0 ? NULL : (void *)(uintptr_t)(16 + 16 * id);
            inside[id] = Random() & 15;
            image_of[id] = image;
            if (!count[image]) used[touched++] = image;
            chain[image][count[image]++] = id;
            R_WorldDrawAdd(image, s, inside[id]);
        }
        /* the original loops over the chains (a chain is built at its head) */
        for (int pass = 0; pass < (gl_config.multitexture ? 2 : 1); pass++)
        for (int i = 0; i < images; i++)
        {
            if (!gltextures[i].registration_sequence) continue;
            for (int k = count[i] - 1; k >= 0; k--)
                if (!gl_config.multitexture || !!(surfaces[chain[i][k]].flags & SURF_DRAWTURB) == pass)
                    expected[n++] = (drawn_t){chain[i][k], 5000 + i, 0};
        }
        qboolean near_to_far = gl_config.multitexture && !showtris.value && solid_first && strict_ok;
        R_DrawTextureChains();
        assert(drawns == n && solids == near_to_far && !strict && pending < 0);
        for (int k = 0; k < n; k++)
        {
            const drawn_t *e = &expected[near_to_far ? n - 1 - k : k], *d = &drawn[k];
            const msurface_t *s = &surfaces[e->surf];
            assert(d->surf == e->surf && d->image == e->image);
            if (gl_config.multitexture && cached && s->of_world)
            {
                /* One page serves a whole image unless the GPU lights it. */
                if (apart) assert(d->page == s->lightmaptexturenum);
                else assert(image_of[d->page] == image_of[d->surf]);
            }
        }
        reversed += near_to_far; classic += !gl_config.multitexture; total += n;
    }
    assert(reversed > 1000 && classic > 500);
    printf("PASS: %d pictures, %d surfaces in the order of the texture chains, %d pictures in the exact reverse\n", FRAMES, total, reversed);
    return 0;
}
