/* Candidate for original vertices in a batch with indexed GEOMETRY enabled.
 * Invoke only from the cached-original projection sites, never for fresh
 * clipping intersections. Uses existing CPU camera XYZ; no matrix transform. */
static int review_project_indexed_original(ofgl_cvert_t *v)
{
    if (v->clipcode || v->viewcode || !(v->z >= 16.0f && v->z <= 4096.0f)) return 0;
    ofgl_world_prepare();
    float xb=(ofgl_pc_xc-ofgl_world_object.xcenter+0.03125f)/128.0f;
    float yb=(ofgl_world_object.ycenter/16.0f-ofgl_pc_yc+0.03125f)/128.0f;
    /* Share these exact packing expressions with the actual 0x56 producer. */
    float x=(v->x*(ofgl_pc_xs/128.0f)+v->z*xb)*256.0f;
    float y=(-v->y*(ofgl_pc_ys/128.0f)+v->z*yb)*256.0f;
    if (!ofgl_finite(x) || !ofgl_finite(y) ||
        fabsf(x)>2147483520.0f || fabsf(y)>2147483520.0f) return 0;
    int32_t cx=(int32_t)lrintf(x), cy=(int32_t)lrintf(y);
    uint32_t cw=(uint32_t)lrintf(v->z*256.0f);
    if (cw<(uint32_t)ofgl_world_object.near_clip) return 0;
    /* floor(2^32/cw) without a 64-bit divide. The quotient differs from
     * floor((2^32-1)/cw) only when cw is an exact divisor of 2^32. */
    uint32_t zi=UINT32_MAX/cw+((cw&(cw-1))==0);
    int32_t rx=(int32_t)(((int64_t)cx*zi)>>16);
    int32_t ry=(int32_t)(((int64_t)cy*zi)>>16);
    int64_t px=(int64_t)ofgl_world_object.xcenter*16+
        (((int64_t)ofgl_world_object.xscale*rx)>>12);
    int64_t py=(int64_t)ofgl_world_object.ycenter-
        (((int64_t)ofgl_world_object.yscale*ry)>>16);
    if (px < -32752 || px > 32752 || py < -32752 || py > 32752) return 0;
    v->px=(int16_t)px;v->py=(int16_t)py;
    v->sx=(float)px*(1.0f/16.0f);v->sy=(float)py*(1.0f/16.0f);
    v->iw=1.0f/v->z;
    float depth=v->iw*(1073741824.0f*ofgl_depth_scale);
    v->depth=(int32_t)lrintf(fmaxf(1.0f,fminf(depth,2147483520.0f)));
    v->projected_valid=1;
    return 1;
}
