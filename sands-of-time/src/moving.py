"""Where moving.h goes in the port's sources: direct_h, direct_inc and native
take and return the text of nv2a_direct.h, nv2a_direct.inc and
nv2a_hw_native.inc. SANDS_MOVING=0 in the game turns it off."""


def once(text, old, new):
    assert text.count(old) == 1, (text.count(old), old)
    return text.replace(old, new)


def direct_h(text):
    text = once(text, '#include "writetrack.h"\n', '#include "writetrack.h"\n#include "moving.h"\n')
    text = once(text, '    uint32_t changes;\n', '    uint32_t changes, stride;\n    SandsPlaces *places;      /* Sands: of a list whose vertices change (moving.h) */\n'
                '    struct NvDirectResident *other; /* Sands: the same list as other programs read it, the last used first */\n')
    return once(text, 'typedef struct {\n    ResotGeometryKey key;     /* layout,', 'typedef struct NvDirectResident {\n    ResotGeometryKey key;     /* layout,')


def direct_inc(text):
    for draw in ('r->draws[i].draw', 'r->draw'):
        text = once(text, f'        free({draw}.resident.source);', f'        sands_variants_free(&{draw}.resident); free({draw}.resident.source);')

    at = text.index('\nstatic ') + 1
    return text[:at] + FREE + text[at:]


MOVING_ON = '''static int sands_moving_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("SANDS_MOVING"); on = !(e && *e == '0'); }
    return on;
}
'''

FREE = '''/* moving.py: what a record's draw holds besides its own copy. */
static void sands_variants_free(NvDirectResident *r)
{
    for (NvDirectResident *v = r->other, *next; v; v = next) {
        next = v->other;
        s_direct_source_bytes -= v->bytes;
        free(v->places); free(v->source); free(v);
    }
    free(r->places);
    r->other = NULL; r->places = NULL;
}
'''

READY = MOVING_ON + '''/* A list is often drawn by several programs in a frame, which read its
 * vertices in different layouts. With one copy each of them threw out what the
 * one before had stored: whole rooms went up again in every frame. The copy
 * for this key comes to the front; the one used longest ago gives way. */
enum { SANDS_VARIANTS = 3 };
static void sands_variant(NvDirectResident *r,const ResotGeometryKey *key)
{
    NvDirectResident **at=&r->other,*v,hold;
    unsigned n=0;
    if(!r->source || !memcmp(&r->key,key,sizeof *key) || !sands_moving_on()) return;
    while(*at && memcmp(&(*at)->key,key,sizeof *key)) {
        if(++n>=SANDS_VARIANTS && !(*at)->other) break;
        at=&(*at)->other;
    }
    if((v=*at)!=NULL) *at=v->other;
    else if(!(v=(NvDirectResident *)calloc(1,sizeof *v))) return;
    hold=*r; *r=*v; *v=hold;
    SANDS_KEEP
    r->other=v; v->other=hold.other;
}
/* moving.h: this list has a place of its own that nothing in flight reads. */
static int ng_resident_staging(uint32_t bytes)
{
    if(s_ng.res_upload_count==NG_RES_UPLOADS) ng_flush_draws();
    if(s_ng.res_upload_bytes+bytes>s_ng.res_upload_cap) {
        uint32_t cap=s_ng.res_upload_cap?s_ng.res_upload_cap:(1u<<20);
        while(cap<s_ng.res_upload_bytes+bytes) cap*=2;
        s_ng.res_upload=(uint8_t *)realloc(s_ng.res_upload,cap);
        if(!s_ng.res_upload) ng_fail("resident staging");
        s_ng.res_upload_cap=cap;
    }
    return 1;
}
static int ng_resident_place(NvDirectResident *r,uint32_t bytes,uint32_t stride)
{
    if(r->places) r->places->pick=0;
    if(!r->places || !r->source || r->generation!=s_ng.res_generation || !sands_moving_on()) return 0;
    if(!sands_place_pick(r->places,s_ng.res_generation,s_hw.frame,r->vertices*stride,r->indices*2,stride)) return 0;
    return ng_resident_staging(bytes);
}
'''


def native(text):
    a = "/* RE-SoT: room for one draw's converted geometry; on overflow everything stored\n"
    # What belongs to the list and not to the copy stays in front (fast.py of the sequels).
    keep = 'r->order=v->order; r->seen=v->seen; v->order=NULL; v->seen=0;' if 'resident.order' in text else ''
    text = once(text, a, READY.replace('    SANDS_KEEP\n', f'    {keep}\n' if keep else '') + a)
    text = once(text, '        if(ng_resident_valid(&check,&direct->resident,&resident_key)) {\n',
                '        sands_variant(&direct->resident,&resident_key);\n        if(ng_resident_valid(&check,&direct->resident,&resident_key)) {\n')
    text = once(text, 'direct->resident.changes=0; /* RE-SoT: only consecutive changes count. */',
                'direct->resident.changes=0; /* RE-SoT: only consecutive changes count. */\n'
                '            if(direct->resident.places) direct->resident.places->now.frame=s_hw.frame;')
    old = '        } else if(ng_resident_reserve((direct->hi-direct->lo<n?direct->hi-direct->lo+1u:n)*stride,n*6,stride)) {\n'
    text = once(text, old, '        } else if(ng_resident_place(&direct->resident,(direct->hi-direct->lo<n?direct->hi-direct->lo+1u:n)*stride+n*6,stride) ||\n'
                           '                  ng_resident_reserve((direct->hi-direct->lo<n?direct->hi-direct->lo+1u:n)*stride,n*6,stride)) {\n')
    # The store: where the vertices go, and what the list leaves behind.
    text = once(text, '    uint32_t bytes=0;\n    NgResidentUpload *u=&s_ng.res_uploads[s_ng.res_upload_count];\n',
                '    uint32_t bytes=0;\n    NgResidentUpload *u=&s_ng.res_uploads[s_ng.res_upload_count];\n'
                '    const int moved=r->source && r->generation==s_ng.res_generation && sands_moving_on(), own=r->places && r->places->pick;\n'
                '    if(own && (nv*stride>r->places->old[r->places->pick-1].vertex_room || ni*2>r->places->old[r->places->pick-1].index_room)) {\n'
                '        r->places->pick=0; return 0;    /* nothing was reserved in the buffer */\n'
                '    }\n')
    text = once(text, '    r->vertex_offset=s_ng.res_vertex_used; r->index_offset=s_ng.res_index_used;\n',
                '    SandsPlace at={s_ng.res_vertex_used,nv*stride,s_ng.res_index_used,(ni*2+3)&~3u,s_hw.frame};\n'
                '    if(moved && !r->places && (r->places=(SandsPlaces *)calloc(1,sizeof *r->places))!=NULL) {\n'
                '        r->places->generation=s_ng.res_generation;\n'
                '        r->places->now=(SandsPlace){r->vertex_offset,r->vertices*r->stride,r->index_offset,(r->indices*2+3)&~3u,s_hw.frame};\n'
                '    }\n'
                '    if(r->places) at=sands_place_move(r->places,s_ng.res_generation,s_hw.frame,at);\n'
                '    r->vertex_offset=at.vertex_at; r->index_offset=at.index_at; r->stride=stride;\n')
    return once(text, '    s_ng.res_vertex_used+=nv*stride;\n    s_ng.res_index_used+=(ni*2+3)&~3u;\n',
                '    if(!own) {\n        s_ng.res_vertex_used+=nv*stride;\n        s_ng.res_index_used+=(ni*2+3)&~3u;\n    }\n')


FILES = {'nv2a_direct.h': direct_h, 'nv2a_direct.inc': direct_inc, 'nv2a_hw_native.inc': native}
