/* What a specialised pixel program cannot reach, cut before SPIRV-Tools sees
 * it. The template of ps_main is 720 KB with every combiner stage and texture
 * mode in it; freezing, folding and constant propagation over all of that took
 * up to 3.7 s of a Cortex-A35, and a draw waited for it. One pass over the
 * words decides the same branches. Nothing is computed for the output: blocks
 * that no execution reaches go away (or become a label and OpUnreachable where
 * structured control flow names them), phis lose their edges, and the usual
 * passes clean up a module a tenth of the size. The caller validates the
 * result and starts again from the whole template if anything is odd. */
#ifndef SANDS_PRUNE_H
#define SANDS_PRUNE_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint32_t *w; size_t n; uint32_t bound;
    uint32_t *val; uint8_t *st; /* 0 nothing yet, 1 constant, 2 unknown */
    uint8_t *type;              /* of a type id: 1 bool, 2 32-bit integer, 3 other 32-bit scalar */
    uint8_t *live;              /* labels: an execution comes here */
    int changed;
} SandsPrune;

static int sands_prune_value(SandsPrune *p, uint32_t id, uint32_t *v)
{
    if (id >= p->bound || p->st[id] != 1) return id < p->bound ? p->st[id] : 2;
    *v = p->val[id];
    return 1;
}

/* The value of `op` over ids a[0..n), as the driver would have it. Returns
 * 1 with *r, 2 for unknown, 0 when an operand has not been met yet. */
static int sands_prune_eval(SandsPrune *p, uint32_t op, const uint32_t *a, uint32_t n, uint32_t *r)
{
    uint32_t v[3] = {0}; int s[3] = {1, 1, 1};
    for (uint32_t i = 0; i < n && i < 3; i++) s[i] = sands_prune_value(p, a[i], &v[i]);
    if (op == 169) {                                                       /* Select */
        if (n != 3) return 2;
        if (s[0] == 1) { *r = v[0] ? v[1] : v[2]; return v[0] ? s[1] : s[2]; }
        if (s[0] == 0) return 0;
        if (s[1] == 1 && s[2] == 1 && v[1] == v[2]) { *r = v[1]; return 1; }
        return s[1] == 0 || s[2] == 0 ? 0 : 2;
    }
    if (op == 167 && ((s[0] == 1 && !v[0]) || (s[1] == 1 && !v[1]))) { *r = 0; return 1; }  /* And */
    if (op == 166 && ((s[0] == 1 && v[0]) || (s[1] == 1 && v[1]))) { *r = 1; return 1; }    /* Or */
    if (op == 199 && ((s[0] == 1 && !v[0]) || (s[1] == 1 && !v[1]))) { *r = 0; return 1; }  /* BitwiseAnd */
    for (uint32_t i = 0; i < n && i < 3; i++) if (s[i] == 2) return 2;
    for (uint32_t i = 0; i < n && i < 3; i++) if (s[i] == 0) return 0;
    if (n == 1) switch (op) {
        case 168: *r = !v[0]; return 1;
        case 200: *r = ~v[0]; return 1;
        case 126: *r = 0u - v[0]; return 1;
        case 124: case 83: *r = v[0]; return 1;                            /* Bitcast, CopyObject */
        default: return 2;
    }
    if (n != 2) return 2;
    switch (op) {
        case 128: *r = v[0] + v[1]; return 1;
        case 130: *r = v[0] - v[1]; return 1;
        case 132: *r = v[0] * v[1]; return 1;
        case 134: if (!v[1]) return 2; *r = v[0] / v[1]; return 1;
        case 137: if (!v[1]) return 2; *r = v[0] % v[1]; return 1;
        case 194: if (v[1] > 31) return 2; *r = v[0] >> v[1]; return 1;
        case 195: if (v[1] > 31) return 2; *r = (uint32_t)((int32_t)v[0] >> v[1]); return 1;
        case 196: if (v[1] > 31) return 2; *r = v[0] << v[1]; return 1;
        case 197: *r = v[0] | v[1]; return 1;
        case 198: *r = v[0] ^ v[1]; return 1;
        case 199: *r = v[0] & v[1]; return 1;
        case 164: *r = !v[0] == !v[1]; return 1;
        case 165: *r = !v[0] != !v[1]; return 1;
        case 166: *r = v[0] || v[1]; return 1;
        case 167: *r = v[0] && v[1]; return 1;
        case 170: *r = v[0] == v[1]; return 1;
        case 171: *r = v[0] != v[1]; return 1;
        case 172: *r = v[0] > v[1]; return 1;
        case 173: *r = (int32_t)v[0] > (int32_t)v[1]; return 1;
        case 174: *r = v[0] >= v[1]; return 1;
        case 175: *r = (int32_t)v[0] >= (int32_t)v[1]; return 1;
        case 176: *r = v[0] < v[1]; return 1;
        case 177: *r = (int32_t)v[0] < (int32_t)v[1]; return 1;
        case 178: *r = v[0] <= v[1]; return 1;
        case 179: *r = (int32_t)v[0] <= (int32_t)v[1]; return 1;
        default: return 2;
    }
}

static int sands_prune_folds(uint32_t op)
{
    return op == 83 || op == 124 || op == 126 || op == 128 || op == 130 || op == 132 || op == 134 ||
           op == 137 || (op >= 164 && op <= 179) || (op >= 194 && op <= 200);
}

static void sands_prune_set(SandsPrune *p, uint32_t id, int s, uint32_t v)
{
    if (!s || p->st[id] == 2) return;
    if (s == 1 && p->st[id] == 1 && p->val[id] != v) s = 2;
    if (p->st[id] == s) return;
    p->st[id] = (uint8_t)s; p->val[id] = v; p->changed = 1;
}

static void sands_prune_mark(SandsPrune *p, uint32_t label)
{
    if (label < p->bound && !p->live[label]) { p->live[label] = 1; p->changed = 1; }
}

/* Does the live block `from`, whose terminator is at `t`, go to `to`? */
static int sands_prune_edge(SandsPrune *p, const uint32_t *t, uint32_t to)
{
    uint32_t op = t[0] & 65535, n = t[0] >> 16, v = 0;
    if (op == 249) return t[1] == to;
    if (op == 250) {
        int s = sands_prune_value(p, t[1], &v);
        return s == 1 ? (v ? t[2] : t[3]) == to : s == 2 && (t[2] == to || t[3] == to);
    }
    if (op == 251) {
        int s = sands_prune_value(p, t[1], &v);
        uint32_t go = t[2];
        if (!s) return 0;
        for (uint32_t i = 3; i + 1 < n; i += 2) {
            if (s == 2 && t[i + 1] == to) return 1;
            if (s == 1 && t[i] == v) go = t[i + 1];
        }
        return go == to;
    }
    return 0;
}

/* Which words of an instruction inside a function are ids: a mask that starts
 * at word 1 (bit 31: and all after). 0 for an instruction not in the list. */
static uint32_t sands_prune_ids(const uint32_t *i, uint32_t k)
{
    uint32_t op = i[0] & 65535;
    if (sands_prune_folds(op) || op == 65 || op == 66 || op == 80 || op == 77 || op == 86 || op == 100 ||
        op == 103 || op == 104 || (op >= 105 && op <= 148) || (op >= 154 && op <= 199) || op == 207 || op == 245 ||
        (op >= 209 && op <= 215)) return ~0u;                              /* results, types and operands */
    switch (op) {
        case 12: return ~0u ^ 1u << 3;                                     /* ExtInst: its number */
        case 57: case 84: return ~0u;                                      /* FunctionCall, Transpose */
        case 61: return k == 4 ? ~0u : 0;                                  /* Load */
        case 62: return k == 3 ? ~0u : 0;                                  /* Store */
        case 79: return 0xFu;                                              /* VectorShuffle */
        case 81: return 0x7u;                                              /* CompositeExtract */
        case 82: return 0xFu;                                              /* CompositeInsert */
        case 87: case 88: case 95: return ~0u ^ 1u << 4;                   /* ImageSample, Fetch: the operand mask */
        case 89: case 90: return ~0u ^ 1u << 5;                            /* ImageSampleDref */
        case 246: return 0x3u;
        case 247: case 251: return 0x1u;
        case 248: case 249: case 254: return ~0u;
        case 250: return 0x7u;
        case 59: return k == 4 ? 0x3u : 0;
        case 252: case 253: case 255: case 56: return ~0u;                 /* nothing to name */
        case 54: return 0xBu; case 55: return ~0u;
        default: return 0;
    }
}

typedef struct {
    uint32_t label, body, merge, term;      /* offsets: after the label, the merge instruction or 0, the terminator */
    uint32_t next;                          /* the block written right behind this one, + 1 */
    uint8_t live, decided, keep, joined;    /* reached; its way is known; ...but its shape stays; follows another block */
} SandsBlock;

/* Is the way from the live block `b` to the label `to` in the output? */
static int sands_prune_way(SandsPrune *p, const SandsBlock *b, uint32_t to)
{
    return !b->decided || b->keep ? 1 : sands_prune_edge(p, p->w + b->term, to);
}

/* A shorter module in memory of its own, its words in *out_n; NULL when the
 * module has something this does not know. */
static uint32_t *sands_prune(const uint32_t *w, size_t n, size_t *out_n)
{
    SandsPrune P = { .w = w, .n = n }, *p = &P;
    SandsBlock *B = NULL, *b;
    uint32_t *out = NULL, *of = NULL, *same = NULL, *ways = NULL, *stack = NULL, blocks = 0, label = 0;
    uint8_t *stub = NULL, *kept = NULL, *held = NULL;
    size_t at, fn = 0, o = 0;
    int ok = 0;
    if (n < 5 || w[0] != 0x07230203 || !w[3] || w[3] > 1000000) return NULL;
    p->bound = w[3];
    for (at = 5; at < n; at += w[at] >> 16) {
        if (!(w[at] >> 16) || at + (w[at] >> 16) > n) return NULL;
        blocks += (w[at] & 65535) == 248;
    }
    p->val = (uint32_t *)calloc(p->bound, 4); p->st = (uint8_t *)calloc(p->bound, 1);
    p->type = (uint8_t *)calloc(p->bound, 1); p->live = (uint8_t *)calloc(p->bound, 1);
    of = (uint32_t *)calloc(p->bound, 4); same = (uint32_t *)calloc(p->bound, 4); ways = (uint32_t *)calloc(p->bound, 4);
    stub = (uint8_t *)calloc(p->bound, 1); kept = (uint8_t *)calloc(p->bound, 1); held = (uint8_t *)calloc(p->bound, 1);
    B = (SandsBlock *)calloc(blocks + 1, sizeof *B); stack = (uint32_t *)calloc(blocks + 1, 4);
    out = (uint32_t *)malloc(n * 4 + 64);
    if (!p->val || !p->st || !p->type || !p->live || !of || !same || !ways || !stub || !kept || !held || !B || !stack || !out) goto done;
    /* Types, constants and the blocks. */
    blocks = 0; b = NULL;
    for (at = 5; at < n; at += w[at] >> 16) {
        const uint32_t *i = w + at; uint32_t k = i[0] >> 16, op = i[0] & 65535;
        if (!fn) {
            if ((op >= 19 && op <= 33 && (k < 2 || i[1] >= p->bound)) || (op >= 41 && op <= 52 && (k < 3 || i[1] >= p->bound || i[2] >= p->bound))) goto done;
            if (op == 20) p->type[i[1]] = 1;
            if (op == 21) p->type[i[1]] = i[2] == 32 ? 2 : 0;
            if (op == 22) p->type[i[1]] = i[2] == 32 ? 3 : 0;
            if (op >= 41 && op <= 52) {
                uint32_t v = 0, y = p->type[i[1]]; int s = 2;
                if (op == 41 || op == 48) { v = 1; s = 1; }
                else if (op == 42 || op == 49) s = 1;
                else if ((op == 43 || op == 50) && k == 4 && y) { v = i[3]; s = 1; }
                else if (op == 46 && (y == 1 || y == 2)) s = 1;
                else if (op == 52 && k > 4 && (y == 1 || y == 2) && sands_prune_folds(i[3])) { s = sands_prune_eval(p, i[3], i + 4, k - 4, &v); if (!s) s = 2; }
                p->st[i[2]] = (uint8_t)s; p->val[i[2]] = v;
            }
            if (op == 54) fn = at;
        }
        if (op == 54 || op == 56) { if (b) goto done; label = 0; }
        if (op == 248) {
            if (k != 2 || i[1] >= p->bound || of[i[1]] || b) goto done;
            if (!label) { p->live[i[1]] = 1; held[i[1]] = 1; }              /* an entry block */
            label = i[1]; b = &B[blocks++]; of[label] = blocks;
            b->label = label; b->body = (uint32_t)(at + 2);
        }
        if (op == 246 || op == 247) { if (!b) goto done; b->merge = (uint32_t)at; }
        if (op >= 249 && op <= 255) { if (!b) goto done; b->term = (uint32_t)at; b = NULL; }
    }
    if (!fn || b || !blocks) goto done;
    /* Constants through the blocks that are reached, until nothing moves. */
    for (int round = 0; ; round++) {
        if (round == 64) goto done;
        p->changed = 0;
        for (b = B; b < B + blocks; b++) if (p->live[b->label]) for (at = b->body; at <= b->term; at += w[at] >> 16) {
            const uint32_t *i = w + at; uint32_t k = i[0] >> 16, op = i[0] & 65535, v = 0;
            if (op == 245) {                                                /* phi */
                int s = 0; uint32_t r = 0;
                if (k < 3 || i[2] >= p->bound) goto done;
                for (uint32_t j = 3; j + 1 < k && s != 2; j += 2) {
                    if (i[j + 1] >= p->bound || !of[i[j + 1]]) goto done;
                    if (!p->live[i[j + 1]] || !sands_prune_edge(p, w + B[of[i[j + 1]] - 1].term, b->label)) continue;
                    int q = sands_prune_value(p, i[j], &v);
                    if (q == 2 || (q == 1 && s == 1 && v != r)) s = 2;
                    else if (q == 1) { s = 1; r = v; }
                }
                sands_prune_set(p, i[2], i[1] < p->bound && p->type[i[1]] ? s : 2, r);
            } else if (sands_prune_folds(op)) {
                if (k < 4 || i[1] >= p->bound || i[2] >= p->bound) goto done;
                int s = p->type[i[1]] ? sands_prune_eval(p, op, i + 3, k - 3, &v) : 2;
                sands_prune_set(p, i[2], s, v);
            } else if (op == 246) {                                         /* a loop keeps its shape */
                sands_prune_mark(p, i[1]); sands_prune_mark(p, i[2]);
            } else if (op == 249) {
                sands_prune_mark(p, i[1]);
            } else if (op == 250) {
                int s = sands_prune_value(p, i[1], &v);
                if (s == 1) sands_prune_mark(p, v ? i[2] : i[3]);
                else if (s == 2) { sands_prune_mark(p, i[2]); sands_prune_mark(p, i[3]); }
            } else if (op == 251) {
                int s = sands_prune_value(p, i[1], &v);
                uint32_t go = i[2];
                for (uint32_t j = 3; s && j + 1 < k; j += 2) {
                    if (s == 2) sands_prune_mark(p, i[j + 1]);
                    else if (i[j] == v) go = i[j + 1];
                }
                if (s) sands_prune_mark(p, go);
            } else if (op != 247 && op != 62 && k >= 3 && i[2] < p->bound && !p->st[i[2]]) {
                p->st[i[2]] = 2; p->changed = 1;                            /* any other result */
            }
        }
        if (!p->changed) break;
    }
    /* A selection whose way is known needs no header, unless something leaves
     * it from within another construct (a `break`): then that would have
     * nowhere to go. Blocks of a construct stand between header and merge. */
    for (b = B; b < B + blocks; b++) {
        uint32_t op = w[b->term] & 65535, v;
        b->live = p->live[b->label];
        if (b->live && (op == 250 || op == 251) && sands_prune_value(p, w[b->term + 1], &v) == 1)
            b->decided = 1, b->keep = b->merge && (w[b->merge] & 65535) == 246;
    }
    for (int again = 1; again;) {
        uint32_t top = 0;
        again = 0;
        for (b = B; b < B + blocks; b++) if (b->live) {
            const uint32_t *i = w + b->term; uint32_t k = i[0] >> 16, op = i[0] & 65535;
            for (uint32_t j = top; j > 0; j--) if (w[B[stack[j - 1]].merge + 1] == b->label) { top = j - 1; break; }
            if (b->merge) stack[top++] = (uint32_t)(b - B);
            for (uint32_t x = 1; x < k && op >= 249 && op <= 251; x++) {
                if ((op == 249 && x > 1) || (op == 250 && (x < 2 || x > 3)) || (op == 251 && (x < 2 || x & 1))) continue;
                if (b->decided && !b->keep && !sands_prune_edge(p, i, i[x])) continue;
                int inside = 0;
                for (uint32_t j = top; j > 0; j--) {
                    SandsBlock *h = &B[stack[j - 1]];
                    if (h == b) continue;                                   /* its own ways */
                    if (w[h->merge + 1] == i[x]) { if (inside && h->decided && !h->keep) h->keep = again = 1; break; }
                    inside |= !h->decided || h->keep;
                }
            }
        }
    }
    /* Labels that the output names: stubs where nothing goes. */
    for (b = B; b < B + blocks; b++) if (b->live) {
        const uint32_t *i = w + b->term; uint32_t k = i[0] >> 16, op = i[0] & 65535;
        int plain = b->decided && !b->keep;
        if (b->merge && !plain) {
            const uint32_t *m = w + b->merge;
            if (m[1] >= p->bound || ((m[0] & 65535) == 246 && m[2] >= p->bound)) goto done;
            stub[m[1]] = held[m[1]] = 1;
            if ((m[0] & 65535) == 246) stub[m[2]] = held[m[2]] = held[b->label] = 1;
        }
        for (uint32_t x = 1; x < k && op >= 249 && op <= 251; x++) {
            if ((op == 249 && x > 1) || (op == 250 && (x < 2 || x > 3)) || (op == 251 && (x < 2 || x & 1))) continue;
            if (i[x] >= p->bound || !of[i[x]]) goto done;
            if (plain && !sands_prune_edge(p, i, i[x])) continue;
            stub[i[x]] = 1; ways[i[x]]++;
            if (plain || op == 249) { b->next = of[i[x]]; break; }
        }
    }
    for (b = B; b < B + blocks; b++) if (b->live) {
        /* A phi with one way in is that value. */
        for (at = b->body; at <= b->term && (w[at] & 65535) == 245; at += w[at] >> 16) {
            const uint32_t *i = w + at; uint32_t k = i[0] >> 16, in = 0, v = 0;
            for (uint32_t j = 3; j + 1 < k; j += 2) {
                SandsBlock *f = &B[of[i[j + 1]] - 1];
                if (f->live && sands_prune_way(p, f, b->label)) { in++; v = i[j]; }
            }
            if (!in || !v || v >= p->bound) goto done;
            if (in == 1) same[i[2]] = v;
        }
        /* A block that only this one goes to is the rest of it. */
        if (b->next) {
            SandsBlock *s = &B[b->next - 1];
            if (ways[s->label] == 1 && !held[s->label] && !(b->merge && !(b->decided && !b->keep))) { s->joined = 1; same[s->label] = b->label; }
            else b->next = 0;
        }
    }
    /* Names and decorations need to know which results stay. */
    for (b = B; b < B + blocks; b++) {
        if ((b->live && !b->joined) || (!b->live && stub[b->label])) kept[b->label] = 1;
        if (b->live) for (at = b->body; at < b->term; at += w[at] >> 16) {
            const uint32_t *i = w + at; uint32_t op = i[0] & 65535;
            if (i[0] >> 16 >= 3 && op != 62 && op != 246 && op != 247 && i[2] < p->bound && !(op == 245 && same[i[2]])) kept[i[2]] = 1;
        }
    }
    for (at = 5; at < n; at += w[at] >> 16) {
        const uint32_t *i = w + at; uint32_t k = i[0] >> 16, op = i[0] & 65535;
        if (at < fn && op >= 19 && op <= 39 && i[1] < p->bound) kept[i[1]] = 1;      /* types */
        if (at < fn && ((op >= 41 && op <= 52) || op == 59 || op == 1) && k >= 3 && i[2] < p->bound) kept[i[2]] = 1;
        if (at < fn && (op == 11 || op == 7) && i[1] < p->bound) kept[i[1]] = 1;     /* extension sets, strings */
        if ((op == 54 || op == 55) && i[2] < p->bound) kept[i[2]] = 1;               /* functions, parameters */
    }
    memcpy(out, w, 20); o = 5;
    for (at = 5; at < fn; at += w[at] >> 16) {
        const uint32_t *i = w + at; uint32_t k = i[0] >> 16, op = i[0] & 65535;
        if ((op == 5 || op == 6 || op == 71 || op == 72) && (i[1] >= p->bound || !kept[i[1]])) continue;
        if (op == 71 && k == 3 && !i[2] && kept[i[1]]++ > 1) continue;              /* RelaxedPrecision, once */
        memcpy(out + o, i, k * 4); o += k;
    }
    b = B;
    for (at = fn; at < n; at += w[at] >> 16) {
        const uint32_t *i = w + at; uint32_t k = i[0] >> 16, op = i[0] & 65535;
        if (op != 248) { if (op == 8 || op == 317) continue; memcpy(out + o, i, k * 4); o += k; continue; }   /* between the functions */
        SandsBlock *c = b++;
        at = c->term;                                                        /* on to what follows this block */
        if (!c->live) {
            if (stub[c->label]) { out[o++] = 0x000200F8; out[o++] = c->label; out[o++] = 0x000100FF; }
            continue;
        }
        if (c->joined) continue;
        out[o++] = 0x000200F8; out[o++] = c->label;
        for (;;) {
            int plain = c->decided && !c->keep;
            for (size_t x = c->body; x <= c->term; x += w[x] >> 16) {
                i = w + x; k = i[0] >> 16; op = i[0] & 65535;
                if (op == 8 || op == 317 || (op == 245 && same[i[2]]) || (plain && x == c->merge)) continue;
                if (x == c->term && c->next) break;
                if (x == c->term && plain) {
                    uint32_t to = 0;
                    for (uint32_t j = 2; j < k && !to; j++) if ((op == 250 || !(j & 1)) && sands_prune_edge(p, i, i[j])) to = i[j];
                    if (!to) goto done;
                    out[o++] = 0x000200F9; out[o++] = to;
                    break;
                }
                uint32_t ids = sands_prune_ids(i, k); size_t head = o;
                if (!ids) goto done;
                for (uint32_t j = 0; j < k; j++) {
                    uint32_t v = i[j];
                    if (op == 245 && j > 2) {                                 /* pairs from word 3: a value, its block */
                        SandsBlock *f = &B[of[i[j + (j & 1)]] - 1];
                        if (!f->live || !sands_prune_way(p, f, c->label)) continue;
                    }
                    if (j && (ids >> (j > 31 ? 31 : j - 1) & 1))
                        for (int hop = 0; v < p->bound && same[v]; v = same[v]) if (++hop > 100000) goto done;
                    out[o++] = v;
                }
                if (op == 245) out[head] = (uint32_t)(o - head) << 16 | 245;
            }
            if (!c->next) break;
            c = &B[c->next - 1];
        }
    }
    ok = 1;
done:
    free(p->val); free(p->st); free(p->type); free(p->live); free(of); free(same); free(ways);
    free(stub); free(kept); free(held); free(B); free(stack);
    if (!ok) { free(out); return NULL; }
    *out_n = o;
    return out;
}
#endif
