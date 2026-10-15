/* Proposed bounded CPU fallback convention. Assumes caller checked GEOMETRY
 * support and ofgl_world_raw_matrix. Camera XYZ remain untouched for clipping.
 * The GPU's RAW projection arithmetic is reproduced, including truncation.
 * No production file is changed. */
static int review_project_original(const float xyz[3], ofgl_cvert_t *v)
{
    int32_t q[3], cam[3];
    if (!(v->z >= 16.0f && v->z <= 4096.0f)) return 0;
    for (int j=0;j<3;j++) {
        float f=xyz[j]*4.0f;
        if (!ofgl_finite(f) || f < -32768.0f || f > 32767.0f) return 0;
        q[j]=(int32_t)f;
        if ((float)q[j]!=f) return 0;
    }
    for (int row=0;row<3;row++) {
        int64_t sum=0;
        for (int j=0;j<3;j++)
            sum+=(int64_t)ofgl_world_object.matrix[row][j]*q[j];
        /* uint32 addition reproduces RTL wrapping without signed C overflow. */
        cam[row]=(int32_t)((uint32_t)(sum>>16)+(uint32_t)ofgl_world_object.matrix[row][3]);
    }
    if (cam[2] < 4096 || cam[2] > 1048576 || cam[2] < ofgl_world_object.near_clip) return 0;
    uint32_t depth=(UINT64_C(1)<<38)/(uint32_t)cam[2];
    uint32_t zi=depth>>6;
    int32_t rx=(int32_t)(((int64_t)cam[0]*zi)>>16);
    int32_t ry=(int32_t)(((int64_t)cam[1]*zi)>>16);
    int64_t px=(int64_t)ofgl_world_object.xcenter*16+
        (((int64_t)ofgl_world_object.xscale*rx)>>12);
    int64_t py=(int64_t)ofgl_world_object.ycenter-
        (((int64_t)ofgl_world_object.yscale*ry)>>16);
    /* Every vertex of a GPU-eligible polygon is inside the viewport margin.
     * Outside this representable CPU guard, keep the existing CPU clip path. */
    if (px < -32752 || px > 32752 || py < -32752 || py > 32752) return 0;
    v->px=(int16_t)px;v->py=(int16_t)py;
    v->sx=(float)px*(1.0f/16.0f);v->sy=(float)py*(1.0f/16.0f);
    v->iw=1.0f/v->z;v->depth=(int32_t)depth;v->projected_valid=1;
    return 1;
}
