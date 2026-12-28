/* Particles through the GPU's geometry worker (wide vertices) against the same
 * particles projected by the CPU: nothing lost, the corners within 1/16 pixel
 * (2/16 closer than 24 units), the same colour, alpha and texture, the depth
 * within the worker's rounding. Without texture coordinates in the packets
 * (OFQ2_CAP_BARE) the worker gets the same triangles word for word, and so it
 * does from the list of OFGL_TestedParticles, which leaves out only what is
 * not in the view. */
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
    unsigned whole = 0, cut = 0, unseen = 0, near = 0, faded = 0, bare = 0, between = 0, from_list = 0, left_out = 0, beside = 0;
    int largest = 0;
    double rounding = 0; long rounded = 0;

    assert(RI_InitContext(NULL));
    static uint8_t pixels[16 * 32 * 4];
    ofgl_BindTexture(GL_TEXTURE_2D, 9);
    ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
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
                up, right, eye, forward, palette, gamma, 0));
            assert(draws <= 8 && !wide_triangles);
            references[i] = draws;
            for (int k = 0; k < draws; k++) { reference[i][k] = recorded_cpu_triangle(k); reference_alpha[i][k] = alpha_seen[k]; }

            gpu_geometry = gpu_wide = 1;
            if (iteration % 50 == 0) {
                /* no alpha per draw without the fragment state: the CPU's work */
                gpu_fragment = ofgl_fragment_blend = 0; reset_geometry_recording();
                assert(OFGL_DrawParticleBillboards(p[i].origin, &p[i].colour, &p[i].alpha, sizeof(*p), 1,
                    up, right, eye, forward, palette, gamma, 0));
                assert(draws == references[i] && !wide_triangles);
                for (int k = 0; k < draws; k++) check_cpu_triangle(k, &reference[i][k]);
                gpu_fragment = ofgl_fragment_blend = 1;
            }
            reset_geometry_recording();
            assert(OFGL_DrawParticleBillboards(p[i].origin, &p[i].colour, &p[i].alpha, sizeof(*p), 1,
                up, right, eye, forward, palette, gamma, 0));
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
            up, right, eye, forward, palette, gamma, 0));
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

        /* the texture coordinates from a list: the same triangles, a close
         * particle of the CPU in between or not, in either texture size */
        static uint32_t want[64][3][6]; static unsigned want_alpha[64]; static cpu_triangle_t want_cpu[64];
        static unsigned want_cpu_alpha[64];
        for (int size = 0; size < (iteration % 40 ? 1 : 2); size++) {
            if (size) ofgl_BindTexture(GL_TEXTURE_2D, 9);
            int triangles = wide_triangles, cpu = draws;
            for (int again = size ? 0 : 1; again < 2; again++) {
                if (again) {
                    triangles = wide_triangles; cpu = draws;
                    assert(cpu <= 64);
                    memcpy(want, wide_triangle, sizeof(want)); memcpy(want_alpha, wide_alpha, sizeof(want_alpha));
                    for (int d = 0; d < cpu; d++) { want_cpu[d] = recorded_cpu_triangle(d); want_cpu_alpha[d] = alpha_seen[d]; }
                }
                gpu_lists = gpu_bare = again; reset_geometry_recording(); slots_filled = 0;
                assert(OFGL_DrawParticleBillboards(p[0].origin, &p[0].colour, &p[0].alpha, sizeof(*p), N,
                    up, right, eye, forward, palette, gamma, 0));
            }
            assert(wide_triangles == triangles && draws == cpu);
            assert(!memcmp(want, wide_triangle, triangles * sizeof(want[0])));
            assert(!memcmp(want_alpha, wide_alpha, triangles * sizeof(want_alpha[0])));
            for (int d = 0; d < cpu; d++) {
                check_cpu_triangle(d, &want_cpu[d]);
                assert(alpha_seen[d] == (int)want_cpu_alpha[d]);
            }
            bare += triangles; between += cpu && triangles;
            gpu_lists = gpu_bare = 0;
        }

        /* from the list of those in the view, made both ways */
        for (int exact = 0; exact < 2; exact++) {
            const float to_right[3] = {-left[0], -left[1], -left[2]};
            OFGL_TestedBegin(eye, to_right, top, forward, 1.0e6f, NULL, 0, 0);
            const int listed = OFGL_TestedParticles(p[0].origin, sizeof(*p), N, exact);
            assert(listed >= 0 && listed <= N);
            for (int i = 0, n = 0; i < N; i++) {
                if (n < listed && ofgl_shown[n].number == i) n++;
                else assert(unseen_by(p[i].origin, up, right, eye, forward, left, top));
                assert(i < N - 1 || n == listed);
            }
            ofgl_BindTexture(GL_TEXTURE_2D, 0); reset_geometry_recording();
            if (listed) assert(OFGL_DrawParticleBillboards(p[0].origin, &p[0].colour, &p[0].alpha, sizeof(*p), listed,
                up, right, eye, forward, palette, gamma, 1));
            int cpu = 0, k = 0;
            for (int n = 0; n < listed && !skip; n++) {
                const int i = ofgl_shown[n].number;
                if (!singles[i] && ofgl_shown[n].z > 16.25f && ofgl_shown[n].z < 4095.0f) {
                    /* The list has some that are just outside of the view. */
                    if (p[i].alpha * 255 >= 1) { k++; beside++; }
                    continue;
                }
                if (singles[i] != 1) { cpu += references[i]; continue; }
                assert(k < wide_triangles && wide_alpha[k] == single_alpha[i]);
                for (int c = 0; c < 3; c++)
                    assert(!memcmp(wide_triangle[k][c] + 1, single[i][c] + 1, 5 * sizeof(uint32_t)));
                k++;
            }
            assert(skip || (k == wide_triangles && cpu == draws));

            /* and all of them projected by the CPU */
            gpu_geometry = gpu_wide = 0; reset_geometry_recording();
            if (listed) assert(OFGL_DrawParticleBillboards(p[0].origin, &p[0].colour, &p[0].alpha, sizeof(*p), listed,
                up, right, eye, forward, palette, gamma, 1));
            cpu = 0;
            for (int n = 0; n < listed; n++) {
                const int i = ofgl_shown[n].number;
                for (int j = 0; j < references[i]; j++, cpu++) {
                    assert(cpu < draws && alpha_seen[cpu] == (int)reference_alpha[i][j]);
                    check_cpu_triangle(cpu, &reference[i][j]);
                }
            }
            assert(cpu == draws);
            gpu_geometry = gpu_wide = 1;
            from_list += k; left_out += N - listed;
        }
    }
    assert(bare > 50000 && between > 1000 && from_list > 100000 && left_out > 10000 && beside < from_list / 10);
    assert(whole > 20000 && cut > 2000 && unseen > 2000 && near > 100 && faded > 1000);
    assert(fabs(rounding / rounded) < 0.02);
    printf("PASS: %u particles of the worker as projected by the CPU (largest step %d/16 pixel), %u across a side, "
        "%u unseen ones left out by both, %u close ones on the CPU; %u without texture coordinates in the packets; "
        "%u from the list, %u of them beside the view\n",
        whole, largest, cut, unseen, near, bare, from_list, beside);
    RI_ShutdownContext();
    return 0;
}
