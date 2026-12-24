/* The executor's side of mesh.h, in nv2a_direct.inc: what a mesh written out
 * by the title would have ended in, without writing it out. */
static void draw_mesh(const SandsMeshDraw *m)
{
    VertexAttr saved[NV_VERTEX_ATTRS];
    const uint32_t *words;
    const uint8_t *inputs;
    uint32_t off = 0, ninputs, n = m->mesh->tris * 3;
    int fits = 0;

    memcpy(saved, s_gpu.attr, sizeof saved);
    for (uint32_t a = 0; a < NV_VERTEX_ATTRS; a++) {    /* as draw_inline_array lays them out */
        VertexAttr *at = &s_gpu.attr[a];
        if (!at->size) continue;
        at->offset = off;
        at->stride = SANDS_MESH_VERTEX;
        off += (sands_attr_bytes(at->type, at->size) + 3u) & ~3u;
    }
    sands_mesh_flat(m, 3, (uint8_t *)s_gpu.inline_buf); /* for who looks at a corner */
    s_gpu.inline_count = 3 * SANDS_MESH_VERTEX / 4;
    s_gpu.inline_active = 1;
    if (off == SANDS_MESH_VERTEX && ng_active() && s_ng.gpu_vsh && (s_gpu.xf_mode & 3) == 2 &&
        nv2a_vsh_pack_gpu(&words, &inputs, &ninputs) && ninputs <= SANDS_VL_INPUTS) {
        FetchPlan plan[SANDS_VL_INPUTS];
        for (uint32_t a = 0; a < ninputs; a++) fetch_plan(&s_gpu.attr[inputs[a]], &plan[a]);
        fits = sands_mesh_fits(sands_vl_layout(inputs, ninputs), ninputs, plan);
    }
    if (fits) {
        for (uint32_t i = 0; i < 3; i++) s_gpu.idx[i] = (uint16_t)i;
        s_gpu.idx_count = n;
        s_sands_mesh = m;
        draw_primitive();
        s_sands_mesh = NULL;
    }
    s_gpu.inline_active = 0;
    memcpy(s_gpu.attr, saved, sizeof saved);
    if (!fits) {
        if (n > NV_MAX_INLINE / (SANDS_MESH_VERTEX / 4)) n = NV_MAX_INLINE / (SANDS_MESH_VERTEX / 4) / 3 * 3;
        sands_mesh_flat(m, n, (uint8_t *)s_gpu.inline_buf);
        s_gpu.inline_count = n * (SANDS_MESH_VERTEX / 4);
        draw_inline_array();
    }
    s_gpu.idx_count = 0;
}
