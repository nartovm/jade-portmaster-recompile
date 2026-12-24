/* A queue flush handed to the encoder thread (encoder.inc). Included by the
 * native renderer after its draw and upload types.
 *
 * The executor records guest draws into one of four buffer sets; a flush
 * hands the filled set over as an NgBatch and the executor goes on decoding
 * into the next set while the encoder thread turns the batch into Vulkan
 * commands. Everything else that records into the command buffer, builds a
 * pipeline or releases a GPU object waits for the encoder first (ng_join).
 * Texture uploads join the queue too (SandsUpload). */

/* A full clear waiting for its target's first pass in this batch. The flush
 * takes it from the surface or depth image at hand-over, so that a clear the
 * executor records afterwards stays behind this batch's draws. */
typedef struct {
    SDL_GPUTexture *texture;
    int depth;               /* 0: colour; else depth/stencil, mask as NgDepth's */
    uint32_t mask;
    SDL_FColor color;
    float clear_depth;
    Uint8 clear_stencil;
    int used;
} SandsClear;

enum { SANDS_BATCH_CLEARS = HW_MAX_SURFACES + HW_MAX_DEPTHS };

/* A texture upload in queue order (ng_upload_cycle): it is recorded before
 * the draws of the batch that carries it, where the executor used to record
 * it at once. The batch owns the decoded allocation or a copy of borrowed pixels. */
typedef struct {
    SDL_GPUTexture *image;
    uint32_t *pixels;
    uint32_t w, h, layers, bpp;
    int mips, cycle;
} SandsUpload;

typedef struct {
    NgDraw *queued;
    uint8_t *queued_vertices, *queued_indices;
    float (*cpool)[NV2A_VSH_CONSTANTS][4];
    uint32_t (*ppool)[NV2A_VSH_SLOTS][4];
    uint32_t queued_count, queued_bytes, queued_index_bytes;
    uint32_t vertex_offset, index_offset;  /* ring positions this batch uploads to */
    uint32_t vis_event_count;
    NgVisEvent vis_events[NG_VIS_EVENTS];
    uint8_t *res_upload;
    uint32_t res_upload_bytes, res_upload_count;
    NgResidentUpload res_uploads[NG_RES_UPLOADS];
    uint32_t nclears;
    SandsClear clears[SANDS_BATCH_CLEARS];
    /* After the draws: the frame snapshot (ng_compose) and its presentation
     * (ng_present), in this order, when the frame ends with this batch. */
    SDL_GPUTexture *copy_from, *copy_to;
    uint32_t copy_w, copy_h;
    SDL_GPUTexture *present_from, *present_meter;
    int vis_kick;            /* Sands: submit encoded queries after this batch */
    int frame_end;           /* the frame's last batch (sands_compose_async) */
    SDL_GPUTexture *late_front; /* its picture, shown as it is on a screen of its size (late_pass.inc) */
    int frame_start;         /* the first batch after a frame end */
    uint32_t hid_frame, hid_draw; /* a scene ends in it: its depth map is wanted (hidden.inc) */
    SDL_GPUTexture *hid_depth;
    /* Before the draws: texture uploads made since the previous batch. */
    SandsUpload *uploads;
    uint32_t nuploads;
} NgBatch;

static void sands_upload_owned(SDL_GPUTexture *image, uint32_t *pixels, uint32_t w,
                               uint32_t h, uint32_t layers, int mips, int cycle, uint32_t bpp);
static int sands_async_vis(void);
static int sands_encoder_is_self(void);
static int sands_encoder_busy(void);
static void sands_vis_kick_async(void);
static void ng_visibility_poll(void);

static void ng_join(void);
static int sands_queue_touches(SDL_GPUTexture *a, SDL_GPUTexture *b);
static int sands_queue_renders_to(SDL_GPUTexture *color);
static void sands_uploads_now(void);
static void ng_flush_draws_async(void);
static void sands_encoder_forget(void);
static void sands_late_settle(void);
static void sands_snapshot_before_write(void);
static void ng_resident_flush_batch(NgBatch *b);
static int sands_ring_write(const NgBatch *b);
static void sands_hid_handoff(NgBatch *b);
static void sands_hid_queued(void);
static void ng_take_clears_batch(NgBatch *b, SDL_GPUColorTargetInfo *ct, SDL_GPUDepthStencilTargetInfo *ds);
static void sands_batch_leftover_clears(NgBatch *b);
static void sands_blit(SDL_GPUTexture *meter, SDL_GPUTexture *target_image, SDL_GPUTextureFormat format,
                       SDL_GPUTexture *image, const SDL_GPUViewport *vp, const SDL_Rect *sc,
                       int shader, uint32_t mask, const float *solid, int clear);

/* A GPU object may be named by a batch still being encoded, or a texture by
 * an upload not recorded yet. */
#define SDL_ReleaseGPUTexture(d, x) (ng_join(), sands_late_settle(), sands_uploads_now(), sands_dt_forget(x), (SDL_ReleaseGPUTexture)(d, x))
#define SDL_ReleaseGPUBuffer(d, x) (ng_join(), sands_late_settle(), (SDL_ReleaseGPUBuffer)(d, x))
#define SDL_ReleaseGPUTransferBuffer(d, x) (ng_join(), (SDL_ReleaseGPUTransferBuffer)(d, x))
#define SDL_ReleaseGPUSampler(d, x) (ng_join(), sands_late_settle(), (SDL_ReleaseGPUSampler)(d, x))
#define SDL_ReleaseGPUGraphicsPipeline(d, x) (ng_join(), sands_late_settle(), (SDL_ReleaseGPUGraphicsPipeline)(d, x))
#define SDL_ReleaseGPUShader(d, x) (ng_join(), (SDL_ReleaseGPUShader)(d, x))
