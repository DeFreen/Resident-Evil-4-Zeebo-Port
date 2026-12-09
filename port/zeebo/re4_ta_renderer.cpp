// TA parser adapted from port/3ds/kos3ds/render.cpp; GLES10 backend below.
#include "re4_renderer.h"
#include "re4_memory.h"
#include "re4_scene.h"
#include "re4_config.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#ifndef GL_MIRRORED_REPEAT
#define GL_MIRRORED_REPEAT 0x8370
#endif
/* ARB_texture_env_combine tokens from the BREW SDK's glESext.h. That old
 * header also declares an invalid GLvoid-by-value prototype; only IGL's
 * existing glTexEnvx entry is needed here. */
#ifndef GL_COMBINE
#define GL_COMBINE 0x8570
#define GL_COMBINE_RGB 0x8571
#define GL_COMBINE_ALPHA 0x8572
#define GL_PRIMARY_COLOR 0x8577
#define GL_OPERAND0_RGB 0x8590
#define GL_OPERAND1_RGB 0x8591
#define GL_OPERAND0_ALPHA 0x8598
#define GL_OPERAND1_ALPHA 0x8599
#define GL_SRC0_RGB 0x8580
#define GL_SRC1_RGB 0x8581
#define GL_SRC0_ALPHA 0x8588
#define GL_SRC1_ALPHA 0x8589
#endif
#ifndef GL_PREVIOUS
#define GL_PREVIOUS 0x8578
#define GL_CONSTANT 0x8576
#define GL_INTERPOLATE 0x8575
#define GL_SRC2_RGB 0x8582
#define GL_OPERAND2_RGB 0x8592
#endif
static void ta_log(const char *format,...) {
    char line[256];va_list a;va_start(a,format);vsnprintf(line,sizeof line,format,a);va_end(a);Re4Zeebo_Log(line);
}
enum {PVR_LIST_OP_POLY=0,PVR_LIST_OP_MOD=1,PVR_LIST_TR_POLY=2,PVR_LIST_TR_MOD=3,PVR_LIST_PT_POLY=4};
extern "C" unsigned char *re4dc_pvr_vram;
extern "C" volatile unsigned int re4dc_pvr_regs[0x2000/4];
namespace {
struct GVert { float x, y, z; float u, v; uint32_t rgba; };   // rgba: R in the low byte (GPU_UNSIGNED_BYTE x4)
static_assert(sizeof(GVert) == 24, "vertex layout");

constexpr int kMaxVerts = 30000;          // per frame, all lists
constexpr int kMaxDraws = 2048;
unsigned g_draw_drops, g_tri_drops, g_bad_tris;
unsigned g_distance_tris;
bool g_world_fog;
constexpr float kGuardX = 320.0f, kGuardY = 240.0f;   // the clip band around the PVR screen (pixels)
float g_sw = 640.0f, g_sh = 480.0f;                   // the scene's PVR screen size
int g_bars;                                           // letterbox bars seen this frame (1 top, 2 bottom)
int32_t g_kx0, g_kx1, g_ky0, g_ky1;                   // fkey() of the guard band, set per frame
uint32_t g_far_bits;                                  // bits of 1/RE4_ZEEBO_DRAW_FAR (positive)
int g_wide_frames;                                    // consecutive frames with both bars (hysteresis)

struct DrawState {
    uint32_t isp, tsp, tcw;               // header words 1..3 (the TA's ISP/TSP and texture control words)
    uint8_t list;                         // PVR_LIST_*
    uint8_t textured;
    uint32_t rect[4];
    int8_t clip;                          // user tile clip: -1 none, else the clip rectangle index
};
struct Draw { DrawState st; int first, count; };
inline bool distance_fog(const DrawState& st) {
    const unsigned mode=(st.tsp>>22)&3;
    return RE4_ZEEBO_DRAW_FAR>0.0f && (mode==0 || mode==3);
}



Draw g_draws[3][kMaxDraws];
int g_ndraws[3];
GVert* g_v;
int g_nv;
bool g_full_logged;
uint32_t g_clip[4];                       // the last user tile clip, in tiles

inline int list_slot(int list) { return list == PVR_LIST_OP_POLY ? 0 : list == PVR_LIST_PT_POLY ? 1 : 2; }

inline uint32_t argb_to_rgba(uint32_t c) {
    // 0xAARRGGBB -> bytes R, G, B, A (little endian word 0xAABBGGRR)
    return (c & 0xff00ff00u) | ((c >> 16) & 0xffu) | ((c & 0xffu) << 16);
}
// Soft-float ABI: a float compare or convert is a libgcc call. These work on the
// IEEE bits with plain integer instructions and give the same ordering.
inline uint32_t fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
inline int32_t fkey(float f) {             // monotonic signed key: a<b <=> fkey(a)<fkey(b)
    const uint32_t b = fbits(f);
    return int32_t(b ^ (uint32_t(int32_t(b) >> 31) & 0x7fffffffu));
}
inline bool fabs_lt(float f, uint32_t limit_bits) { return (fbits(f) & 0x7fffffffu) < limit_bits; }
// round(f * 255) for f in [0,1], clamped like the float version, integer only.
inline uint32_t unit_to_u8(float f) {
    const uint32_t b = fbits(f);
    if (int32_t(b) <= 0) return 0;                 // <= +0, negative or -0
    if (b >= 0x3f800000u) return b > 0x7f800000u ? 0 : 255;   // >= 1.0 (NaN -> 0)
    const uint32_t e = b >> 23, m = (b & 0x7fffffu) | 0x800000u;
    const uint32_t sh = 150u - e;                  // >= 24
    if (sh >= 32u) return 0;
    return (((m * 255u) >> (sh - 1u)) + 1u) >> 1u;   // m*255 fits in 32 bits; round half up
}
inline uint32_t float_rgba(float a, float r, float g, float b) {
    return unit_to_u8(r) | (unit_to_u8(g) << 8) | (unit_to_u8(b) << 16) | (unit_to_u8(a) << 24);
}
inline float f32(const uint32_t* w, int i) { float f; memcpy(&f, w + i, 4); return f; }

inline float uv16(uint32_t h) { const uint32_t b = h << 16; float f; memcpy(&f, &b, 4); return f; }

// --------------------------------------------------------------------------------------------- state
struct Builder {
    DrawState st{};
    int list = 0;
    // strip assembly
    GVert strip[3];
    int strip_n = 0;
    bool parity = false;
    // the header's face colours (intensity modes)
    float face[4] = {1, 1, 1, 1};
    int col_type = 0, uvfmt16 = 0, textured = 0, use_alpha = 1;

    void begin_draw() {
        Draw* d = nullptr;
        const int sl = list_slot(st.list);
        if (g_ndraws[sl] > 0) {
            Draw& last = g_draws[sl][g_ndraws[sl] - 1];
            if (!memcmp(&last.st, &st, sizeof st) && last.first + last.count == g_nv) return;   // same state: extend
        }
        if (g_ndraws[sl] >= kMaxDraws) { ++g_draw_drops; return; }
        d = &g_draws[sl][g_ndraws[sl]++];
        d->st = st; d->first = g_nv; d->count = 0;
    }
    // The PICA does not clip against the screen edges: a triangle reaching far off screen (the ground near the
    // camera spans thousands of pixels) is lost. Triangles past a guard band are clipped here in screen space:
    // 1/w is linear on screen, u and v are interpolated as u/w, colours linearly.
    void emit_tri(const GVert& a, const GVert& b, const GVert& c) {
        // NaN / infinite / absurd coordinates: the PICA rasterizer (and Azahar's emulation of it) can spend
        // practically forever on such a triangle, so it never reaches the GPU.
        {
            // Same limits as before (|xy| < 1e6, 0 < z < 1e9, |uv| < 1e4), on the bits.
            const uint32_t m = 0x49742400u, zmax = 0x4e6e6b28u, uvm = 0x461c4000u;
            const int32_t za = int32_t(fbits(a.z)), zb = int32_t(fbits(b.z)), zc = int32_t(fbits(c.z));
            const bool ok = fabs_lt(a.x, m) && fabs_lt(a.y, m) && fabs_lt(b.x, m) && fabs_lt(b.y, m) && fabs_lt(c.x, m) &&
                            fabs_lt(c.y, m) && za > 0 && zb > 0 && zc > 0 && za < int32_t(zmax) && zb < int32_t(zmax) &&
                            zc < int32_t(zmax) && fabs_lt(a.u, uvm) && fabs_lt(a.v, uvm) && fabs_lt(b.u, uvm) &&
                            fabs_lt(b.v, uvm) && fabs_lt(c.u, uvm) && fabs_lt(c.v, uvm);
            if (!ok) {
                if (g_bad_tris++ < 8)
                    ta_log("render: bad triangle dropped (%g,%g,%g) (%g,%g,%g) (%g,%g,%g) uv %g,%g\n", double(a.x), double(a.y),
                              double(a.z), double(b.x), double(b.y), double(b.z), double(c.x), double(c.y), double(c.z),
                              double(a.u), double(a.v));
                return;
            }
        }
        // z is known positive here, so the raw bits order like the floats.
        const uint32_t za = fbits(a.z), zb = fbits(b.z), zc = fbits(c.z);
        const bool world=distance_fog(st) && za<0x3f800000u && zb<0x3f800000u && zc<0x3f800000u;
        const float far_inv=RE4_ZEEBO_DRAW_FAR>0.0f?1.0f/RE4_ZEEBO_DRAW_FAR:0.0f;
        if(world) {
            g_world_fog=true;
            // Reject before draw batching, texture hashing or upload.
            if(za<g_far_bits && zb<g_far_bits && zc<g_far_bits){++g_distance_tris;return;}
        }
        // the game's 16:9 letterbox: black full-width bars above y 60 and below y 420 (see k3ds_render_pending)
        if (((a.rgba | b.rgba | c.rgba) & 0x00ffffffu) == 0) {
            const float lx = fminf(a.x, fminf(b.x, c.x)), hx = fmaxf(a.x, fmaxf(b.x, c.x));
            const float ly = fminf(a.y, fminf(b.y, c.y)), hy = fmaxf(a.y, fmaxf(b.y, c.y));
            if (lx <= 2.0f && hx >= g_sw - 2.0f) {
                if (hy <= g_sh * 0.125f + 2.0f && ly <= 1.0f) g_bars |= 1;
                if (ly >= g_sh * 0.875f - 2.0f && hy >= g_sh - 1.0f) g_bars |= 2;
            }
        }
        const float x0 = -kGuardX, x1 = g_sw + kGuardX, y0 = -kGuardY, y1 = g_sh + kGuardY;
        const int32_t ax = fkey(a.x), bx = fkey(b.x), cx = fkey(c.x), ay = fkey(a.y), by = fkey(b.y), cy = fkey(c.y);
        const bool inside = ax >= g_kx0 && ax <= g_kx1 && bx >= g_kx0 && bx <= g_kx1 && cx >= g_kx0 && cx <= g_kx1 &&
                            ay >= g_ky0 && ay <= g_ky1 && by >= g_ky0 && by <= g_ky1 && cy >= g_ky0 && cy <= g_ky1 &&
                            (!world || (za>=g_far_bits && zb>=g_far_bits && zc>=g_far_bits));
        if (inside) { emit_raw(a, b, c); return; }
        GVert poly[2][9];
        int n = 3, cur = 0;
        poly[0][0] = a; poly[0][1] = b; poly[0][2] = c;
        for (int plane = 0; plane < (world?5:4) && n >= 3; ++plane) {
            GVert* in = poly[cur];
            GVert* out = poly[cur ^ 1];
            int m = 0;
            for (int i = 0; i < n; ++i) {
                const GVert& p = in[i];
                const GVert& q = in[(i + 1) % n];
                const float dp = plane==4?p.z-far_inv:plane_dist(p, plane, x0, x1, y0, y1);
                const float dq = plane==4?q.z-far_inv:plane_dist(q, plane, x0, x1, y0, y1);
                if (dp >= 0) { if (m < 9) out[m++] = p; }
                if ((dp >= 0) != (dq >= 0) && m < 9) out[m++] = lerp(p, q, dp / (dp - dq));
            }
            n = m; cur ^= 1;
        }
        for (int i = 1; i + 1 < n; ++i) emit_raw(poly[cur][0], poly[cur][i], poly[cur][i + 1]);
    }
    static float plane_dist(const GVert& v, int plane, float x0, float x1, float y0, float y1) {
        switch (plane) { case 0: return v.x - x0; case 1: return x1 - v.x; case 2: return v.y - y0; default: return y1 - v.y; }
    }
    static GVert lerp(const GVert& p, const GVert& q, float t) {
        GVert r;
        r.x = p.x + (q.x - p.x) * t;
        r.y = p.y + (q.y - p.y) * t;
        r.z = p.z + (q.z - p.z) * t;
        const float uw = p.u * p.z + (q.u * q.z - p.u * p.z) * t, vw = p.v * p.z + (q.v * q.z - p.v * p.z) * t;
        r.u = r.z != 0.0f ? uw / r.z : p.u;
        r.v = r.z != 0.0f ? vw / r.z : p.v;
        uint32_t c = 0;
        for (int k = 0; k < 32; k += 8) {
            const float cp = float((p.rgba >> k) & 0xff), cq = float((q.rgba >> k) & 0xff);
            c |= uint32_t(cp + (cq - cp) * t + 0.5f) << k;
        }
        r.rgba = c;
        return r;
    }
    void emit_raw(const GVert& a, const GVert& b, const GVert& c) {
        if (g_nv + 3 > kMaxVerts) {
            if (!g_full_logged) { ta_log("render: vertex array full (%d)\n", kMaxVerts); g_full_logged = true; }
            return;
        }
        const int sl = list_slot(st.list);
        if (!g_ndraws[sl]) return;
        Draw& d = g_draws[sl][g_ndraws[sl] - 1];
        if (d.first + d.count != g_nv || memcmp(&d.st,&st,sizeof st)) {
            const int before = g_ndraws[sl];
            begin_draw();
            if (g_ndraws[sl] == before) { ++g_tri_drops; return; }   // no draw for these vertices
        }
        g_v[g_nv++] = a; g_v[g_nv++] = b; g_v[g_nv++] = c;
        g_draws[sl][g_ndraws[sl] - 1].count += 3;
    }
    void vertex(const GVert& v, bool eos) {
        if (strip_n < 2) { strip[strip_n++] = v; }
        else {
            // strips alternate winding: keep every triangle in the strip's first winding
            if (!parity) emit_tri(strip[0], strip[1], v); else emit_tri(strip[1], strip[0], v);
            parity = !parity;
            strip[0] = strip[1]; strip[1] = v;
        }
        if (eos) { strip_n = 0; parity = false; }
    }
};

// --------------------------------------------------------------------------------------------- parse
void parse(const Scene& s) {
    Builder b;
    const uint8_t* p = s.data;
    const uint8_t* end = s.data + s.bytes;
    bool in_list = false;
    int list_type = PVR_LIST_OP_POLY;
    bool modifier = false;
    bool sprite = false;
    while (p + 32 <= end) {
        const uint32_t* w = reinterpret_cast<const uint32_t*>(p);
        const uint32_t pcw = w[0];
        const uint32_t type = pcw >> 29;
        if (type == 0) {                                   // end of list
            in_list = false; b.strip_n = 0; p += 32; continue;
        }
        if (type == 1) {                                   // user tile clip
            g_clip[0] = w[4]; g_clip[1] = w[5]; g_clip[2] = w[6]; g_clip[3] = w[7];
            p += 32; continue;
        }
        if (type == 2) { p += 32; continue; }              // object list set: not used by the game
        if (type == 4 || type == 5) {                      // polygon / modifier volume / sprite header
            if (!in_list) { list_type = int((pcw >> 24) & 7); in_list = true; }
            modifier = list_type == PVR_LIST_OP_MOD || list_type == PVR_LIST_TR_MOD;
            sprite = type == 5;
            b.strip_n = 0; b.parity = false;
            if (modifier) { p += 32; continue; }
            b.col_type = int((pcw >> 4) & 3);
            b.textured = int((pcw >> 3) & 1);
            b.uvfmt16 = int(pcw & 1);
            const bool offset = (pcw >> 2) & 1;
            b.st.isp = w[1]; b.st.tsp = w[2]; b.st.tcw = b.textured ? w[3] : 0;
            b.st.list = uint8_t(list_type);
            b.st.textured = uint8_t(b.textured);
            const uint32_t uclip = (pcw >> 16) & 3;
            b.st.clip = uclip == 2 ? 0 : -1;
            memcpy(b.st.rect,g_clip,sizeof g_clip);
            b.use_alpha = (w[2] >> 20) & 1;
            int hdr = 32;
            if (sprite) {
                // sprite: base colour (packed) in word 4
                const uint32_t c = w[4];
                b.face[0] = ((c >> 24) & 0xff) / 255.0f; b.face[1] = ((c >> 16) & 0xff) / 255.0f;
                b.face[2] = ((c >> 8) & 0xff) / 255.0f; b.face[3] = (c & 0xff) / 255.0f;
            } else if (b.col_type == 2) {                  // intensity: face colour in the header
                const int at = offset ? 8 : 4;
                if (offset) hdr = 64;
                if(p + hdr > end) return;
                b.face[0] = f32(w, at); b.face[1] = f32(w, at + 1); b.face[2] = f32(w, at + 2); b.face[3] = f32(w, at + 3);
            }
            b.begin_draw();
            p += hdr;
            continue;
        }
        if (type != 7) { p += 32; continue; }              // unknown: skip a block
        const bool eos = (pcw >> 28) & 1;
        if (modifier) { p += 64; continue; }               // modifier volume triangle: shadows are not drawn yet
        if (sprite) {
            if (p + 64 > end) break;
            // A B C (xyz) D (xy); D completes the parallelogram; UVs of A B C packed 16:16
            GVert a{}, bb{}, c{}, d{};
            a.x = f32(w, 1); a.y = f32(w, 2); a.z = f32(w, 3);
            bb.x = f32(w, 4); bb.y = f32(w, 5); bb.z = f32(w, 6);
            c.x = f32(w, 7); c.y = f32(w, 8); c.z = f32(w, 9);
            d.x = f32(w, 10); d.y = f32(w, 11); d.z = a.z + c.z - bb.z;
            if (b.textured) {
                a.u = uv16(w[13] >> 16); a.v = uv16(w[13] & 0xffff);
                bb.u = uv16(w[14] >> 16); bb.v = uv16(w[14] & 0xffff);
                c.u = uv16(w[15] >> 16); c.v = uv16(w[15] & 0xffff);
                d.u = a.u + c.u - bb.u; d.v = a.v + c.v - bb.v;
            }
            const uint32_t col = float_rgba(b.use_alpha ? b.face[0] : 1.0f, b.face[1], b.face[2], b.face[3]);
            a.rgba = bb.rgba = c.rgba = d.rgba = col;
            b.emit_tri(a, bb, c);
            b.emit_tri(a, c, d);
            p += 64;
            continue;
        }
        if(b.textured && b.col_type==1 && p+64>end) return;
        GVert v{};
        v.x = f32(w, 1); v.y = f32(w, 2); v.z = f32(w, 3);
        int vsize = 32;
        if (!b.textured) {
            switch (b.col_type) {
                case 0: v.rgba = argb_to_rgba(w[6]); break;
                case 1: v.rgba = float_rgba(f32(w, 4), f32(w, 5), f32(w, 6), f32(w, 7)); break;
                default: { const float i = f32(w, 6); v.rgba = float_rgba(b.face[0], b.face[1] * i, b.face[2] * i, b.face[3] * i); } break;
            }
        } else {
            if (b.uvfmt16) { v.u = uv16(w[4] >> 16); v.v = uv16(w[4] & 0xffff); }
            else { v.u = f32(w, 4); v.v = f32(w, 5); }
            switch (b.col_type) {
                case 0: v.rgba = argb_to_rgba(w[6]); break;
                case 1: v.rgba = float_rgba(f32(w, 8), f32(w, 9), f32(w, 10), f32(w, 11)); vsize = 64; break;
                default: { const float i = f32(w, 6); v.rgba = float_rgba(b.face[0], b.face[1] * i, b.face[2] * i, b.face[3] * i); } break;
            }
        }
        if (!b.use_alpha) v.rgba |= 0xff000000u;
        if (p + vsize > end) break;
        b.vertex(v, eos);
        p += vsize;
    }
}


// GLES backend

static Re4GLES *gfx;
static unsigned frames,texture_bytes;
struct Texture {GLuint name;uint32_t tcw,size,hash,used,bytes,checked,stride,sampler,shift;};
static unsigned perf_hash_bytes,perf_reuse,perf_uploads,perf_draws;
static Texture textures[128];
#ifndef RE4_ZEEBO_WORLD_TEX_MAX
#define RE4_ZEEBO_WORLD_TEX_MAX 128
#endif
static uint16_t scratch[256*256];
static const uint32_t mip[11]={3,4,8,0x18,0x58,0x158,0x558,0x1558,0x5558,0x15558,0x55558};
static const uint32_t vqmip[11]={0,1,2,6,0x16,0x56,0x156,0x556,0x1556,0x5556,0x15556};
static uint32_t twiddle(uint32_t x,uint32_t y) {
    // Exact Morton interleave of the original ten low bits, without a bit loop.
    x&=1023;y&=1023;
    x=(x|(x<<8))&0x00ff00ff;x=(x|(x<<4))&0x0f0f0f0f;
    x=(x|(x<<2))&0x33333333;x=(x|(x<<1))&0x55555555;
    y=(y|(y<<8))&0x00ff00ff;y=(y|(y<<4))&0x0f0f0f0f;
    y=(y|(y<<2))&0x33333333;y=(y|(y<<1))&0x55555555;
    return y|(x<<1);
}
static unsigned lg(unsigned n){unsigned r=0;while(n>1){n>>=1;++r;}return r;}
static uint16_t word(uint32_t at){uint16_t v;memcpy(&v,re4dc_pvr_vram+(at&(RE4_ZEEBO_VRAM_BYTES-2u)),2);return v;}
static uint32_t index(unsigned x,unsigned y,unsigned w,unsigned h,bool tw,unsigned stride){
    if(!tw)return y*stride+x;unsigned m=w<h?w:h;
    // TA dimensions are powers of two; replace two software divides per texel.
    const unsigned shift=31u-unsigned(__builtin_clz(m));
    return twiddle(x&(m-1),y&(m-1))+((x>>shift)+(y>>shift))*m*m;
}
static uint16_t convert(uint32_t c,unsigned f){
    if(f==0)return uint16_t((c<<1)|(c>>15));
    if(f==2)return uint16_t((c<<4)|(c>>12));
    if(f==3)return uint16_t(((c>>8)&0xf000)|((c>>4)&0xf00)|(c&0xf0)|(c>>28));
    return uint16_t(c);
}
static unsigned clamp8(int v){return v<0?0:v>255?255:unsigned(v);}
static void drop(Texture &t){
    if(t.name){IGL_glDeleteTextures(gfx->gl,1,&t.name);texture_bytes-=t.bytes;}memset(&t,0,sizeof t);
}
static GLuint texture(const DrawState &st,const Scene &s,bool world){
    const uint32_t tcw=st.tcw,tsp=st.tsp,addr=(tcw&0x1fffff)*8;
    const unsigned w=8u<<((tsp>>3)&7),h=8u<<(tsp&7),fmt=(tcw>>27)&7;
    const bool pal=fmt==5||fmt==6,vq=(tcw>>30)&1,tw=pal||vq||!((tcw>>26)&1),mm=((tcw>>31)&1)&&w==h;
    if(fmt==4||fmt==7||addr>=RE4_ZEEBO_VRAM_BYTES)return 0;
    const unsigned stride=tw||!((tcw>>25)&1)?w:(re4dc_pvr_regs[0xe4/4]&31)*32;
    if(!stride)return 0;
    const unsigned offset=mm?mip[lg(w)]:0;
    const unsigned span=vq?2048+w*h/4+(mm?vqmip[lg(w)]:0):(tw?w:stride)*h*(fmt==5?4:fmt==6?8:16)/8+offset*2;
    // A submitted Scene and its VRAM/palette remain immutable during this
    // synchronous draw. Recheck full content next scene, once per texture.
    // World (fogged 3D) textures are decoded at reduced size; HUD, fonts,
    // menus and video keep up to 256 so text stays readable.
    const unsigned cap=(world&&fmt!=3)?RE4_ZEEBO_WORLD_TEX_MAX:128u;
    unsigned shift=0;while((w>>shift)>cap||(h>>shift)>cap)++shift;
    Texture *same=0;
    for(auto &t:textures)if(t.name&&t.tcw==tcw&&t.size==(tsp&63)&&t.stride==stride&&t.shift==shift){same=&t;break;}
    unsigned pb=fmt==5?((tcw>>21)&63)*16:((tcw>>25)&3)*256;
    uint32_t hash=2166136261u;
    if(same&&same->checked==frames+1){hash=same->hash;++perf_reuse;}
    else {
    perf_hash_bytes+=span;
    // Full hash also catches plain writes to emulated VRAM, not only SQ uploads.
    // 32-bit words: four times fewer steps than the byte loop; any changed
    // byte still changes the hash. addr is 8-byte aligned (tcw*8).
    {
        unsigned i=0;
        if(addr+span<=RE4_ZEEBO_VRAM_BYTES){
            const uint8_t *p=re4dc_pvr_vram+addr;
            for(;i+4<=span;i+=4){uint32_t v;memcpy(&v,p+i,4);hash=(hash^v)*16777619u;}
        }
        for(;i<span;++i)hash=(hash^re4dc_pvr_vram[(addr+i)&(RE4_ZEEBO_VRAM_BYTES-1u)])*16777619u;
    }
    if(pal){hash^=s.pal_format;for(unsigned i=0;i<(fmt==5?16u:256u);++i)hash=(hash^s.palette[(pb+i)&1023])*16777619u;}
    }
    Texture *slot=0,*old=&textures[0];
    for(auto &t:textures){
        if(t.name && t.tcw==tcw && t.size==(tsp&63)&&t.stride==stride&&t.shift==shift){
            if(t.hash==hash){slot=&t;goto bind;}drop(t);slot=&t;break;
        }
        if(!t.name&&!slot)slot=&t;
        if(t.used<old->used)old=&t;
    }
    if(!slot){drop(*old);slot=old;}
    {
        const unsigned ow=w>>shift,oh=h>>shift,bytes=ow*oh*2;
        while(texture_bytes+bytes>2u*1024*1024){
            Texture *victim=0;for(auto &t:textures)if(t.name&&(&t!=slot)&&(!victim||t.used<victim->used))victim=&t;
            if(!victim)return 0;drop(*victim);
        }
        const unsigned pf=pal?(s.pal_format&3):fmt;
        const GLenum type=pf==0?GL_UNSIGNED_SHORT_5_5_5_1:pf==2||(pal&&pf==3)?GL_UNSIGNED_SHORT_4_4_4_4:GL_UNSIGNED_SHORT_5_6_5;
        const GLenum format=type==GL_UNSIGNED_SHORT_5_6_5?GL_RGB:GL_RGBA;
        for(unsigned y=0;y<oh;++y)for(unsigned x=0;x<ow;++x){
            const unsigned sx=x<<shift,sy=y<<shift;
            const unsigned i=index(sx,sy,w,h,tw,stride);
            uint32_t c;
            if(pal){
                const unsigned base=addr+(fmt==5?offset/2:offset);
                const unsigned pi=fmt==5?((re4dc_pvr_vram[(base+i/2)&(RE4_ZEEBO_VRAM_BYTES-1u)]>>((i&1)*4))&15):re4dc_pvr_vram[(base+i)&(RE4_ZEEBO_VRAM_BYTES-1u)];
                c=s.palette[(pb+pi)&1023];
            }else if(vq){
                unsigned m=(w<h?w:h)/2,bx=sx/2,by=sy/2;
                unsigned bi=twiddle(bx&(m-1),by&(m-1))+(bx/m+by/m)*m*m;
                unsigned code=re4dc_pvr_vram[(addr+2048+(mm?vqmip[lg(w)]:0)+bi)&(RE4_ZEEBO_VRAM_BYTES-1u)];
                c=word(addr+code*8+((sy&1)|((sx&1)<<1))*2);
            }else if(fmt==3){
                unsigned ia=index(sx&~1u,sy,w,h,tw,stride),ib=index((sx&~1u)+1,sy,w,h,tw,stride);
                uint16_t a=word(addr+offset*2+ia*2),b=word(addr+offset*2+ib*2);
                int yy=int((sx&1)?b>>8:a>>8)-16,u=int(a&255)-128,v=int(b&255)-128;
                unsigned r=clamp8((298*yy+409*v+128)>>8),g=clamp8((298*yy-100*u-208*v+128)>>8),bb=clamp8((298*yy+516*u+128)>>8);
                scratch[y*ow+x]=uint16_t((r>>3)<<11|(g>>2)<<5|(bb>>3));continue;
            }else c=word(addr+offset*2+i*2);
            scratch[y*ow+x]=convert(c,pf);
        }
        IGL_glGenTextures(gfx->gl,1,&slot->name);
        IGL_glBindTexture(gfx->gl,GL_TEXTURE_2D,slot->name);
        IGL_glPixelStorei(gfx->gl,GL_UNPACK_ALIGNMENT,2);
        IGL_glTexImage2D(gfx->gl,GL_TEXTURE_2D,0,format,ow,oh,0,format,type,scratch);
        if(IGL_glGetError(gfx->gl)!=GL_NO_ERROR){IGL_glDeleteTextures(gfx->gl,1,&slot->name);memset(slot,0,sizeof *slot);return 0;}
        slot->bytes=bytes;texture_bytes+=bytes;slot->tcw=tcw;slot->size=tsp&63;slot->hash=hash;slot->stride=stride;slot->shift=shift;slot->sampler=~0u;++perf_uploads;
    }
bind:
    slot->used=slot->checked=frames+1;
    IGL_glBindTexture(gfx->gl,GL_TEXTURE_2D,slot->name);
    const unsigned sampler=tsp&((3u<<13)|(15u<<15));
    if(slot->sampler!=sampler){
    const GLenum filter=((tsp>>13)&3)?GL_LINEAR:GL_NEAREST;
    IGL_glTexParameterx(gfx->gl,GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
    IGL_glTexParameterx(gfx->gl,GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
    IGL_glTexParameterx(gfx->gl,GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,(tsp&(1u<<16))?GL_CLAMP_TO_EDGE:(tsp&(1u<<18))?GL_MIRRORED_REPEAT:GL_REPEAT);
    IGL_glTexParameterx(gfx->gl,GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,(tsp&(1u<<15))?GL_CLAMP_TO_EDGE:(tsp&(1u<<17))?GL_MIRRORED_REPEAT:GL_REPEAT);
    slot->sampler=sampler;
    }
    return slot->name;
}
static GLenum factor(unsigned n,bool dst){
    static const GLenum a[8]={GL_ZERO,GL_ONE,GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA};
    static const GLenum b[8]={GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA};
    return (dst?b:a)[n&7];
}
struct HVert {float p[4],uv[2];uint32_t rgba;float fog_uv[2];};
static GLuint fog_texture;
static uint32_t fog_rgb(const Scene& s){return (s.fog_density || (s.fog_color&0xffffffu))?s.fog_color&0xffffffu:0x635e52u;}
static bool fog_enabled;
static uint32_t fog_color_loaded=~0u;
static bool fog_stage(const DrawState& st,const Scene& s){
    IGL *gl=gfx->gl;
    const bool on=distance_fog(st) && g_world_fog;
    const uint32_t rgb=fog_rgb(s);
    if(on==fog_enabled && (!on || rgb==fog_color_loaded))return on;
    IGL_glActiveTexture(gl,GL_TEXTURE0+1);
    if(on){
        if(!fog_texture){
            const uint8_t ramp[8]={255,255,255,0,255,255,255,255};
            IGL_glGenTextures(gl,1,&fog_texture);IGL_glBindTexture(gl,GL_TEXTURE_2D,fog_texture);
            IGL_glTexImage2D(gl,GL_TEXTURE_2D,0,GL_RGBA,2,1,0,GL_RGBA,GL_UNSIGNED_BYTE,ramp);
            IGL_glTexParameterx(gl,GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            IGL_glTexParameterx(gl,GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            IGL_glTexParameterx(gl,GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            IGL_glTexParameterx(gl,GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_COMBINE);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_COMBINE_RGB,GL_INTERPOLATE);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC0_RGB,GL_CONSTANT);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC1_RGB,GL_PREVIOUS);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC2_RGB,GL_TEXTURE);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND0_RGB,GL_SRC_COLOR);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND1_RGB,GL_SRC_COLOR);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND2_RGB,GL_SRC_ALPHA);
            // Fog mixes the final textured RGB; original cutout/particle opacity survives.
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_COMBINE_ALPHA,GL_REPLACE);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC0_ALPHA,GL_PREVIOUS);
            IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND0_ALPHA,GL_SRC_ALPHA);
            ta_log("GLES distance: far=%u fog_start=%u mm; post-texture fog, one pass",unsigned(RE4_ZEEBO_DRAW_FAR),unsigned(RE4_ZEEBO_FOG_START));
        }
        if(rgb!=fog_color_loaded){
            const GLfixed color[4]={GLfixed(((rgb>>16)&255)*65536u/255u),GLfixed(((rgb>>8)&255)*65536u/255u),GLfixed((rgb&255)*65536u/255u),65536};
            IGL_glTexEnvxv(gl,GL_TEXTURE_ENV,GL_TEXTURE_ENV_COLOR,color);fog_color_loaded=rgb;
        }
        IGL_glEnable(gl,GL_TEXTURE_2D);
    }else IGL_glDisable(gl,GL_TEXTURE_2D);
    fog_enabled=on;IGL_glActiveTexture(gl,GL_TEXTURE0);
    return on;
}
static HVert upload[384];
static bool apply(const DrawState &st,const Scene &s){
    IGL *gl=gfx->gl;
    IGL_glDepthMask(gl,!((st.isp>>26)&1));
    unsigned cmp=st.isp>>29;if(st.list==PVR_LIST_TR_POLY&&!cmp)cmp=6;
    IGL_glDepthFunc(gl,GL_NEVER+cmp);
    IGL_glDisable(gl,GL_ALPHA_TEST);IGL_glDisable(gl,GL_BLEND);
    if(st.list==PVR_LIST_PT_POLY){IGL_glEnable(gl,GL_ALPHA_TEST);IGL_glAlphaFuncx(gl,GL_GEQUAL,(s.pt_alpha_ref*65536u)/255u);}
    if(st.list==PVR_LIST_TR_POLY){IGL_glEnable(gl,GL_BLEND);IGL_glBlendFunc(gl,factor(st.tsp>>29,false),factor(st.tsp>>26,true));}
    IGL_glDisable(gl,GL_SCISSOR_TEST);
    if(st.clip==0){
        int x=st.rect[0]*32,y=st.rect[1]*32,x1=(st.rect[2]+1)*32,y1=(st.rect[3]+1)*32;
        if(x<0)x=0;if(y<0)y=0;if(x1>s.w)x1=s.w;if(y1>s.h)y1=s.h;
        if(x1<=x||y1<=y)return false;
        IGL_glEnable(gl,GL_SCISSOR_TEST);
        IGL_glScissor(gl,x*gfx->width/s.w,(s.h-y1)*gfx->height/s.h,(x1-x)*gfx->width/s.w,(y1-y)*gfx->height/s.h);
    }
    if(!st.textured){IGL_glDisable(gl,GL_TEXTURE_2D);return true;}
    if(!texture(st,s,distance_fog(st)&&g_world_fog))return false;
    IGL_glEnable(gl,GL_TEXTURE_2D);
    unsigned shade=(st.tsp>>6)&3;
    if(shade==0||shade==2) {
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,shade==0?GL_REPLACE:GL_DECAL);
    } else {
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_COMBINE);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_COMBINE_RGB,GL_MODULATE);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC0_RGB,GL_TEXTURE);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC1_RGB,GL_PRIMARY_COLOR);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND0_RGB,GL_SRC_COLOR);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND1_RGB,GL_SRC_COLOR);
        const bool ignore_alpha=(st.tsp&(1u<<19))!=0;
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_COMBINE_ALPHA,shade==1||ignore_alpha?GL_REPLACE:GL_MODULATE);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC0_ALPHA,ignore_alpha&&shade==3?GL_PRIMARY_COLOR:GL_TEXTURE);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_SRC1_ALPHA,GL_PRIMARY_COLOR);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND0_ALPHA,GL_SRC_ALPHA);
        IGL_glTexEnvx(gl,GL_TEXTURE_ENV,GL_OPERAND1_ALPHA,GL_SRC_ALPHA);
    }
    return true;
}
} // namespace
extern "C" void Re4Renderer_Attach(Re4GLES *g){gfx=g;}
extern "C" int Re4Renderer_Prepare(void){
    if(!g_v)g_v=static_cast<GVert*>(Re4Memory_Alloc(sizeof(GVert)*kMaxVerts,32));
    return g_v?0:-1;
}
extern "C" unsigned Re4Renderer_Frames(void){return frames;}
extern "C" void Re4Renderer_Detach(void){
    if(gfx&&gfx->gl){IGL_glFinish(gfx->gl);for(auto &t:textures)drop(t);if(fog_texture)IGL_glDeleteTextures(gfx->gl,1,&fog_texture);fog_texture=0;fog_enabled=false;fog_color_loaded=~0u;}
    if(g_v){Re4Memory_Free(g_v);g_v=0;}gfx=0;
}
extern "C" int Re4Renderer_Draw(const Scene *s){
    if(!gfx||!s||!s->data||!re4dc_pvr_vram||s->w<=0||s->h<=0||s->bytes%32)return -1;
    if(!Re4GLES_MakeCurrent(gfx))return -1;
    if(Re4Renderer_Prepare())return -1;
    const uint32_t begin=Re4Zeebo_Milliseconds();
    g_nv=0;g_world_fog=false;memset(g_ndraws,0,sizeof g_ndraws);memset(g_clip,0,sizeof g_clip);
    g_sw=float(s->w);g_sh=float(s->h);g_full_logged=false;g_bars=0;
    g_kx0=fkey(-kGuardX);g_kx1=fkey(g_sw+kGuardX);g_ky0=fkey(-kGuardY);g_ky1=fkey(g_sh+kGuardY);
    g_far_bits=RE4_ZEEBO_DRAW_FAR>0.0f?fbits(1.0f/RE4_ZEEBO_DRAW_FAR):0u;
    parse(*s);
    const uint32_t parsed=Re4Zeebo_Milliseconds();
    IGL *gl=gfx->gl;
    IGL_glViewport(gl,0,0,gfx->width,gfx->height);
    IGL_glDisable(gl,GL_SCISSOR_TEST);IGL_glDisable(gl,GL_CULL_FACE);IGL_glDisable(gl,GL_LIGHTING);IGL_glDisable(gl,GL_FOG);
    IGL_glColorMask(gl,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);IGL_glDepthMask(gl,GL_TRUE);
    if(g_world_fog){const uint32_t rgb=fog_rgb(*s);IGL_glClearColorx(gl,((rgb>>16)&255)*65536u/255u,((rgb>>8)&255)*65536u/255u,(rgb&255)*65536u/255u,65536);}
    else IGL_glClearColorx(gl,GLfixed(s->bg[0]*65536),GLfixed(s->bg[1]*65536),GLfixed(s->bg[2]*65536),65536);
    IGL_glScissor(gl,0,0,gfx->width,gfx->height);IGL_glEnable(gl,GL_SCISSOR_TEST);
    IGL_glClearDepthx(gl,0);IGL_glClear(gl,GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    IGL_glDisable(gl,GL_SCISSOR_TEST);
    IGL_glEnable(gl,GL_DEPTH_TEST);IGL_glActiveTexture(gl,GL_TEXTURE0);IGL_glClientActiveTexture(gl,GL_TEXTURE0);
    IGL_glMatrixMode(gl,GL_PROJECTION);IGL_glLoadIdentity(gl);IGL_glMatrixMode(gl,GL_MODELVIEW);IGL_glLoadIdentity(gl);
    IGL_glMatrixMode(gl,GL_TEXTURE);IGL_glLoadIdentity(gl);IGL_glMatrixMode(gl,GL_MODELVIEW);
    IGL_glEnableClientState(gl,GL_VERTEX_ARRAY);IGL_glEnableClientState(gl,GL_COLOR_ARRAY);IGL_glEnableClientState(gl,GL_TEXTURE_COORD_ARRAY);
    IGL_glVertexPointer(gl,4,GL_FLOAT,sizeof(HVert),upload[0].p);
    IGL_glTexCoordPointer(gl,2,GL_FLOAT,sizeof(HVert),upload[0].uv);
    IGL_glColorPointer(gl,4,GL_UNSIGNED_BYTE,sizeof(HVert),&upload[0].rgba);
    IGL_glClientActiveTexture(gl,GL_TEXTURE0+1);IGL_glEnableClientState(gl,GL_TEXTURE_COORD_ARRAY);
    IGL_glTexCoordPointer(gl,2,GL_FLOAT,sizeof(HVert),upload[0].fog_uv);
    IGL_glClientActiveTexture(gl,GL_TEXTURE0);
    IGL_glActiveTexture(gl,GL_TEXTURE0+1);IGL_glMatrixMode(gl,GL_TEXTURE);IGL_glLoadIdentity(gl);
    IGL_glActiveTexture(gl,GL_TEXTURE0);IGL_glMatrixMode(gl,GL_MODELVIEW);
    // Per-vertex work in soft-float: 2 mul + 2 add. Everything derived from z
    // (1/z, depth, fog) is computed once per distinct z.
    const float kx=2.0f/float(s->w),ky=2.0f/float(s->h);
    const float fog_span=RE4_ZEEBO_DRAW_FAR-RE4_ZEEBO_FOG_START;
    const float fog_scale=fog_span>0.0f?64.0f/fog_span:0.0f,fog_bias=fog_span>0.0f?RE4_ZEEBO_FOG_START/fog_span:0.0f;
    uint32_t last_z=0xffffffffu;
    float cached_w=0,cached_xw=0,cached_yw=0,cached_zw=0,cached_fog=0.25f;
    bool cached_fogged=false;
    for(int sl=0;sl<3;++sl)for(int i=0;i<g_ndraws[sl];++i){
        const Draw &d=g_draws[sl][i];if(!d.count)continue;
        const bool fogged=fog_stage(d.st,*s);if(!apply(d.st,*s))continue;
        for(int at=0;at<d.count;at+=384){
            int n=d.count-at;if(n>384)n=384;
            for(int j=0;j<n;++j){
                const GVert &v=g_v[d.first+at+j];HVert &o=upload[j];
                // UI vertices commonly share depth: evaluate the exact soft-float
                // division/log only when z changes, preserving the mapping.
                const uint32_t zb=fbits(v.z);
                if(zb!=last_z||fogged!=cached_fogged){
                    last_z=zb;cached_fogged=fogged;cached_w=(1.0f/64.0f)/v.z;
                    // depth = log2(z)/80 + 0.5, with log2 taken from the IEEE
                    // exponent/mantissa (piecewise linear, monotonic): no log2f.
                    int32_t l=int32_t(zb)-0x3f800000;
                    const int32_t lo=-40*(1<<23);if(l<lo)l=lo;   // depth >= ~0 (was 1e-6 clamp)
                    const float depth=float(l)*(1.0f/(8388608.0f*80.0f))+0.5f;
                    cached_zw=(2.0f*depth-1.0f)*cached_w;
                    cached_xw=kx*cached_w;cached_yw=ky*cached_w;
                    cached_fog=0.25f;
                    if(fogged){
                        float amount=fog_span>0.0f?cached_w*fog_scale-fog_bias:1.0f;
                        const uint32_t ab=fbits(amount);
                        if(int32_t(ab)<=0)amount=0.0f;else if(ab>=0x3f800000u)amount=1.0f;
                        cached_fog=0.25f+0.5f*amount;
                    }
                }
                o.p[0]=v.x*cached_xw-cached_w;o.p[1]=cached_w-v.y*cached_yw;o.p[2]=cached_zw;o.p[3]=cached_w;
                o.uv[0]=v.u;o.uv[1]=v.v;o.rgba=v.rgba;
                o.fog_uv[0]=cached_fog;o.fog_uv[1]=0.5f;
            }
            IGL_glDrawArrays(gl,GL_TRIANGLES,0,n);++perf_draws;
        }
    }
    IGL_glActiveTexture(gl,GL_TEXTURE0+1);IGL_glDisable(gl,GL_TEXTURE_2D);fog_enabled=false;
    IGL_glActiveTexture(gl,GL_TEXTURE0);IGL_glClientActiveTexture(gl,GL_TEXTURE0);
    IGL_glDisable(gl,GL_SCISSOR_TEST);IGL_glFlush(gl);
    const uint32_t submitted=Re4Zeebo_Milliseconds();
    if(!Re4GLES_Present(gfx))return -1;
    const uint32_t ended=Re4Zeebo_Milliseconds();
    static uint32_t window,parse_ms,submit_ms,swap_ms;static unsigned count;
    if(!window)window=begin;
    parse_ms+=parsed-begin;submit_ms+=submitted-parsed;swap_ms+=ended-submitted;++count;
    if(ended-window>=5000u){
        Re4MemoryInfo mem;Re4Memory_Info(&mem);
        ta_log("PERF: frames=%u wall_ms=%lu parse_ms=%lu submit_ms=%lu swap_ms=%lu draws=%u uploads=%u hash_KiB=%u reuse=%u far_culled=%u RAM=%lu/%lu",
            count,(unsigned long)(ended-window),(unsigned long)parse_ms,(unsigned long)submit_ms,(unsigned long)swap_ms,
            perf_draws,perf_uploads,perf_hash_bytes/1024,perf_reuse,g_distance_tris,(unsigned long)mem.live,(unsigned long)mem.limit);
        window=ended;parse_ms=submit_ms=swap_ms=0;count=0;perf_draws=perf_uploads=perf_hash_bytes=perf_reuse=0;g_distance_tris=0;
    }
    ++frames;if(frames==1)ta_log("GLES: first real TA scene presented, vertices=%d",g_nv);
    return 0;
}
