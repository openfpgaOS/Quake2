// Passive host-only observations. Same compiled RTL archive and clock schedule.
#define G(name) (tb->rootp->tb_gpu__DOT__gpu__DOT__##name)
#define C(name) (tb->rootp->tb_gpu__DOT__gpu_render_cache__DOT__##name)
#define W(name) (tb->rootp->tb_gpu__DOT__gpu__DOT__g_geometry_worker__DOT__worker__DOT__##name)
static uint64_t rt_cycles, rt_worker[64], rt_cache[32], rt_barrier[6];
static uint64_t rt_texture_request_wait, rt_texture_source_blocked, rt_texture_source_exposed;
static uint64_t rt_texture_empty_tail, rt_worker_empty_main, rt_worker_space_wait;
static uint64_t rt_texture_empty_sink, rt_nodepth_blend[16];
static uint64_t rt_texture_empty_sink_no_pss, rt_miss_dirty, rt_miss_clean, rt_miss_empty;
static uint64_t rt_cache_read_misses, rt_cache_write_misses, rt_cache_misses_old;
static uint64_t rt_cache_hits_start, rt_cache_misses_start, rt_cache_writebacks_start;
static void runtime_tick() {
    if (!obs_enabled || !tb->reset_n) return;
    if (!rt_cycles) {
        rt_cache_hits_start=C(hits); rt_cache_misses_start=C(misses);
        rt_cache_writebacks_start=C(writebacks); rt_cache_misses_old=C(misses);
    }
    ++rt_cycles;
    ++rt_worker[W(state)];
    ++rt_cache[C(state)];
    if (C(misses)!=rt_cache_misses_old) {
        if (C(read_op)) ++rt_cache_read_misses; else ++rt_cache_write_misses;
        if (!C(replacing_valid)) ++rt_miss_empty;
        else if (C(state)==14) ++rt_miss_dirty; // LOOK selected dirty victim -> WB_FIRST.
        else ++rt_miss_clean;
        rt_cache_misses_old=C(misses);
    }
    if (G(state)==0 && G(ring_rdptr)==G(command_wrptr) && W(state)!=0)
        ++rt_worker_empty_main;
    if (W(state)==1 && W(free_words)<W(needed)) ++rt_worker_space_wait;
    if (G(state)==6) {
        if (G(sp_blend) && !G(sp_z_test_enable)) ++rt_nodepth_blend[tb->rootp->tb_gpu__DOT__crit_block];
        if (G(tex_req_valid) && !G(tex_req_ready)) ++rt_texture_request_wait;
        if (G(p0a_valid) && !G(stream_launch)) {
            ++rt_texture_source_blocked;
            if (!G(fp_pipe_stall) && !G(persp_issue_stall)) ++rt_texture_source_exposed;
        }
        if (!G(fp_pipe_stall) && G(src_done) && !G(p1_valid)
            && !G(tex_stream__DOT__res_count) && G(tex_stream__DOT__res_reserved))
            ++rt_texture_empty_tail;
        if (!G(fp_pipe_stall) && !G(p1_valid) && !G(p2_valid) && !G(p2b_valid)
            && !G(p3_valid) && G(stream_pending) && !G(tex_stream__DOT__res_count)) {
            ++rt_texture_empty_sink;
            if (!G(persp_issue_stall)) ++rt_texture_empty_sink_no_pss;
        }
        if (tb->rootp->tb_gpu__DOT__crit_block==4) {
            // Exclusive priority within the existing depth barrier category.
            if (G(z_flush_valid)||G(z_src_pending_valid)) ++rt_barrier[0];
            else if (G(fbwq_req_valid)||G(fbwq_stage_valid)) ++rt_barrier[1];
            else if (G(fbwq_count)) ++rt_barrier[2];
            else if (tb->rootp->tb_gpu__DOT__gpu_s_wr_awvalid || tb->rootp->tb_gpu__DOT__gpu_s_wr_wvalid) ++rt_barrier[3];
            else if (G(m_wr_inflight)) ++rt_barrier[4];
            else ++rt_barrier[5];
        }
    }
}
static void runtime_report() {
    printf("RUNTIME cycles=%llu cache_hits=%llu cache_misses=%llu cache_writebacks=%llu read_misses=%llu write_misses=%llu texture_request_wait=%llu texture_source_blocked=%llu texture_source_exposed=%llu texture_empty_tail=%llu worker_empty_main=%llu worker_space_wait=%llu texture_empty_sink=%llu texture_empty_sink_no_pss=%llu dirty_replacements=%llu clean_replacements=%llu empty_allocations=%llu\n",
        (unsigned long long)rt_cycles,
        (unsigned long long)(C(hits)-rt_cache_hits_start),
        (unsigned long long)(C(misses)-rt_cache_misses_start),
        (unsigned long long)(C(writebacks)-rt_cache_writebacks_start),
        (unsigned long long)rt_cache_read_misses, (unsigned long long)rt_cache_write_misses,
        (unsigned long long)rt_texture_request_wait, (unsigned long long)rt_texture_source_blocked,
        (unsigned long long)rt_texture_source_exposed, (unsigned long long)rt_texture_empty_tail,
        (unsigned long long)rt_worker_empty_main, (unsigned long long)rt_worker_space_wait,
        (unsigned long long)rt_texture_empty_sink, (unsigned long long)rt_texture_empty_sink_no_pss,
        (unsigned long long)rt_miss_dirty, (unsigned long long)rt_miss_clean, (unsigned long long)rt_miss_empty);
    for (unsigned i=0; i<6; ++i) printf("RUNTIME_BARRIER %u %llu\n", i, (unsigned long long)rt_barrier[i]);
    for (unsigned i=0; i<64; ++i) if(rt_worker[i]) printf("RUNTIME_WORKER %u %llu\n", i, (unsigned long long)rt_worker[i]);
    for (unsigned i=0; i<32; ++i) if(rt_cache[i]) printf("RUNTIME_CACHE %u %llu\n", i, (unsigned long long)rt_cache[i]);
    for (unsigned i=0; i<16; ++i) printf("RUNTIME_NODEPTH_BLEND %u %llu\n", i, (unsigned long long)rt_nodepth_blend[i]);
}
#undef G
#undef C
#undef W
