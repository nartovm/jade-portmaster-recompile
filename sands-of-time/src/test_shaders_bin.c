#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "shaders_bin.h"

typedef struct { int n; uint32_t last_id, last_count, last_w0; } Ctx;
static void visitor(uint32_t id, const uint32_t *ins, uint32_t count, void *p)
{
    Ctx *c = (Ctx *)p;
    c->n++;
    c->last_id = id;
    c->last_count = count;
    c->last_w0 = ins[0];
}

int main(void)
{
    uint32_t raw[3 + 8 + 3 + 4] = {
        7, 4 + 2 * 16, (2u << 16) | 0x2078u,
        0x11111111u, 0, 0, 0,  0, 0, 0, 1,
        9, 4 + 1 * 16, (1u << 16) | 0x2078u,
        0x22222222u, 0, 0, 1
    };
    Ctx c = {0};
    assert(sands_shaders_bin_walk((const uint8_t *)raw, sizeof raw, visitor, &c) == 2);
    assert(c.n == 2 && c.last_id == 9 && c.last_count == 1 && c.last_w0 == 0x22222222u);
    /* Truncated buffer must fail. */
    assert(sands_shaders_bin_walk((const uint8_t *)raw, sizeof raw - 4, visitor, &c) == -1);
    /* Bad token must fail. */
    raw[2] = (2u << 16) | 0x1234u;
    assert(sands_shaders_bin_walk((const uint8_t *)raw, sizeof raw, visitor, &c) == -1);
    return 0;
}
