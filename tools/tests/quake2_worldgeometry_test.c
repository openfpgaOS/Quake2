/* GPU raw world triangles and their CPU neighbours must share XY/depth. */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main
#include <fenv.h>

static unsigned random_state = 1327;
static unsigned random_value(void)
{
    random_state ^= random_state << 13; random_state ^= random_state >> 17;
    random_state ^= random_state << 5; return random_state;
}
static void worker_vertex(const float *v, int *px, int *py, uint32_t *depth)
{
    int32_t camera[3];
    for (int row = 0; row < 3; row++) {
        int64_t sum = 0;
        for (int j = 0; j < 3; j++) sum += (int64_t)object_state.matrix[row][j] * (int)(v[j] * 4);
        camera[row] = (int32_t)((uint32_t)(sum >> 16) + (uint32_t)object_state.matrix[row][3]);
    }
    project_geometry(camera[0], camera[1], camera[2], px, py);
    *depth = (UINT64_C(1) << 38) / (uint32_t)camera[2];
}

static void test_shared_edges(void)
{
    float vertices[2][3][7] = {
        {{-8,-8,-64,0,0,0,0}, {8,-8,-64,1,0,0,0}, {0,8,-64,0,1,0,0}},
        {{-8,-8,-64,2,3,0,0}, {8,-8,-64,4,5,0,0}, {0.125f,-24,-64,6,7,0,0}}};
    void *storage[2] = {malloc(OFGL_WorldPolyBytes(3)), malloc(OFGL_WorldPolyBytes(3))};
    ofgl_world_poly_t *polys[2];
    unsigned checked = 0;
    for (unsigned n = 0; n < 50000; n++) {
        setup_world_arrays(vertices[0][0]);
        float angles[3] = {(int)(random_value()%20001)*.001f-10,
            (int)(random_value()%20001)*.001f-10, (int)(random_value()%90001)*.001f-45};
        float trans[3] = {(int)(random_value()%10001)*.001f-5,
            (int)(random_value()%10001)*.001f-5, -(int)(random_value()%1000000)*.001f};
        ofgl_Translatef(trans[0], trans[1], trans[2]);
        ofgl_Rotatef(angles[0],1,0,0); ofgl_Rotatef(angles[1],0,1,0); ofgl_Rotatef(angles[2],0,0,1);
        for (int i = 0; i < 2; i++) polys[i] = OFGL_BuildWorldPoly(storage[i], vertices[i][0], 3);
        assert(polys[0]->raw_ok && !polys[1]->raw_ok);
        reset_geometry_recording(); gpu_geometry = 1;
        OFGL_DrawWorldPolys(polys, 2);
        if (geometry_draws != 1) continue;
        assert(draws == 1);
        for (int i = 0; i < 2; i++) {
            int px, py; uint32_t depth;
            worker_vertex(vertices[0][i], &px, &py, &depth);
            assert(triangle_x[0][i] == px && triangle_y[0][i] == py);
            assert((uint32_t)triangle_depth[0][i] == depth);
            checked++;
        }
    }
    assert(checked == 100000);
    free(storage[0]); free(storage[1]);
}

static void test_generic_world_hint(void)
{
    float raw[3][7] = {{-8,-8,-64,0,0,0,0}, {8,-8,-64,1,0,0,0}, {0,8,-64,0,1,0,0}};
    float generic[33][7] = {{0}};
    memcpy(generic[0], raw[0], sizeof(raw[0]));
    memcpy(generic[1], raw[1], sizeof(raw[1]));
    memcpy(generic[32], raw[2], sizeof(raw[2]));
    generic[32][0] = .125f;
    assert(!OFGL_WorldPolyBytes(33));
    GLushort indices[] = {0, 1, 32};
    setup_world_arrays(raw[0]);
    /* This camera puts a shared endpoint on a changed scanline boundary. */
    ofgl_Translatef(-1.28699994f, 2.20900011f, -123.969009f);
    ofgl_Rotatef(-4.48099995f,1,0,0);
    ofgl_Rotatef(-7.47999954f,0,1,0);
    ofgl_Rotatef(-22.9089985f,0,0,1);
    void *storage = malloc(OFGL_WorldPolyBytes(3));
    ofgl_world_poly_t *p = OFGL_BuildWorldPoly(storage, raw[0], 3);
    gpu_geometry = 1; reset_geometry_recording(); OFGL_DrawWorldPolys(&p, 1);
    assert(geometry_draws == 1);
    int px[2], py[2]; uint32_t depth[2];
    for (int i = 0; i < 2; i++) worker_vertex(raw[i], &px[i], &py[i], &depth[i]);
    ofgl_VertexPointer(3, GL_FLOAT, 7 * sizeof(float), generic[0]);
    ofgl_TexCoordPointer(2, GL_FLOAT, 7 * sizeof(float), generic[0] + 3);
    for (int kind = 0; kind < 3; kind++) {
        /* Flowing changes UVs; alpha enables blending; oversized polygons use
         * the same generic-index draw after their persistent cache declines. */
        for (int i = 0; i < 33; i++) generic[i][3] = kind * -3.25f;
        if (kind == 1) { ofgl_Enable(GL_BLEND); ofgl_Color4f(1,1,1,.5f); }
        else ofgl_Disable(GL_BLEND);
        reset_geometry_recording(); OFGL_SetWorldDraw(1);
        ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
        OFGL_SetWorldDraw(0);
        assert(draws == 1 && !ofgl_world_draw_valid);
        for (int i = 0; i < 2; i++) {
            assert(triangle_x[0][i] == px[i] && triangle_y[0][i] == py[i]);
            assert((uint32_t)triangle_depth[0][i] == depth[i]);
        }
    }
    ofgl_Disable(GL_BLEND);
    /* The non-multitexture lightmap overlay submits world fans directly. */
    ofgl_VertexPointer(3, GL_FLOAT, 7 * sizeof(float), raw[0]);
    ofgl_TexCoordPointer(2, GL_FLOAT, 7 * sizeof(float), raw[0] + 3);
    reset_geometry_recording(); OFGL_SetWorldDraw(1);
    ofgl_DrawArrays(GL_TRIANGLE_FAN, 0, 3); OFGL_SetWorldDraw(0);
    assert(draws == 1);
    for (int i = 0; i < 2; i++) {
        assert(triangle_x[0][i] == px[i] && triangle_y[0][i] == py[i]);
        assert((uint32_t)triangle_depth[0][i] == depth[i]);
    }
    ofgl_VertexPointer(3, GL_FLOAT, 7 * sizeof(float), generic[0]);
    ofgl_TexCoordPointer(2, GL_FLOAT, 7 * sizeof(float), generic[0] + 3);
    /* An alias/effect submitted next must retain its ordinary CPU convention. */
    reset_geometry_recording();
    ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
    assert(draws == 1 && !ofgl_batch_world);
    cpu_triangle_t ordinary = recorded_cpu_triangle(0);
    assert(ordinary.y[0] != py[0]);
    /* Unavailable GPU and rejected begin consume the scope without leaking. */
    gpu_geometry = 0; reset_geometry_recording(); OFGL_SetWorldDraw(1);
    ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
    check_cpu_triangle(0, &ordinary);
    gpu_geometry = 1; ofgl_gpu_ok = 0; OFGL_SetWorldDraw(1);
    ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
    assert(!ofgl_world_draw_valid && !ofgl_batch_world); ofgl_gpu_ok = 1;
    reset_geometry_recording(); ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
    check_cpu_triangle(0, &ordinary);
    free(storage);
}

static void test_bounds_and_clipping(void)
{
    float vertices[3][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0}, {0,4,-0.5f,0,1,0,0}};
    setup_world_arrays(vertices[0]);
    const ofq2_texture_t *tex; float tw, th;
    gpu_geometry = 1; assert(ofgl_begin3d(&tex, &tw, &th)); ofgl_world_prepare();
    ofgl_cvert_t original[3];
    for (int i = 0; i < 3; i++) {
        ofgl_fetch_position(i, &original[i]); ofgl_classify_cvert(&original[i]);
        ofgl_fetch_attrs(i, tw, th, &original[i]);
        ofgl_project_cvert(&original[i]);
        ofgl_cvert_t before = original[i];
        int accepted = ofgl_world_project_original(vertices[i], &original[i]);
        assert(accepted == (i < 2));
        assert(original[i].x == before.x && original[i].y == before.y && original[i].z == before.z);
        if (!accepted) assert(!memcmp(&original[i], &before, sizeof(before)));
    }
    ofgl_cvert_t clipped[OFGL_CLIP_MAX]; memcpy(clipped, original, sizeof(original));
    int count = ofgl_clip_poly(clipped, 3); assert(count == 4);
    for (int i = 0; i < 2; i++) {
        int found = 0;
        for (int j = 0; j < count; j++) if (clipped[j].x == original[i].x && clipped[j].y == original[i].y && clipped[j].z == original[i].z) {
            assert(clipped[j].px == original[i].px && clipped[j].py == original[i].py);
            assert(clipped[j].depth == original[i].depth && clipped[j].s == original[i].s && clipped[j].t == original[i].t);
            found++;
        }
        assert(found == 1);
    }
    float xyz[3] = {0,0,-32};
    ofgl_cvert_t valid = original[0];
    for (int failure = 0; failure < 5; failure++) {
        ofgl_cvert_t v = valid, before;
        xyz[0] = failure == 0 ? .125f : failure == 1 ? 8192 : failure == 2 ? NAN : 0;
        if (failure == 3) v.z = 15.99f;
        if (failure == 4) v.z = 4096.01f;
        before = v;
        assert(!ofgl_world_project_original(xyz, &v)); assert(!memcmp(&v, &before, sizeof(v)));
    }
    ofgl_end3d();
}

static void test_texture_precision_gate(void)
{
    assert(ofgl_world_precision(1, 511, 32, 32));
    assert(!ofgl_world_precision(1, nextafterf(512, INFINITY) - 1, 32, 32));
    assert(ofgl_world_precision(1, 255, 32, 128));
    assert(!ofgl_world_precision(1, nextafterf(256, INFINITY) - 1, 32, 128));
    /* Half of it for a polygon that reaches into the guard band. */
    assert(ofgl_world_precision(2, 255, 32, 64));
    assert(!ofgl_world_precision(2, nextafterf(256, INFINITY) - 1, 32, 64));
    assert(!ofgl_world_precision(2, 511, 32, 32));
    struct { float span, far_z; int gpu; } cases[] = {
        {8, 32, 1}, {500, 32, 1}, {512, 32, 0},
        {200, 128, 1}, {300, 128, 0}, {4096, 32, 0}
    };
    void *storage = malloc(OFGL_WorldPolyBytes(3));
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        float vertices[3][7] = {{-8,-8,-32,0,0,0,0},
            {8,-8,-32,0,0,0,0}, {0,8,-32,0,1,0,0}};
        vertices[1][3] = cases[k].span / 8;
        vertices[2][2] = -cases[k].far_z;
        setup_world_arrays(vertices[0]);
        ofgl_world_poly_t *p = OFGL_BuildWorldPoly(storage, vertices[0], 3);
        gpu_geometry = 1; reset_geometry_recording(); OFGL_DrawWorldPolys(&p, 1);
        assert(geometry_draws == cases[k].gpu && draws == !cases[k].gpu);
        if (!cases[k].gpu) {
            object_state = ofgl_world_object;
            for (int i = 0; i < 3; i++) {
                int px, py; uint32_t depth;
                worker_vertex(vertices[i], &px, &py, &depth);
                assert(triangle_x[0][i] == px && triangle_y[0][i] == py);
                assert((uint32_t)triangle_depth[0][i] == depth);
            }
        }
    }
    free(storage);
}

int main(void)
{
    for (uint32_t cw = 4096; cw <= 1048576; cw++)
        assert(ofgl_world_depth(cw) == (UINT64_C(1) << 38) / cw);
    assert(RI_InitContext(NULL));
    test_shared_edges(); test_generic_world_hint(); test_bounds_and_clipping();
    test_texture_precision_gate();
    RI_ShutdownContext();
    puts("PASS: 1044481 exact corrected reciprocals; 100000 shared world endpoints; precision gate boundaries and CPU fallback; flowing/alpha/oversized neighbours, scoped hint, safe bounds and near clipping");
    return 0;
}
