/* An offscreen GL ES 2 context for the 3D renderer when there is no window (KHR_HEADLESS=1) or the
 * window draws without GL: EGL on Mesa's surfaceless platform, else the default display with a 1x1
 * pbuffer, else Mesa's software EGL device (no display server and no usable GPU driver). The
 * renderer draws into framebuffer objects of its own, so the context needs no surface of any size. Returns 0 when EGL or GL ES 2 is not there (the software rasteriser then
 * draws the 3D). */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static EGLDisplay display = EGL_NO_DISPLAY;
static EGLContext context = EGL_NO_CONTEXT;
static EGLSurface surface = EGL_NO_SURFACE;
static int state; /* 0 not tried, 1 ready, -1 failed */

static int try_display(EGLDisplay d, int surfaceless)
{
    static const EGLint config_attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                          EGL_NONE};
    /* (EGL_SURFACE_TYPE defaults to windows, which a surfaceless display has none of) */
    static const EGLint surfaceless_attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_DONT_CARE,
                                               EGL_NONE};
    static const EGLint context_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    static const EGLint pbuffer_attrs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    EGLConfig config;
    EGLint n = 0, major, minor;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, &major, &minor))
        return 0;
    if (!eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(d, surfaceless ? surfaceless_attrs : config_attrs, &config, 1, &n) || n < 1) {
        eglTerminate(d);
        return 0;
    }
    context = eglCreateContext(d, config, EGL_NO_CONTEXT, context_attrs);
    if (context == EGL_NO_CONTEXT) {
        eglTerminate(d);
        return 0;
    }
    if (!surfaceless) {
        surface = eglCreatePbufferSurface(d, config, pbuffer_attrs);
        if (surface == EGL_NO_SURFACE) {
            eglDestroyContext(d, context);
            context = EGL_NO_CONTEXT;
            eglTerminate(d);
            return 0;
        }
    }
    if (!eglMakeCurrent(d, surface, surface, context)) {
        if (surface != EGL_NO_SURFACE)
            eglDestroySurface(d, surface);
        eglDestroyContext(d, context);
        context = EGL_NO_CONTEXT;
        surface = EGL_NO_SURFACE;
        eglTerminate(d);
        return 0;
    }
    display = d;
    return 1;
}

int khr_gl_offscreen_current(void)
{
    if (state == 0) {
        const char *ext = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
        PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform_display =
            (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
        state = -1;
        if (ext && strstr(ext, "EGL_MESA_platform_surfaceless") && get_platform_display &&
            try_display(get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL), 1))
            state = 1;
        else if (try_display(eglGetDisplay(EGL_DEFAULT_DISPLAY), 0))
            state = 1;
        else if (ext && strstr(ext, "EGL_EXT_device_enumeration") && get_platform_display) {
            PFNEGLQUERYDEVICESEXTPROC query_devices = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
            PFNEGLQUERYDEVICESTRINGEXTPROC device_string =
                (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
            EGLDeviceEXT devices[8];
            EGLint n = 0, i;
            if (query_devices && device_string && query_devices(8, devices, &n)) {
                for (i = 0; i < n && state != 1; i++) {
                    const char *dext = device_string(devices[i], EGL_EXTENSIONS);
                    if (dext && strstr(dext, "EGL_MESA_device_software") &&
                        try_display(get_platform_display(EGL_PLATFORM_DEVICE_EXT, devices[i], NULL), 1))
                        state = 1;
                }
            }
        }
        if (state == 1)
            fprintf(stderr, "khrevita: offscreen GL ES context (EGL%s)\n", surface == EGL_NO_SURFACE ? ", surfaceless" : "");
        else
            fprintf(stderr, "khrevita: no offscreen GL ES context: the 3D is drawn in software\n");
    }
    if (state != 1)
        return 0;
    if (eglGetCurrentContext() != context)
        eglMakeCurrent(display, surface, surface, context);
    return 1;
}
