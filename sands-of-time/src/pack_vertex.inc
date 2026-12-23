__attribute__((always_inline))
void sub_000CF790(void)
{
    uint8_t *base = (uint8_t *)g_xbox_mem_offset;
    uint32_t ctx = g_eax, dst = g_edx, tri = g_edi, vi = g_esi;
    uint32_t idx = *(const uint16_t *)(base + (uint32_t)(tri + vi * 2u));
    const uint32_t *pos = (const uint32_t *)(base + (uint32_t)(*(const uint32_t *)(base + ctx) + idx * 12u));
    uint32_t *out = (uint32_t *)(base + dst);
    out[0] = pos[0]; out[1] = pos[1]; out[2] = pos[2];
    uint32_t norm_base = *(const uint32_t *)(base + ctx + 4u);
    if (norm_base) {
        const uint32_t *norm = (const uint32_t *)(base + (uint32_t)(norm_base + idx * 12u));
        out[3] = norm[0]; out[4] = norm[1]; out[5] = norm[2];
    }
    uint32_t col_base = *(const uint32_t *)(base + ctx + 0xCu);
    if (col_base) {
        uint32_t c = *(const uint32_t *)(base + (uint32_t)(col_base + idx * 4u));
        c = (c | *(const uint32_t *)(base + 0x441864u)) ^ *(const uint32_t *)(base + ctx + 0x10u);
        *(uint32_t *)(base + ctx + 0x14u) = c;
        out[6] = (c & 0xFF00FF00u) | ((c & 0xFFu) << 16) | ((c >> 16) & 0xFFu);
    } else {
        out[6] = *(const uint32_t *)(base + ctx + 0x14u);
    }
    uint32_t uv_idx = *(const uint16_t *)(base + (uint32_t)(tri + vi * 2u + 6u));
    uint32_t uv_base = *(const uint32_t *)(base + ctx + 8u);
    const uint32_t *uv = (const uint32_t *)(base + (uint32_t)(uv_base + uv_idx * 8u));
    out[7] = uv[0]; g_ecx = uv[1]; out[8] = g_ecx;
    g_eax = uv_base;
    g_esp += 4;
}
