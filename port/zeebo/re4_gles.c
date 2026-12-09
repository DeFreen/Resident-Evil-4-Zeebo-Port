#include "re4_gles.h"
#include "AEEStdLib.h"
#include "re4_renderer.h"
#include "re4_runtime.h"
#include <stdio.h>

void Re4GLES_Shutdown(Re4GLES *gfx) {
    int failed_stage;
    if (!gfx) return;
    failed_stage = gfx->stage;
    if (gfx->context != EGL_NO_CONTEXT) {
        Re4GLES_MakeCurrent(gfx);
        Re4Renderer_Detach();
    }
    if (gfx->egl && gfx->display != EGL_NO_DISPLAY) {
        IEGL_eglMakeCurrent(gfx->egl, gfx->display, EGL_NO_SURFACE,
                            EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (gfx->surface_scaled && gfx->surface != EGL_NO_SURFACE) {
            typedef EGLBoolean (*EnableScaleFn)(EGLDisplay,EGLSurface,EGLBoolean);
            EnableScaleFn disable=(EnableScaleFn)IEGL_eglGetProcAddress(gfx->egl,"eglSurfaceScaleEnableQUALCOMM");
            if(disable)disable(gfx->display,gfx->surface,EGL_FALSE);
        }
        if (gfx->context != EGL_NO_CONTEXT)
            IEGL_eglDestroyContext(gfx->egl, gfx->display, gfx->context);
        if (gfx->surface != EGL_NO_SURFACE)
            IEGL_eglDestroySurface(gfx->egl, gfx->display, gfx->surface);
        IEGL_eglTerminate(gfx->egl, gfx->display);
    }
    if (gfx->dib) IDIB_Release(gfx->dib);
    if (gfx->bitmap) IBITMAP_Release(gfx->bitmap);
    if (gfx->gl) IGL_Release(gfx->gl);
    if (gfx->egl) IEGL_Release(gfx->egl);
    MEMSET(gfx, 0, sizeof(*gfx));
    gfx->display = EGL_NO_DISPLAY;
    gfx->surface = EGL_NO_SURFACE;
    gfx->context = EGL_NO_CONTEXT;
    gfx->stage = failed_stage;
}

boolean Re4GLES_Init(Re4GLES *gfx, IShell *shell, IDisplay *display) {
    EGLConfig config;
    const EGLint attributes[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RED_SIZE,5,
        EGL_GREEN_SIZE,6,EGL_BLUE_SIZE,5,EGL_DEPTH_SIZE,16,EGL_STENCIL_SIZE,0,EGL_NONE};
    EGLint count = 0;
    AEEDeviceInfo info;
    if (!gfx || !shell || !display) return FALSE;
    MEMSET(gfx, 0, sizeof(*gfx));
    gfx->display = EGL_NO_DISPLAY;
    gfx->surface = EGL_NO_SURFACE;
    gfx->context = EGL_NO_CONTEXT;
    info.wStructSize = sizeof(info);
    ISHELL_GetDeviceInfo(shell, &info);
    gfx->screen_width = info.cxScreen;
    gfx->screen_height = info.cyScreen;
    gfx->width = 320;
    gfx->height = 240;

    gfx->stage = 1;
    if (SUCCESS != ISHELL_CreateInstance(shell, AEECLSID_GL, (void **)&gfx->gl)) goto fail;
    gfx->stage = 2;
    if (SUCCESS != ISHELL_CreateInstance(shell, AEECLSID_EGL, (void **)&gfx->egl)) goto fail;
    gfx->stage = 3;
    gfx->display = IEGL_eglGetDisplay(gfx->egl, EGL_DEFAULT_DISPLAY);
    if (gfx->display == EGL_NO_DISPLAY) goto fail;
    gfx->stage = 4;
    if (EGL_FALSE == IEGL_eglInitialize(gfx->egl, gfx->display, 0, 0)) goto fail;
    gfx->stage = 5;
    if (EGL_FALSE == IEGL_eglChooseConfig(gfx->egl,gfx->display,attributes,&config,1,&count) || count<1) {
        if(EGL_FALSE == IEGL_eglGetConfigs(gfx->egl,gfx->display,&config,1,&count) || count<1)goto fail;
    }
    gfx->stage = 6;
    if (SUCCESS != IDISPLAY_GetDeviceBitmap(display, &gfx->bitmap)) goto fail;
    if (SUCCESS != IBITMAP_QueryInterface(gfx->bitmap, AEECLSID_DIB, (void **)&gfx->dib)) goto fail;
    gfx->stage = 7;
    gfx->surface = IEGL_eglCreateWindowSurface(gfx->egl, gfx->display, config,
                                                (NativeWindowType)gfx->dib, 0);
    if (gfx->surface == EGL_NO_SURFACE) goto fail;
    /* Q3Dimension scaling must be configured before the surface is current.
       Keep the game's logical 640x480 projection; rasterize in 320x240 and
       scale the resulting image to the television through the EGL extension. */
    {
        typedef struct { EGLint x,y,width,height; } ScaleRect;
        typedef EGLBoolean (*SetScaleFn)(EGLDisplay,EGLSurface,ScaleRect*,ScaleRect*);
        typedef EGLBoolean (*EnableScaleFn)(EGLDisplay,EGLSurface,EGLBoolean);
        SetScaleFn set_scale=(SetScaleFn)IEGL_eglGetProcAddress(gfx->egl,"eglSetSurfaceScaleQUALCOMM");
        EnableScaleFn enable_scale=(EnableScaleFn)IEGL_eglGetProcAddress(gfx->egl,"eglSurfaceScaleEnableQUALCOMM");
        ScaleRect src={0,0,320,240};
        char message[144];
        if(set_scale && enable_scale) {
            gfx->surface_scaled=set_scale(gfx->display,gfx->surface,&src,0) &&
                enable_scale(gfx->display,gfx->surface,EGL_TRUE);
            if(!gfx->surface_scaled) {
                src.width=gfx->screen_width;src.height=gfx->screen_height;
                set_scale(gfx->display,gfx->surface,&src,0);
                enable_scale(gfx->display,gfx->surface,EGL_FALSE);
            }
        }
        snprintf(message,sizeof message,"GLES: render=320x240 window=%dx%d QCOM_scale=%s",
                 gfx->screen_width,gfx->screen_height,gfx->surface_scaled?"ON":"UNAVAILABLE (unscaled 320x240)");
        Re4Zeebo_Log(message);
    }
    gfx->stage = 8;
    gfx->context = IEGL_eglCreateContext(gfx->egl, gfx->display, config, EGL_NO_CONTEXT, 0);
    if (gfx->context == EGL_NO_CONTEXT) goto fail;
    gfx->stage = 9;
    if (!Re4GLES_MakeCurrent(gfx)) goto fail;
    IGL_glViewport(gfx->gl, 0, 0, gfx->width, gfx->height);
    IGL_glDisable(gfx->gl, GL_DITHER);
    gfx->stage = 10;
    Re4Renderer_Attach(gfx);
    return TRUE;

fail:
    Re4GLES_Shutdown(gfx);
    return FALSE;
}

boolean Re4GLES_MakeCurrent(Re4GLES *gfx) {
    return gfx && gfx->egl && gfx->display != EGL_NO_DISPLAY && gfx->surface != EGL_NO_SURFACE &&
           gfx->context != EGL_NO_CONTEXT &&
           IEGL_eglMakeCurrent(gfx->egl, gfx->display, gfx->surface, gfx->surface, gfx->context) != EGL_FALSE;
}

boolean Re4GLES_Present(Re4GLES *gfx) {
    if (!Re4GLES_MakeCurrent(gfx)) return FALSE;
    return IEGL_eglSwapBuffers(gfx->egl, gfx->display, gfx->surface) != EGL_FALSE;
}

IGL *Re4GLES_Interface(Re4GLES *gfx) { return gfx ? gfx->gl : NULL; }
