#ifndef RE4_ZEEBO_RENDERER_H
#define RE4_ZEEBO_RENDERER_H
#include "re4_gles.h"
#ifdef __cplusplus
struct Scene;
extern "C" {
#else
struct Scene;
#endif
void Re4Renderer_Attach(Re4GLES *gfx);
void Re4Renderer_Detach(void);
int Re4Renderer_Prepare(void);
int Re4Renderer_Draw(const struct Scene *scene);
unsigned Re4Renderer_Frames(void);
#ifdef __cplusplus
}
#endif
#endif
