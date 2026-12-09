#ifndef RE4_ZEEBO_GLES_H
#define RE4_ZEEBO_GLES_H

#include "AEEAppGen.h"
#include "AEEGL.h"

typedef struct Re4GLES {
    IGL *gl;
    IEGL *egl;
    IBitmap *bitmap;
    IDIB *dib;
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    int width, height, stage;
    int screen_width, screen_height;
    boolean surface_scaled;
} Re4GLES;

#ifdef __cplusplus
extern "C" {
#endif
boolean Re4GLES_Init(Re4GLES *gfx, IShell *shell, IDisplay *display);
boolean Re4GLES_MakeCurrent(Re4GLES *gfx);
boolean Re4GLES_Present(Re4GLES *gfx);
IGL *Re4GLES_Interface(Re4GLES *gfx);
void Re4GLES_Shutdown(Re4GLES *gfx);
#ifdef __cplusplus
}
#endif

#endif
