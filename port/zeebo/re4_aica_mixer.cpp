// kos3ds: the AICA's playback channels in software, mixed into the 3DS DSP (ndsp).
//
// The game's sound driver (platform/audio_aica.cpp) programs AICA channel registers (0x00700000 + ch * 0x80):
// start address / format / loop in words 0x00..0x0C, envelope 0x10 / 0x14, pitch 0x18, pan and level 0x24 / 0x28,
// key on with KYONEX. Movie audio comes through KOS's driver commands instead (misc.cpp snd_sh4_to_aica), which
// give a base, a length, a frequency, a volume and a pan. Both end up as Voice entries below, mixed at 32728 Hz.
#include "re4_platform.h"
#include "re4_kos.h"
#include "AEE.h"
#include "re4_audio_stream.h"
#include "re4_config.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>


extern "C" void re4dc_log(const char* fmt, ...);
extern "C" uint8_t* k3ds_aica_ram(void);

namespace {
constexpr int kVoices = 64;
constexpr int kRate = 22050;
constexpr int kFrames = 512;                    // per DSP buffer (~16 ms)
constexpr int kBuffers = 4;
constexpr uint32_t kRamMask = (2u << 20) - 1;

enum Fmt : uint8_t { kPcm16 = 0, kPcm8 = 1, kAdpcm = 2, kAdpcmLong = 3 };

struct Voice {
    // register image (16-bit words at 0x00..0x28, 4 bytes apart)
    uint16_t reg[16];
    bool on;                 // keyed on (sounding or releasing)
    bool releasing;
    bool kos;                // started by a KOS driver command (time-based position, no envelope)
    Fmt fmt;
    uint32_t sa;             // start, byte address in sound RAM
    uint32_t lsa, lea;       // loop start / end, samples
    bool loop;
    uint64_t pos;            // 32.32 sample position
    uint64_t step;           // per output sample
    int32_t gain_l, gain_r;  // Q12
    int32_t env;             // Q15 envelope level
    int32_t env_rel;         // per output sample, release decrement
    int32_t env_att;         // per output sample, attack increment
    // ADPCM decoder state, and the state saved at the loop start
    int32_t sig, quant, sig_l, quant_l;
    uint32_t dec_at;         // the next sample index the decoder will produce
    int16_t last;
};
Voice g_v[kVoices];
mutex_t g_lock = MUTEX_INITIALIZER_RECURSIVE;
bool g_ready;
static int16_t pcm[kFrames*2];
static bool media_ready;
static uint64_t silent_last_us,silent_fraction;


const int kQuantMul[16] = { 1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15 };
const int kQuantStep[8] = { 230, 230, 230, 230, 307, 409, 512, 614 };   // x/256: 0.8984, 1.1992, 1.5977, 2.0, 2.3984

// AICA envelope times (ms) by rate 0..31, as the driver's tables assume.
const float kAttackMs[32] = { 100000, 8100, 6000, 4000, 3000, 2000, 1500, 1000, 760, 500, 380, 250, 190, 130,
                              95, 63, 47, 31, 24, 15, 12, 7.9f, 6.0f, 3.8f, 3.0f, 2.0f, 1.6f, 1.1f, 0.85f, 0.53f, 0.40f, 0 };
const float kReleaseMs[32] = { 100000, 118200, 88600, 59100, 44300, 29600, 22200, 14800, 11100, 7400, 5500, 3700, 2800,
                               1800, 1400, 920, 690, 460, 340, 230, 170, 110, 85, 57, 43, 28, 22, 14, 11, 7.1f, 5.4f, 3.6f };

inline int32_t per_sample(float ms) {
    if (ms <= 0.0f) return 32768;
    const float n = ms * kRate / 1000.0f;
    const int32_t d = int32_t(32768.0f / (n < 1.0f ? 1.0f : n));
    return d < 1 ? 1 : d;
}

uint64_t pitch_step(uint16_t r) {
    int oct = (r >> 11) & 15;
    if (oct & 8) oct -= 16;
    const uint64_t fns = 1024 + (r & 1023);
    // 44100 * 2^oct * fns / 1024 samples per second -> per output sample, 32.32
    uint64_t s = (uint64_t(44100) * fns << 22) / kRate;   // 2^32 / 1024 = 2^22
    return oct >= 0 ? s << oct : s >> -oct;
}

// TL (0.375 dB steps), DISDL (0..15, 15 = 0 dB, -3 dB a step, 0 = off), DIPAN (bit 4: which side is attenuated).
void levels(Voice& v, int tl, int disdl, int dipan) {
    if (!disdl) { v.gain_l = v.gain_r = 0; return; }
    const float db = -0.375f * float(tl) - 3.0f * float(15 - disdl);
    const float g = powf(10.0f, db / 20.0f) * 4096.0f * 0.5f;   // 0.5: headroom for many voices
    const float side = (dipan & 15) == 15 ? 0.0f : powf(10.0f, -3.0f * float(dipan & 15) / 20.0f);
    const bool left_loud = (dipan & 0x10) != 0;
    v.gain_l = int32_t(g * (left_loud ? 1.0f : side));
    v.gain_r = int32_t(g * (left_loud ? side : 1.0f));
}

void reset_decoder(Voice& v) { v.sig = 0; v.quant = 0x7f; v.dec_at = 0; v.sig_l = 0; v.quant_l = 0x7f; v.last = 0; }

void key_on(Voice& v) {
    const uint16_t r0 = v.reg[0];
    v.fmt = Fmt((r0 >> 7) & 3);
    v.loop = (r0 & 0x200) != 0;
    v.sa = ((uint32_t(r0) & 0x7f) << 16 | v.reg[1]) & kRamMask;
    v.lsa = v.reg[2];
    v.lea = v.reg[3];
    v.pos = 0;
    v.step = pitch_step(v.reg[6]);
    const int ar = v.reg[4] & 31;
    v.env_att = per_sample(kAttackMs[ar]);
    v.env = ar >= 31 ? 32767 : 0;
    v.env_rel = per_sample(kReleaseMs[v.reg[5] & 31]);
    levels(v, v.reg[10] >> 8, (v.reg[9] >> 8) & 15, v.reg[9] & 31);
    reset_decoder(v);
    v.releasing = false;
    v.kos = false;
    v.on = true;
}

// sample i of the voice (sequential for ADPCM: the decoder runs forward, restarting at the loop start)
inline int32_t sample_at(Voice& v, uint32_t i, const uint8_t* ram) {
    switch (v.fmt) {
        case kPcm16: { int16_t s; memcpy(&s, ram + ((v.sa + i * 2) & kRamMask & ~1u), 2); return s; }
        case kPcm8: return int32_t(int8_t(ram[(v.sa + i) & kRamMask])) << 8;
        default: break;
    }
    if (i + 1 == v.dec_at) return v.last;
    if (i < v.dec_at) {                         // a loop jumped back
        if (v.fmt == kAdpcm && i >= v.lsa && v.dec_at > v.lsa) { v.sig = v.sig_l; v.quant = v.quant_l; v.dec_at = v.lsa; }
        else if (v.fmt == kAdpcmLong) v.dec_at = i;   // ring buffer: the state runs on
        else { v.sig = 0; v.quant = 0x7f; v.dec_at = 0; }
    }
    while (v.dec_at <= i) {
        if (v.dec_at == v.lsa) { v.sig_l = v.sig; v.quant_l = v.quant; }
        const uint8_t b = ram[(v.sa + (v.dec_at >> 1)) & kRamMask];
        const int n = (v.dec_at & 1) ? (b >> 4) : (b & 15);
        int32_t x = v.quant * kQuantMul[n];
        x = v.sig + (x >> 3);
        v.sig = x < -32768 ? -32768 : x > 32767 ? 32767 : x;
        int32_t q = (v.quant * kQuantStep[n & 7]) >> 8;
        v.quant = q < 0x7f ? 0x7f : q > 0x6000 ? 0x6000 : q;
        ++v.dec_at;
    }
    v.last = int16_t(v.sig);
    return v.sig;
}

void mix(int16_t* out, int frames) {
    static int32_t acc[kFrames * 2];
    memset(acc, 0, sizeof(int32_t) * size_t(frames) * 2);
    const uint8_t* ram = k3ds_aica_ram();
    mutex_lock(&g_lock);
    for (auto& v : g_v) {
        if (!v.on || !ram) continue;
        for (int f = 0; f < frames; ++f) {
            uint32_t i = uint32_t(v.pos >> 32);
            if (v.lea && i >= v.lea) {
                if (v.loop && v.lea > v.lsa) {
                    const uint64_t span = uint64_t(v.lea - v.lsa) << 32;
                    while ((v.pos >> 32) >= v.lea) v.pos -= span;
                    i = uint32_t(v.pos >> 32);
                } else { v.on = false; break; }
            }
            int32_t s = sample_at(v, i, ram);
            if (!v.kos) {
                if (v.releasing) {
                    v.env -= v.env_rel;
                    if (v.env <= 0) { v.env = 0; v.on = false; break; }
                } else if (v.env < 32767) {
                    v.env += v.env_att;
                    if (v.env > 32767) v.env = 32767;
                }
                s = (s * v.env) >> 15;
            }
            acc[2 * f] += (s * v.gain_l) >> 12;
            acc[2 * f + 1] += (s * v.gain_r) >> 12;
            v.pos += v.step;
        }
    }
    mutex_unlock(&g_lock);
    for (int k = 0; k < frames * 2; ++k) {
        const int32_t s = acc[k];
        out[k] = int16_t(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
}

}  // namespace
extern "C" {
void k3ds_audio_init(void){g_ready=true;}
int Re4Audio_Attach(IShell *shell){
#if RE4_ZEEBO_MUTE_AUDIO
    (void)shell;media_ready=false;silent_last_us=silent_fraction=0;
    Re4Zeebo_Log("AUDIO: disabled for first-frame test; no MediaPCM, no disc BGM");
    return 1;
#else
    media_ready=Re4AudioStream_Init(shell)!=0;return media_ready;
#endif
}
void Re4Audio_Pump(void){
    if(!g_ready)return;
#if RE4_ZEEBO_MUTE_AUDIO
    // Advance position/envelope without decoding samples or submitting PCM.
    const uint64_t now=timer_us_gettime64();
    const uint64_t dt=silent_last_us && now-silent_last_us<250000?now-silent_last_us:0;
    silent_last_us=now;silent_fraction+=dt*kRate;
    const uint64_t samples=silent_fraction/1000000;silent_fraction%=1000000;
    if(!samples)return;
    mutex_lock(&g_lock);
    for(auto &v:g_v)if(v.on){
        v.pos+=v.step*samples;
        const uint64_t end=uint64_t(v.lea)<<32,begin=uint64_t(v.lsa)<<32;
        if(v.pos>=end){
            if(v.loop && end>begin)v.pos=begin+(v.pos-begin)%(end-begin);
            else {v.pos=end;v.on=false;}
        }
        if(!v.kos){
            const int64_t env=v.releasing?int64_t(v.env)-int64_t(v.env_rel)*int64_t(samples):
                int64_t(v.env)+int64_t(v.env_att)*int64_t(samples);
            v.env=env<0?0:env>32767?32767:int32_t(env);
            if(v.releasing && !v.env)v.on=false;
        }
    }
    mutex_unlock(&g_lock);return;
#endif
    if(!media_ready){
        // Channel completion must keep advancing if the firmware refuses PCM.
        static uint64_t last;static uint64_t fractional;
        const uint64_t now=timer_us_gettime64(),delta=last&&now-last<250000?now-last:0;last=now;
        fractional+=delta*kRate;
        while(fractional>=uint64_t(kFrames)*1000000){mix(pcm,kFrames);fractional-=uint64_t(kFrames)*1000000;}
        return;
    }
    for(unsigned i=0;i<4&&Re4AudioStream_Buffered()<16384;++i){mix(pcm,kFrames);Re4AudioStream_Push(pcm,sizeof pcm);}
}
void Re4Audio_Suspend(void){Re4AudioStream_Suspend();media_ready=false;silent_last_us=silent_fraction=0;}
void Re4Audio_Close(void){Re4AudioStream_Close();media_ready=false;g_ready=false;memset(g_v,0,sizeof g_v);}

// AICA channel register write (address inside the AICA's register space: 0x00700000 + ch * 0x80 + reg).
void k3ds_aica_reg_write(uint32_t r, uint32_t value) {
    if (r < 0x00700000u || r >= 0x00702000u) return;
    const int ch = int((r - 0x00700000u) >> 7), reg = int((r & 0x7f) >> 2);
    if (reg >= 16) return;
    mutex_lock(&g_lock);
    Voice& v = g_v[ch];
    v.reg[reg] = uint16_t(value);
    switch (reg) {
        case 0:
            if (value & 0x8000) {               // KYONEX: every channel follows its KYONB
                for (auto& x : g_v) {
                    const bool kb = (x.reg[0] & 0x4000) != 0;
                    if (kb && (!x.on || x.releasing || x.kos)) key_on(x);
                    else if (!kb && x.on && !x.kos) x.releasing = true;
                }
            }
            break;
        case 6: if (v.on && !v.kos) v.step = pitch_step(uint16_t(value)); break;
        case 9: case 10: if (v.on && !v.kos) levels(v, v.reg[10] >> 8, (v.reg[9] >> 8) & 15, v.reg[9] & 31); break;
        default: break;
    }
    mutex_unlock(&g_lock);
}
// KEYONB as the AICA reports it for a channel that is still sounding
int k3ds_aica_voice_on(int ch) { return ch >= 0 && ch < kVoices && g_v[ch].on && !g_v[ch].releasing; }

// KOS driver channels (movie audio): type 0 16-bit, 1 8-bit, 3 ADPCM; vol / pan 0..255; position from `start_pos`.
void k3ds_aica_kos_start(int ch, uint32_t base, uint32_t type, uint32_t length, bool loop, uint32_t freq,
                         uint32_t vol, uint32_t pan) {
    if (ch < 0 || ch >= kVoices) return;
    mutex_lock(&g_lock);
    Voice& v = g_v[ch];
    memset(&v, 0, sizeof v);
    v.fmt = type == 0 ? kPcm16 : type == 1 ? kPcm8 : kAdpcm;
    v.sa = base & kRamMask;
    v.lsa = 0; v.lea = length; v.loop = loop;
    v.step = (uint64_t(freq) << 32) / kRate;
    const float g = float(vol > 255 ? 255 : vol) / 255.0f * 4096.0f * 0.7f;
    const float p = float(pan > 255 ? 255 : pan) / 255.0f;
    v.gain_l = int32_t(g * (p < 0.5f ? 1.0f : (1.0f - p) * 2.0f));
    v.gain_r = int32_t(g * (p > 0.5f ? 1.0f : p * 2.0f));
    reset_decoder(v);
    v.env = 32767;
    v.kos = true;
    v.on = true;
    mutex_unlock(&g_lock);
}
void k3ds_aica_kos_stop(int ch) {
    if (ch < 0 || ch >= kVoices) return;
    mutex_lock(&g_lock);
    if (g_v[ch].kos) g_v[ch].on = false;
    mutex_unlock(&g_lock);
}
// the mixer's own play position of a KOS channel (samples), for aica_channel_t.pos
int k3ds_aica_kos_pos(int ch, uint32_t* pos) {
    if (ch < 0 || ch >= kVoices || !g_ready) return 0;
    const Voice& v = g_v[ch];
    if (!v.kos) return 0;
    uint32_t p = uint32_t(v.pos >> 32);
    if (v.lea && p >= v.lea) p = v.lea - 1;
    *pos = p;
    return 1;
}
int k3ds_audio_ready(void) { return g_ready; }

}  // extern "C"
