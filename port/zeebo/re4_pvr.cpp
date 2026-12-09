// kos3ds: the PowerVR2 as the game sees it. Registers are an array, texture memory is RAM, and the Tile
// Accelerator is a RAM capture of the command stream (headers + vertices, as the SH-4 sends them through the
// store queues or pvr_prim). pvr_scene_finish() draws it synchronously with GLES10.
#include "re4_memory.h"
#include "re4_renderer.h"
#include "re4_pvr.h"
#include "re4_config.h"
#include <dc/pvr.h>
#include <dc/sq.h>
#include <dc/video.h>
#include <kos/thread.h>
#include <string.h>
#include <stdlib.h>
#include <malloc.h>
extern "C" {
#include "pvr_internal.h"
}

#include <kos/genwait.h>
#include "re4_scene.h"
#include <stdarg.h>
#include <stdio.h>

static void re4dc_log(const char* fmt, ...) {char b[256];va_list a;va_start(a,fmt);vsnprintf(b,sizeof b,fmt,a);va_end(a);Re4Zeebo_Log(b);}
static uint64_t k3ds_us(){return timer_us_gettime64();}

extern "C" {
volatile uint32_t re4dc_pvr_regs[0x2000 / 4];
uint8_t* re4dc_pvr_vram;
volatile pvr_state_t pvr_state;
}

namespace {
constexpr uint32_t kVramSize = RE4_ZEEBO_VRAM_BYTES;
static_assert(kVramSize>=4u*1024u*1024u && !(kVramSize&(kVramSize-1)), "VRAM backing must be a power of two, >=4 MiB");
constexpr size_t kCapture = 1280u << 10;        // one scene's TA stream (play peaks ~0.7 MiB; the staging window needs as much again)

Scene g_scene[1];
int g_fill = 0;                                 // the scene the game is writing
volatile int g_ready_index = -1;                // a finished scene waiting for the renderer
volatile int g_drawing = -1;                    // the scene the renderer is converting
volatile uint32_t g_frames_drawn;
uint8_t* g_cur;                                 // TA write cursor (inside g_scene[g_fill].data)
uint8_t* g_end;                                 // end of the published stream
bool g_overflow_logged;
// Synchronous capture/draw: all PVR work stays on the game fiber.
//           // unlocked: usable from static constructors, before main
int g_open_list = -1;
float g_bg[3];

// VRAM writes: one generation per 4 KiB page, so the renderer knows a decoded texture is stale.
constexpr unsigned kPageShift = 12;
volatile uint32_t g_page_gen[kVramSize >> kPageShift];

// Store-queue writes to the TA land in a staging window, and each sq_flush() appends that 32-byte burst to the
// capture, as the console's TA FIFO takes bursts in flush order whatever address they were written at. Writers
// keep their own sq pointers (a world batch holds one across parts while the clipper submits through pvr_prim):
// writing straight into the capture let a stale pointer overwrite what was appended since.
constexpr size_t kStaging = kCapture + (64u << 10);
uint8_t* g_staging;
inline bool in_staging(const void* p) {
    const uintptr_t b = uintptr_t(p),a=uintptr_t(g_staging);
    return g_staging && b>=a && b-a<kStaging;
}
}  // namespace

extern "C" {

// ------------------------------------------------------------------------------------------------ VRAM
void k3ds_vram_written(const void* p, size_t bytes) {
    const uintptr_t a = uintptr_t(p) - uintptr_t(re4dc_pvr_vram);
    if (a >= kVramSize || !bytes) return;
    uintptr_t e = a + bytes;
    if (e > kVramSize) e = kVramSize;
    for (uintptr_t pg = a >> kPageShift; pg <= (e - 1) >> kPageShift; ++pg) ++g_page_gen[pg];
}
uint32_t k3ds_vram_gen(uint32_t offset, uint32_t bytes) {
    uint32_t h = 0;
    if (offset >= kVramSize) return 0;
    uint32_t e = offset + bytes;
    if (e > kVramSize) e = kVramSize;
    for (uint32_t pg = offset >> kPageShift; pg <= (e - 1) >> kPageShift; ++pg) h = h * 31u + g_page_gen[pg];
    return h;
}

void k3ds_pvr_boot(void) {
    re4dc_pvr_vram=static_cast<uint8_t*>(Re4Memory_Alloc(kVramSize,32));
    g_scene[0].data=static_cast<uint8_t*>(Re4Memory_Alloc(kCapture,32));
    g_staging=static_cast<uint8_t*>(Re4Memory_Alloc(kStaging,32));
    if(!re4dc_pvr_vram||!g_scene[0].data||!g_staging) {
        Re4PVR_Shutdown();Re4Engine_Fail("PVR: insufficient RAM for virtual VRAM/capture");
    }
    memset(re4dc_pvr_vram,0,kVramSize);g_cur=g_end=g_scene[0].data;
    re4dc_log("PVR: %u MiB virtual VRAM, one %u KiB scene, %u KiB SQ staging; TA banks already in CPU capture",unsigned(kVramSize>>20),unsigned(kCapture/1024),unsigned(kStaging/1024));
}

// ------------------------------------------------------------------------------------------------ YUV converter
// The TA's YUV converter (0x10800000): YUV420 macroblocks (U 8x8, V 8x8, then Y as four 8x8 blocks, 384 bytes)
// arrive in 32-byte store-queue bursts and leave as a YUV422 texture (U Y0 V Y1 per texel pair, rows of
// (cfg width + 1) * 16 texels) at PVR_YUV_ADDR. PVR_YUV_STAT counts the macroblocks written.
namespace {
uint32_t g_yuv_sq[16] __attribute__((aligned(32)));   // the two store-queue halves the game alternates
uint8_t g_yuv_mb[384];
unsigned g_yuv_fill, g_yuv_count;

void yuv_macroblock() {
    const uint32_t addr = re4dc_pvr_regs[PVR_YUV_ADDR / 4] & (kVramSize-1);
    const uint32_t cfg = re4dc_pvr_regs[PVR_YUV_CFG / 4];
    const unsigned tw = (cfg & 0x3f) + 1, th = ((cfg >> 8) & 0x3f) + 1;
    const unsigned n = g_yuv_count;
    if (n >= tw * th) return;
    const unsigned mx = n % tw, my = n / tw, stride = tw * 16 * 2;
    if(uint64_t(addr)+uint64_t(tw)*th*512>kVramSize)return;
    const uint8_t* u = g_yuv_mb;
    const uint8_t* v = g_yuv_mb + 64;
    const uint8_t* y = g_yuv_mb + 128;
    uint8_t* base = re4dc_pvr_vram + addr + my * 16 * stride + mx * 16 * 2;
    for (unsigned r = 0; r < 16; ++r) {
        uint8_t* o = base + r * stride;
        for (unsigned c = 0; c < 16; c += 2) {
            const unsigned blk = (r >> 3) * 2 + (c >> 3);
            const uint8_t* yb = y + blk * 64 + (r & 7) * 8 + (c & 7);
            const unsigned ci = (r >> 1) * 8 + (c >> 1);
            o[c * 2 + 0] = u[ci];
            o[c * 2 + 1] = yb[0];
            o[c * 2 + 2] = v[ci];
            o[c * 2 + 3] = yb[1];
        }
    }
    k3ds_vram_written(base, 15 * stride + 32);
    re4dc_pvr_regs[PVR_YUV_STAT / 4] = ++g_yuv_count;
}
void yuv_burst(const void* src) {
    memcpy(g_yuv_mb + g_yuv_fill, src, 32);
    g_yuv_fill += 32;
    if (g_yuv_fill == sizeof g_yuv_mb) { yuv_macroblock(); g_yuv_fill = 0; }
}
}  // namespace

// ------------------------------------------------------------------------------------------------ store queues
uint32_t* sq_lock(void* dest) {
    const uintptr_t d = uintptr_t(dest);
    if ((d & 0xff000000u) == 0x10000000u) {
        if ((d & 0x00800000u)) {   // a new picture: PVR_YUV_ADDR / PVR_YUV_CFG were just written
            g_yuv_fill = g_yuv_count = 0;
            re4dc_pvr_regs[PVR_YUV_STAT / 4] = 0;
            return g_yuv_sq;
        }
        return reinterpret_cast<uint32_t*>(g_staging + (g_cur - g_scene[g_fill].data));
    }
    return static_cast<uint32_t*>(dest);       // texture memory: plain RAM, written in place
}
void sq_unlock(void) {}
void sq_wait(void) {}
void re4dc_sq_flush(void* src) {
    uint8_t* p = static_cast<uint8_t*>(src);
    if (p >= reinterpret_cast<uint8_t*>(g_yuv_sq) && p < reinterpret_cast<uint8_t*>(g_yuv_sq + 16)) {
        yuv_burst(p);
        return;
    }
    if (in_staging(p)) {
        p = reinterpret_cast<uint8_t*>(uintptr_t(p) & ~uintptr_t(31));
        if (p + 32 > g_staging + kStaging) return;
        if (g_cur + 32 <= g_scene[g_fill].data + kCapture) { memcpy(g_cur, p, 32); g_cur += 32; }
        else if (!g_overflow_logged) { re4dc_log("pvr: TA capture full (%u KiB)\n", unsigned(kCapture >> 10)); g_overflow_logged = true; }
    } else {
        k3ds_vram_written(src, 32);
    }
}
void* sq_cpy(void* dest, const void* src, size_t n) {
    const uintptr_t d = uintptr_t(dest);
    if ((d & 0xff000000u) == 0x10000000u) {
        if (g_cur + n <= g_scene[g_fill].data + kCapture) { memcpy(g_cur, src, n); g_cur += n; }
        return dest;
    }
    if (in_staging(dest)) {   // a store-queue window pointer (re4dc_ta_put): the bursts go to the TA in order
        if (g_cur + n <= g_scene[g_fill].data + kCapture) { memcpy(g_cur, src, n); g_cur += n; }
        else if (!g_overflow_logged) { re4dc_log("pvr: TA capture full (%u KiB)\n", unsigned(kCapture >> 10)); g_overflow_logged = true; }
        return dest;
    }
    memcpy(dest, src, n);
    k3ds_vram_written(dest, n);
    return dest;
}
void* sq_fast_cpy(void* dest, const void* src, size_t n) { return sq_cpy(dest, src, n * 32); }
void* sq_set(void* s, uint32_t c, size_t n) { memset(s, int(c), n); k3ds_vram_written(s, n); return s; }
void* sq_set16(void* s, uint32_t c, size_t n) {
    uint16_t* p = static_cast<uint16_t*>(s);
    for (size_t i = 0; i < n / 2; ++i) p[i] = uint16_t(c);
    k3ds_vram_written(s, n);
    return s;
}
void* sq_set32(void* s, uint32_t c, size_t n) {
    uint32_t* p = static_cast<uint32_t*>(s);
    for (size_t i = 0; i < n / 4; ++i) p[i] = c;
    k3ds_vram_written(s, n);
    return s;
}
void sq_clr(void* dest, size_t n) { sq_set32(dest, 0, n); }

// ------------------------------------------------------------------------------------------------ init
int pvr_init(const pvr_init_params_t* params) {
    if (!params) return -1;
    if (!re4dc_pvr_vram) k3ds_pvr_boot();
    memset(const_cast<pvr_state_t*>(&pvr_state), 0, sizeof pvr_state);
    pvr_state.valid = 1;
    pvr_state.w = vid_mode && vid_mode->width ? vid_mode->width : 640;
    pvr_state.h = vid_mode && vid_mode->height ? vid_mode->height : 480;
    pvr_state.tw = pvr_state.w / 32;
    pvr_state.th = pvr_state.h / 32;
    pvr_state.vbuf_doublebuf = !params->vbuf_doublebuf_disabled;
    pvr_state.fsaa = params->fsaa_enabled;
    for (int i = 0; i < PVR_OPB_COUNT; ++i) {
        pvr_state.opb_size[i] = params->opb_sizes[i];
        if (params->opb_sizes[i]) pvr_state.lists_enabled |= 1u << i;
    }
    pvr_state.dma_mode = 0;
    // GLES consumes CPU TA capture/SQ buffers, not physical Dreamcast vertex,
    // OPB or tile-matrix banks. Keep logical capacity metadata; reserve VRAM
    // only for the two readable legacy framebuffers and real textures.
    const uint32_t fb = uint32_t(pvr_state.w) * uint32_t(pvr_state.h) * 2;
    uint32_t at = 0;
    for (int i = 0; i < 2; ++i) {
        pvr_state.frame_buffers[i].frame = at;
        pvr_state.frame_buffers[i].frame_size = fb;
        at += fb;
    }
    for (uint32_t i = 0; i < 2; ++i) {
        pvr_state.ta_buffers[i].vertex = at;
        pvr_state.ta_buffers[i].vertex_size = params->vertex_buf_size;
        // This bank is captured in g_scene/g_staging, never in texture VRAM.
    }
    pvr_state.texture_base = (at + 0xfff) & ~0xfffu;
    if(pvr_state.texture_base>=kVramSize)return -1;
    re4dc_log("pvr: %dx%d, lists %02lx, texture RAM from %lu KiB (%lu KiB free)\n", pvr_state.w, pvr_state.h,
              (unsigned long)pvr_state.lists_enabled, (unsigned long)(pvr_state.texture_base >> 10),
              (unsigned long)((kVramSize - pvr_state.texture_base) >> 10));
    PVR_SET(PVR_PT_ALPHA_REF, 0xff);
    PVR_SET(PVR_FB_ADDR, pvr_state.frame_buffers[0].frame);
    pvr_mem_initialize(reinterpret_cast<pvr_ptr_t>(PVR_RAM_INT_BASE + pvr_state.texture_base), kVramSize - pvr_state.texture_base);
    pvr_mem_reset();
    return 0;
}
int pvr_init_defaults(void) {
    pvr_init_params_t p = {};
    p.opb_sizes[PVR_LIST_OP_POLY] = PVR_BINSIZE_16;
    p.opb_sizes[PVR_LIST_TR_POLY] = PVR_BINSIZE_16;
    p.vertex_buf_size = 512 * 1024;
    return pvr_init(&p);
}
int pvr_shutdown(void) { Re4PVR_Shutdown(); return 0; }
uint64_t g_perf_wait_us, g_perf_render_us;   // perf line: the game waiting for the renderer / the renderer's work
void k3ds_perf_take(uint32_t* wait_us, uint32_t* render_us) {
    *wait_us = uint32_t(g_perf_wait_us); *render_us = uint32_t(g_perf_render_us);
    g_perf_wait_us = g_perf_render_us = 0;
}
uint32_t k3ds_frame_count(void) { return uint32_t(pvr_state.frame_count); }

// ------------------------------------------------------------------------------------------------ scenes
void pvr_scene_begin(void) {
    Scene& s = g_scene[g_fill];
    g_cur = g_end = s.data;
    g_overflow_logged = false;
    // KOS: the TA counts as busy from the first list_begin (pvr_start_ta_rendering) until the render starts.
    pvr_state.ta_checked_ready = 0;
    pvr_state.lists_closed = 0;
    pvr_state.list_reg_open = pvr_list_t(-1);
    pvr_state.reg_start_time = k3ds_us() * 1000ULL;
    g_open_list = -1;
}


int pvr_list_begin(pvr_list_t list) {
    if (g_open_list >= 0 && g_open_list != int(list)) pvr_list_finish();
    g_open_list = int(list);
    pvr_state.list_reg_open = list;
    if (!pvr_state.ta_checked_ready) {
        pvr_state.ta_checked_ready = 1;
        pvr_state.ta_busy = 1;
    }
    (void)0;
    return 0;
}
int pvr_list_finish(void) {
    if (g_open_list < 0) return -1;
    if (g_cur + 32 <= g_scene[g_fill].data + kCapture) {
        memset(g_cur, 0, 32);                        // end of list: parameter control word type 0
        g_cur += 32;
    }
    pvr_state.lists_transferred |= 1u << g_open_list;
    pvr_state.lists_closed |= 1u << g_open_list;
    g_open_list = -1;
    pvr_state.list_reg_open = pvr_list_t(-1);
    return 0;
}
int pvr_prim(const void* data, size_t size) {
    if (g_cur + size > g_scene[g_fill].data + kCapture) {
        if (!g_overflow_logged) { re4dc_log("pvr: TA capture full (%u KiB)\n", unsigned(kCapture >> 10)); g_overflow_logged = true; }
        return -1;
    }
    memcpy(g_cur, data, size);
    g_cur += size;
    return 0;
}
int pvr_list_prim(pvr_list_t, const void* data, size_t size) { return pvr_prim(data, size); }
void* pvr_vertbuf_tail(pvr_list_t) { return g_cur; }
void pvr_vertbuf_written(pvr_list_t, size_t amt) { if(amt<=size_t(g_scene[0].data+kCapture-g_cur))g_cur+=amt;else Re4Engine_Fail("PVR: direct TA buffer overflow"); }

// The renderer takes a finished scene; the game may then fill the other one. A second finish while the renderer
// still holds the first waits for it (the console's TA would equally wait for the ISP).
int pvr_scene_finish(void) {
    if (g_open_list >= 0) pvr_list_finish();
    Scene& s = g_scene[g_fill];
    s.bytes = size_t(g_cur - s.data);
    s.w = pvr_state.w; s.h = pvr_state.h;
    s.bg[0] = g_bg[0]; s.bg[1] = g_bg[1]; s.bg[2] = g_bg[2];
    s.pal_format = PVR_GET(PVR_PALETTE_CFG);
    s.pt_alpha_ref = PVR_GET(PVR_PT_ALPHA_REF) & 0xff;
    memcpy(s.palette, (const void*)&re4dc_pvr_regs[0x1000 / 4], sizeof s.palette);
    s.fog_color = PVR_GET(PVR_FOG_TABLE_COLOR);
    s.fog_density = PVR_GET(PVR_FOG_DENSITY);
    for (int i = 0; i < 128; ++i) s.fog_table[i] = re4dc_pvr_regs[(0x200 / 4) + i];
    s.frame = uint32_t(pvr_state.frame_count);
    pvr_state.vtx_buf_used = s.bytes;
    if (s.bytes > pvr_state.vtx_buf_used_max) pvr_state.vtx_buf_used_max = s.bytes;
    pvr_state.lists_transferred=0;pvr_state.ta_busy=0;
    pvr_state.render_busy=1;pvr_state.render_completed=0;
    genwait_wake_all((void*)&pvr_state.ta_busy);
    const uint64_t t0=k3ds_us();
    if(!pvr_state.frame_count)re4dc_log("PVR: first scene submitted, %lu bytes; entering GLES",(unsigned long)s.bytes);
    const int result=Re4Renderer_Draw(&s);
    g_perf_render_us+=k3ds_us()-t0;
    pvr_state.render_busy=0;pvr_state.render_completed=1;
    pvr_state.rnd_last_len=(k3ds_us()-t0)*1000;
    ++pvr_state.frame_count;
    genwait_wake_all((void*)&pvr_state.render_busy);
    g_cur=g_end=s.data;
    if(result)Re4Engine_Fail("PVR: GLES scene rendering failed");
    thd_pass();
    return result;
}
int pvr_check_ready(void){return 0;}
int pvr_wait_ready(void){thd_pass();return 0;}
int pvr_wait_render_done(void){return 0;}

// The patched KOS present API (manual flip / async present): the renderer shows each frame as it finishes.
int pvr_set_manual_flip(bool) { return 0; }
int pvr_present_async(bool) { return 0; }
int pvr_present_pending(void) { return 0; }
int pvr_present_wait(void) { return 0; }
int pvr_resolve_frame(bool) { return 0; }
int pvr_set_vbuf_doublebuf(bool enabled) { pvr_state.vbuf_doublebuf = enabled; return 0; }
static bool g_presort;
void pvr_set_presort_mode(bool presort) { g_presort = presort; }
void pvr_begin_queued_render(void) {}
void pvr_sync_stats(int) {}
void pvr_sync_view(void) {}
void pvr_sync_reg_buffer(void) {}

// ------------------------------------------------------------------------------------------------ misc (KOS pvr_misc.c)
void pvr_set_bg_color(float r, float g, float b) {
    g_bg[0] = r; g_bg[1] = g; g_bg[2] = b;
    pvr_state.bg_color = (0xffu << 24) | (uint32_t(r * 255.0f) << 16) | (uint32_t(g * 255.0f) << 8) | uint32_t(b * 255.0f);
}
void pvr_set_shadow_scale(bool enable, float scale_value) {
    PVR_SET(PVR_CHEAP_SHADOW, (enable ? 0x100u : 0u) | (uint32_t(scale_value * 255.0f) & 0xff));
}
void pvr_set_zclip(float zc) { pvr_state.zclip = zc; }
int pvr_get_vbl_count(void) { return int(pvr_state.vbl_count); }
int pvr_get_stats(pvr_stats_t* stat) {
    if (!stat) return -1;
    stat->frame_last_time = pvr_state.frame_last_len / 1000000ULL;
    stat->reg_last_time = pvr_state.reg_last_len / 1000000ULL;
    stat->rnd_last_time = pvr_state.rnd_last_len / 1000000ULL;
    stat->buf_last_time = 0;
    stat->frame_rate = pvr_state.frame_last_len ? 1e9f / float(pvr_state.frame_last_len) : 0.0f;
    stat->vtx_buffer_used = pvr_state.vtx_buf_used;
    stat->vtx_buffer_used_max = pvr_state.vtx_buf_used_max;
    stat->frame_count = pvr_state.frame_count;
    stat->vbl_count = pvr_state.vbl_count;
    return 0;
}
int pvr_vertex_dma_enabled(void) { return 0; }
static pvr_ptr_t frame_buffer(bool back) {
    const int v = pvr_state.view_target ^ (back ? 1 : 0);
    return reinterpret_cast<pvr_ptr_t>(PVR_RAM_BASE + pvr_state.frame_buffers[v].frame);
}
pvr_ptr_t pvr_get_front_buffer(void) { return frame_buffer(false); }
pvr_ptr_t pvr_get_back_buffer(void) { return frame_buffer(true); }
int pvr_set_vertical_scale(float) { return 0; }
void pvr_blank_polyhdr(int) {}

// ------------------------------------------------------------------------------------------------ video
static vid_mode_t g_vid = {};
vid_mode_t* vid_mode = &g_vid;
void vid_set_mode(int dm, vid_pixel_mode_t pm) {
    g_vid.generic = dm;
    g_vid.width = (dm == DM_320x240 || dm == DM_320x240_VGA || dm == DM_320x240_NTSC) ? 320 : 640;
    g_vid.height = g_vid.width == 320 ? 240 : 480;
    g_vid.pm = pm;
    g_vid.fb_count = 1;
}
void vid_set_mode_ex(vid_mode_t* mode) { if (mode) { g_vid = *mode; } }
uint32_t vid_border_color(uint8_t r, uint8_t g, uint8_t b) { (void)r; (void)g; (void)b; return 0; }
void vid_set_start(uint32_t) {}
void vid_flip(int32_t) {}
void vid_clear(uint8_t, uint8_t, uint8_t) {}
void vid_empty(void) {}
void vid_waitvbl(void) { const uint32_t v = pvr_state.vbl_count; while (pvr_state.vbl_count == v) thd_sleep(1); }
int8_t vid_check_cable(void) { return CT_VGA; }  // VGA: progressive 640x480
void vid_init(int, vid_pixel_mode_t) {}
void vid_shutdown(void) {}

}  // extern "C"

extern "C" void Re4PVR_Shutdown(void) {
    Re4Memory_Free(g_scene[0].data);g_scene[0].data=0;
    Re4Memory_Free(g_staging);g_staging=0;
    Re4Memory_Free(re4dc_pvr_vram);re4dc_pvr_vram=0;
    g_cur=g_end=0;g_fill=0;g_open_list=-1;
    memset((void*)&pvr_state,0,sizeof pvr_state);
    memset((void*)g_page_gen,0,sizeof g_page_gen);
}
// Bootstrap-only weak allocator. The linked engine supplies its established
// vram_pages.cpp allocator, which owns real game texture allocations.
// Descriptors stay outside game texture bytes; all returned addresses are 32-aligned.
namespace {
struct VBlock {uintptr_t base;size_t bytes;};
VBlock blocks[1024];uintptr_t texture_base;size_t texture_capacity;
}
extern "C" __attribute__((weak)) void pvr_mem_initialize(pvr_ptr_t base,size_t bytes) {
    texture_base=(uintptr_t)base;texture_capacity=bytes;memset(blocks,0,sizeof blocks);
}
extern "C" __attribute__((weak)) void pvr_mem_reset(void) {memset(blocks,0,sizeof blocks);}
extern "C" __attribute__((weak)) pvr_ptr_t pvr_mem_malloc(size_t size) {
    if(!size||size>texture_capacity||size>SIZE_MAX-31)return 0;
    size=(size+31)&~size_t(31);int slot=-1;
    for(unsigned i=0;i<1024;++i)if(!blocks[i].bytes){slot=int(i);break;}
    if(slot<0)return 0;
    uintptr_t at=texture_base,limit=texture_base+texture_capacity;
    for(;;){
        if(at>limit||size>limit-at)return 0;
        bool overlap=false;
        for(const auto &b:blocks)if(b.bytes&&at<b.base+b.bytes&&b.base<at+size){at=b.base+b.bytes;overlap=true;break;}
        if(!overlap){blocks[slot].base=at;blocks[slot].bytes=size;return reinterpret_cast<pvr_ptr_t>(at);}
    }
}
extern "C" __attribute__((weak)) void pvr_mem_free(pvr_ptr_t p) {
    if(!p)return;for(auto &b:blocks)if(b.bytes&&b.base==(uintptr_t)p){b.bytes=0;return;}
    re4dc_log("PVR: invalid texture free %p",p);
}
extern "C" __attribute__((weak)) size_t pvr_mem_available(void){size_t n=texture_capacity;for(const auto &b:blocks)n-=b.bytes;return n;}
extern "C" __attribute__((weak)) void pvr_mem_print_list(void){for(const auto &b:blocks)if(b.bytes)re4dc_log("PVR allocation %p: %lu bytes",(void*)b.base,(unsigned long)b.bytes);}
extern "C" __attribute__((weak)) void pvr_mem_stats(void){re4dc_log("PVR: %lu of %lu texture bytes free",(unsigned long)pvr_mem_available(),(unsigned long)texture_capacity);}
