/* Particles through the GPU's geometry worker (wide vertices) against the same
 * particles projected by the CPU: nothing lost, the corners within 1/16 pixel
 * (2/16 closer than 24 units), the same colour, alpha and texture, the depth
 * within the worker's rounding. */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main

static uint32_t random_state = 90217u;
static uint32_t random_value(void)
{
    random_state ^= random_state << 13; random_state ^= random_state >> 17;
    random_state ^= random_state << 5; return random_state;
}
static float uniform(float lo, float hi) { return lo + (hi - lo) * (float)(random_value() >> 8) / 16777216.0f; }

/* The worker's integer equations for 0x5D: world position in 1/256 units. */
static void wide_vertex(const uint32_t w[6], int *px, int *py, uint32_t *depth, int32_t *cw)
{
    int32_t camera[3];
    for (int row = 0; row < 3; row++) {
        int64_t sum = 0;
        for (int j = 0; j < 3; j++) sum += (int64_t)object_state.matrix[row][j] * (int32_t)w[1 + j];
        camera[row] = (int32_t)((uint32_t)(sum >> 22) + (uint32_t)object_state.matrix[row][3]);
    }
    *cw = camera[2];
    *depth = (uint32_t)((UINT64_C(1) << 38) / (uint32_t)(camera[2] < 1024 ? 1024 : camera[2]));
    int64_t rx = ((int64_t)camera[0] * *depth) >> 22, ry = ((int64_t)camera[1] * *depth) >> 22;
    *px = object_state.xcenter * 16 + (int)((object_state.xscale * rx) >> 12);
    *py = object_state.ycenter - (int)((object_state.yscale * ry) >> 16);
}

/* The three corners lie beyond one side of the view (or its near plane): the
 * only reason to leave a particle out. */
static int unseen_by(const float p[3], const float up[3], const float right[3], const float eye[3],
    const float forward[3], const float left[3], const float top[3])
{
    int beyond = 31;
    float distance = 0;
    for (int k = 0; k < 3; k++) distance += (p[k] - eye[k]) * forward[k];
    float scale = distance < 20 ? 1 : 1 + distance * 0.004f;
    for (int i = 0; i < 3; i++) {
        float x = 0, y = 0, z = 0;
        for (int k = 0; k < 3; k++) {
            float at = p[k] + (i == 1 ? up[k] * scale : i == 2 ? right[k] * scale : 0) - eye[k];
            x -= at * left[k]; y += at * top[k]; z += at * forward[k];
        }
        beyond &= (x > z) | (x < -z) << 1 | (y > 0.75f * z) << 2 | (y < -0.75f * z) << 3 | (z < 4) << 4;
    }
    return beyond != 0;
}

int main(void)
{
    enum { N = 25 };
    typedef struct { unsigned pad; float origin[3]; int colour; float alpha; } record_t;
    unsigned whole = 0, cut = 0, unseen = 0, near = 0, faded = 0;
    int largest = 0;
    double rounding = 0; long rounded = 0;

    assert(RI_InitContext(NULL));
    uint32_t palette[256]; uint8_t gamma[256];
    for (unsigned i = 0; i < 256; ++i) { palette[i] = random_value(); gamma[i] = (i * 199u) & 255u; }
    for (unsigned iteration = 0; iteration < 8000; ++iteration) {
        record_t p[N];
        float pitch = uniform(-1.5f, 1.5f), yaw = uniform(-3.2f, 3.2f);
        float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
        float eye[3] = {uniform(-2000, 2000), uniform(-2000, 2000), uniform(-500, 500)};
        /* camera axes in the world; the view looks along forward */
        float forward[3] = {cp * cy, cp * sy, -sp}, left[3] = {-sy, cy, 0}, top[3] = {sp * cy, sp * sy, cp};
        float up[3], right[3];
        for (int k = 0; k < 3; k++) { up[k] = top[k] * 1.5f; right[k] = -left[k] * 1.5f; }
        for (int i = 0; i < N; i++) {
            /* mostly in the view, many at its sides, some near or behind */
            float z = random_value() % 8 == 0 ? uniform(-20, 40) : random_value() % 3 == 0 ? uniform(16, 200) : uniform(16, 4200);
            float x = uniform(-1.25f, 1.25f) * z, y = uniform(-1.0f, 1.0f) * z;
            for (int k = 0; k < 3; k++) p[i].origin[k] = eye[k] + forward[k] * z - left[k] * x + top[k] * y;
            p[i].colour = random_value() & 255u;
            p[i].alpha = random_value() % 11 == 0 ? 0.0f : random_value() % 4 == 0 ? 1.0f : uniform(0, 1);
        }
        ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
        ofgl_Frustumf(-4, 4, -3, 3, 4, 4096);
        float mv[16] = {-left[0], top[0], -forward[0], 0, -left[1], top[1], -forward[1], 0,
            -left[2], top[2], -forward[2], 0, 0, 0, 0, 1};
        for (int k = 0; k < 3; k++)
            mv[12 + k] = -(mv[k] * eye[0] + mv[4 + k] * eye[1] + mv[8 + k] * eye[2]);
        ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadMatrixf(mv);
        ofgl_Viewport(0, 0, 320, 240);
        ofgl_active_tmu = ofgl_client_tmu = 0;
        ofgl_Enable(GL_TEXTURE_2D); ofgl_tex2d_on[1] = 0; ofgl_BindTexture(GL_TEXTURE_2D, 0);
        ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        ofgl_Enable(GL_BLEND); ofgl_DepthMask(GL_FALSE); ofgl_Disable(GL_CULL_FACE);
        ofgl_Color4f(1, 1, 1, 1);
        gpu_fragment = 1; ofgl_fragment_blend = 1;

        /* one by one, so that each result belongs to one particle */
        static cpu_triangle_t reference[N][8]; static unsigned reference_alpha[N][8]; int references[N];
        static uint32_t single[N][3][6]; static unsigned single_alpha[N]; int singles[N];
        int in_order = 0;
        for (int i = 0; i < N; i++) {
            gpu_geometry = gpu_wide = 0; reset_geometry_recording();
            assert(OFGL_DrawParticleBillboards(p[i].origin, &p[i].colour, &p[i].alpha, sizeof(*p), 1,
                up, right, eye, forward, palette, gamma));
            assert(draws <= 8 && !wide_triangles);
            references[i] = draws;
            for (int k = 0; k < draws; k++) { reference[i][k] = recorded_cpu_triangle(k); reference_alpha[i][k] = alpha_seen[k]; }

            gpu_geometry = gpu_wide = 1;
            if (iteration % 50 == 0) {
                /* no alpha per draw without the fragment state: the CPU's work */
                gpu_fragment = ofgl_fragment_blend = 0; reset_geometry_recording();
                assert(OFGL_DrawParticleBillboards(p[i].origin, &p[i].colour, &p[i].alpha, sizeof(*p), 1,
                    up, right, eye, forward, palette, gamma));
                assert(draws == references[i] && !wide_triangles);
                for (int k = 0; k < draws; k++) check_cpu_triangle(k, &reference[i][k]);
                gpu_fragment = ofgl_fragment_blend = 1;
            }
            reset_geometry_recording();
            assert(OFGL_DrawParticleBillboards(p[i].origin, &p[i].colour, &p[i].alpha, sizeof(*p), 1,
                up, right, eye, forward, palette, gamma));
            float z = 0;
            for (int k = 0; k < 3; k++) z += (p[i].origin[k] - eye[k]) * forward[k];
            singles[i] = wide_triangles;
            if (z < 16.2f || z > 4095.1f) {
                /* out of the worker's range: still the CPU's work, unchanged */
                assert(!wide_triangles && draws == references[i]);
                for (int k = 0; k < draws; k++) {
                    /* 1/z has a scale of its own on the general path */
                    cpu_triangle_t general = reference[i][k];
                    memcpy(general.zi, triangle_zi[k], sizeof(general.zi));
                    check_cpu_triangle(k, &general);
                    for (int c = 1; c < 3; c++)
                        assert(fabs((double)triangle_zi[k][c] / triangle_zi[k][0] * reference[i][k].zi[0] / reference[i][k].zi[c] - 1) < 1e-4);
                    assert(alpha_seen[k] == reference_alpha[i][k]);
                }
                assert(draws || p[i].alpha * 255 < 1 || unseen_by(p[i].origin, up, right, eye, forward, left, top));
                near += draws != 0;
                continue;
            }
            if (z < 16.3f || z > 4094.9f) { singles[i] = -1; continue; } /* either way */
            assert(!draws && wide_triangles <= 1);
            if (!wide_triangles) {
                assert(!references[i]);	/* nothing is lost */
                assert(p[i].alpha * 255 < 1 || unseen_by(p[i].origin, up, right, eye, forward, left, top));
                if (p[i].alpha == 0) faded++; else unseen++;
                continue;
            }
            in_order++;
            memcpy(single[i], wide_triangle[0], sizeof(single[i])); single_alpha[i] = wide_alpha[0];
            assert(p[i].alpha > 0);
            for (int k = 0; k < 3; k++) {
                /* rounded, not cut off: the origin, and the corners from there */
                double scale = z < 20 ? 1 : 1 + 0.004 * z, half = 0.5 + 0.02 + 256 * 1e-3;
                assert(fabs((int32_t)wide_triangle[0][0][1 + k] - p[i].origin[k] * 256.0) <= 0.5);
                double u = (int32_t)(wide_triangle[0][1][1 + k] - wide_triangle[0][0][1 + k]) - up[k] * scale * 256;
                double r = (int32_t)(wide_triangle[0][2][1 + k] - wide_triangle[0][0][1 + k]) - right[k] * scale * 256;
                assert(fabs(u) <= half && fabs(r) <= half);
                rounding += (up[k] > 0 ? u : -u) + (right[k] > 0 ? r : -r); rounded += 2;
            }
            /* the CPU clips a triangle that crosses a side of the view into
             * several; one with its three corners can be compared */
            int x[3], y[3], inside = 1; uint32_t depth[3]; int32_t cw;
            for (int k = 0; k < 3; k++) {
                wide_vertex(wide_triangle[0][k], &x[k], &y[k], &depth[k], &cw);
                assert(cw >= 15 * 256);
                inside &= x[k] > 16 && x[k] < 318 * 16 && y[k] > 16 && y[k] < 238 * 16;
            }
            if (!inside) { cut++; continue; }
            const cpu_triangle_t *r = &reference[i][0];
            assert(references[i] == 1 && wide_alpha[0] == reference_alpha[i][0]);
            for (int k = 0; k < 3; k++) {
                int ex = abs(x[k] - r->x[k]), ey = abs(y[k] - r->y[k]);
                if (ex > largest) largest = ex;
                if (ey > largest) largest = ey;
                /* close to the eye 1/256 unit is more than half of 1/16 pixel */
                assert(ex <= (cw < 24 * 256 ? 2 : 1) && ey <= (cw < 24 * 256 ? 2 : 1));
                assert(wide_triangle[0][k][0] >> 16 == r->rgb[k]);
                assert((int32_t)wide_triangle[0][k][4] == r->s[k] && (int32_t)wide_triangle[0][k][5] == r->t[k]);
                /* 1/256 unit in the corner's distance, and the rounding of both */
                double error = fabs((double)depth[k] - (double)r->depth[k]) / r->depth[k];
                assert(error < 3.0 / 256 / 16);
            }
            whole++;
        }
        /* all at once: the same triangles in the same order, 32 slots per packet */
        gpu_geometry = gpu_wide = 1; reset_geometry_recording();
        assert(OFGL_DrawParticleBillboards(p[0].origin, &p[0].colour, &p[0].alpha, sizeof(*p), N,
            up, right, eye, forward, palette, gamma));
        int k = 0, skip = 0;
        for (int i = 0; i < N; i++) skip |= singles[i] < 0;
        for (int i = 0; i < N && !skip; i++) {
            if (singles[i] != 1) continue;
            assert(k < wide_triangles && wide_alpha[k] == single_alpha[i]);
            for (int c = 0; c < 3; c++) {
                assert((wide_triangle[k][c][0] >> 16) == (single[i][c][0] >> 16));
                assert(!memcmp(wide_triangle[k][c] + 1, single[i][c] + 1, 5 * sizeof(uint32_t)));
            }
            k++;
        }
        assert(skip || k == wide_triangles);
    }
    assert(whole > 20000 && cut > 2000 && unseen > 2000 && near > 100 && faded > 1000);
    assert(fabs(rounding / rounded) < 0.02);
    printf("PASS: %u particles of the worker as projected by the CPU (largest step %d/16 pixel), %u across a side, "
        "%u unseen ones left out by both, %u close ones on the CPU\n", whole, largest, cut, unseen, near);
    RI_ShutdownContext();
    return 0;
}
