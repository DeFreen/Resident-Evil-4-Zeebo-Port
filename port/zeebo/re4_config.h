#ifndef RE4_ZEEBO_CONFIG_H
#define RE4_ZEEBO_CONFIG_H
/* Early console validation: keep sound-driver state, without output or disc BGM. */
#ifndef RE4_ZEEBO_MUTE_AUDIO
#define RE4_ZEEBO_MUTE_AUDIO 1
#endif
#ifndef RE4_ZEEBO_VRAM_BYTES
#define RE4_ZEEBO_VRAM_BYTES (4u << 20)
#endif
/* Render-only, source distances are millimetres. Regenerate exported engine
   inputs after changing this profile (option_rows.cpp and native_ui.cpp). */
#ifndef RE4_ZEEBO_DRAW_FAR
#define RE4_ZEEBO_DRAW_FAR 7000.0f
#endif
#ifndef RE4_ZEEBO_FOG_START
#define RE4_ZEEBO_FOG_START 3000.0f
#endif
/* Largest decoded size of world (fogged 3D) textures; HUD/fonts/video keep
   256. 128 = 4x less decode/upload/VRAM per big texture. 64 = very low. */
#ifndef RE4_ZEEBO_WORLD_TEX_MAX
#define RE4_ZEEBO_WORLD_TEX_MAX 32u
#endif
/* 1 = after the first real scene, log only PERF, PACE windows and failures */
#ifndef RE4_ZEEBO_LOG_QUIET
#define RE4_ZEEBO_LOG_QUIET 1
#endif
#endif
