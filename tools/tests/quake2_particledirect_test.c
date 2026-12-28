#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main

typedef struct { float origin[3]; int colour; float alpha; } particle_input_t;
/* Deliberately padded/interleaved records exercise the public byte stride. */
typedef struct {
    unsigned prefix[3];
    particle_input_t particle;
    unsigned suffix[2];
} particle_record_t;
static uint32_t random_state = 713821u;
static uint32_t random_value(void)
{
    random_state = random_state * 1664525u + 1013904223u;
    return random_state;
}
int main(void)
{
    assert(RI_InitContext(NULL));
    uint32_t palette[256]; uint8_t gamma[256];
    for (unsigned i = 0; i < 256; ++i) {
        palette[i] = random_value(); gamma[i] = (i * 199u) & 255u;
    }
    for (unsigned iteration = 0; iteration < 10000; ++iteration) {
        particle_record_t particles[4];
        float vtx[12][3], uv[12][2]; uint8_t rgba[12][4];
        float angle = (iteration % 59u) * .071f;
        float ca = cosf(angle), sa = sinf(angle);
        float up[3] = {0,1.5f,0}, right[3] = {1.5f * ca,0,1.5f * sa};
        float eye[3] = {(int)(iteration % 7u) - 3.0f, .25f, -.5f};
        float forward[3] = {sa,0,-ca};
        if (iteration % 101u == 0) {
            right[0] = 1.5f; right[2] = 0;
            memset(eye, 0, sizeof(eye));
            forward[0] = 0; forward[2] = -1;
        }
        for (unsigned i = 0; i < 4; ++i) {
            particle_input_t *p = &particles[i].particle;
            for (unsigned k = 0; k < 2; ++k)
                p->origin[k] = ((int)(random_value() % 100001u) - 50000) * .001f;
            p->origin[2] = -(random_value() % 100001u) * .001f;
            p->colour = random_value() & 255u;
            p->alpha = iteration % 9 == 0 ? 0 : iteration % 7 == 0 ? 1 :
                (random_value() & 255u) * (1.0f / 255.0f);
            if (iteration % 11u == 0 && i == 0) p->origin[2] = -1;
            if (iteration % 13u == 0 && i == 1) p->origin[2] = -.001f;
            if (iteration % 101u == 0) {
                const float threshold_z[4] = {-0x1.3ffffep4f, -20.0f,
                    -0x1.400002p4f, -.25f};
                p->origin[0] = p->origin[1] = 0;
                p->origin[2] = threshold_z[i];
            }
            /* R_DrawParticles2 is compiled with -fsingle-precision-constant:
             * retain that binary32 scale expression in the host reference. */
            float scale = (p->origin[0] - eye[0]) * forward[0] +
                (p->origin[1] - eye[1]) * forward[1] +
                (p->origin[2] - eye[2]) * forward[2];
            scale = scale < 20 ? 1 : 1 + scale * .004f;
            uint32_t c = palette[p->colour];
            for (unsigned j = 0; j < 3; ++j) {
                for (unsigned k = 0; k < 3; ++k)
                    vtx[i*3+j][k] = j == 0 ? p->origin[k] :
                        p->origin[k] + (j == 1 ? up[k] : right[k]) * scale;
                uv[i*3+j][0] = j == 1 ? 1.0625f : .0625f;
                uv[i*3+j][1] = j == 2 ? 1.0625f : .0625f;
                rgba[i*3+j][0] = gamma[c & 255u];
                rgba[i*3+j][1] = gamma[(c >> 8) & 255u];
                rgba[i*3+j][2] = gamma[(c >> 16) & 255u];
                rgba[i*3+j][3] = p->alpha * 255;
            }
        }
        setup_world_arrays(vtx[0]);
        ofgl_tex2d_on[1] = 0;
        ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        ofgl_Enable(GL_BLEND); ofgl_DepthMask(GL_FALSE);
        ofgl_Rotatef((iteration % 31u) * .13f, 0, 1, 0);
        ofgl_Rotatef((iteration % 19u) * .31f, 1, 0, 0);
        ofgl_Translatef(.125f, -.25f, -.125f);
        if (iteration & 1u) ofgl_Enable(GL_CULL_FACE);
        if (iteration % 3u == 0) ofgl_FrontFace(GL_CW);
        else ofgl_FrontFace(GL_CCW);
        if (iteration % 5u == 0) ofgl_Disable(GL_BLEND);
        ofgl_EnableClientState(GL_COLOR_ARRAY);
        ofgl_VertexPointer(3, GL_FLOAT, 0, vtx);
        ofgl_TexCoordPointer(2, GL_FLOAT, 0, uv);
        ofgl_ColorPointer(4, GL_UNSIGNED_BYTE, 0, rgba);
        reset_geometry_recording();
        ofgl_DrawArrays(GL_TRIANGLES, 0, 12);
        int expected_count = draws;
        cpu_triangle_t expected[32]; unsigned expected_alpha[32];
        for (int i = 0; i < draws; ++i) {
            expected[i] = recorded_cpu_triangle(i); expected_alpha[i] = alpha_seen[i];
        }
        reset_geometry_recording();
        ofgl_array_t saved = ofgl_va_vertex;
        assert(OFGL_DrawParticleBillboards(particles[0].particle.origin,
            &particles[0].particle.colour, &particles[0].particle.alpha,
            sizeof(*particles), 4, up, right, eye, forward, palette, gamma, 0));
        assert(!memcmp(&ofgl_va_vertex, &saved, sizeof(saved)));
        assert(draws == expected_count);
        for (int i = 0; i < draws; ++i) {
            check_cpu_triangle(i, expected+i);
            assert(alpha_seen[i] == expected_alpha[i]);
        }
    }
    /* The fast path must be safely declined before any submission and restore
     * the caller's vertex descriptor when begin3d fails after replacement. */
    float origin[3] = {0,0,-20}, up[3] = {0,1.5f,0}, right[3] = {1.5f,0,0};
    float eye[3] = {0,0,0}, forward[3] = {0,0,-1}, alpha = .5f;
    int colour = 1;
    setup_world_arrays(origin);
    ofgl_tex2d_on[1] = 0;
    ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    ofgl_Enable(GL_BLEND);
    ofgl_array_t saved = ofgl_va_vertex;
    for (unsigned failure = 0; failure < 7; ++failure) {
        reset_geometry_recording();
        if (failure == 2) ofgl_draw_mask &= ~OFGL_DRAW_ARRAYS;
        if (failure == 3) ofgl_Disable(GL_TEXTURE_2D);
        if (failure == 4) ofgl_tex2d_on[1] = 1;
        if (failure == 5) ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        if (failure == 6) ofgl_gpu_ok = 0;
        assert(!OFGL_DrawParticleBillboards(failure == 0 ? NULL : origin,
            &colour, &alpha, sizeof(particle_input_t), failure == 1 ? 0 : 1,
            up, right, eye, forward, palette, gamma, 0));
        assert(draws == 0 && geometry_draws == 0);
        assert(!memcmp(&ofgl_va_vertex, &saved, sizeof(saved)));
        ofgl_draw_mask = 15; ofgl_Enable(GL_TEXTURE_2D); ofgl_tex2d_on[1] = 0;
        ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        ofgl_gpu_ok = 1;
    }
    ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
    assert(!OFGL_DrawParticleBillboards(origin, &colour, &alpha,
        sizeof(particle_input_t), 1, up, right, eye, forward, palette, gamma, 0));
    assert(!memcmp(&ofgl_va_vertex, &saved, sizeof(saved)));
    assert(draws == 0);
    RI_ShutdownContext();
    puts("PASS: 40000 direct particle billboards exactly match staged geometry, UVs, RGB, alpha, clipping, ordering, padded strides and state restoration");
    return 0;
}
