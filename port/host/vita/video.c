/* The display and input on the Vita: vitaGL (GL ES 2 class) on the 960x544 screen, both DS
 * screens stacked and scaled to the screen's height (render/khr_gl_present.c), no vsync wait
 * (the runtime paces frames to the DS's VBlank). Buttons by position, as the DS has them:
 * circle = A, cross = B, triangle = X, square = Y, L, R, START, SELECT, D-pad or left stick.
 * Hold L + R + START + SELECT to quit. Our own code. */
#include <stdio.h>
#include <stdlib.h>

#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>

#include "khr_runtime.h"
#include "../../render/khr_render3d.h"

int khr_host_video_init(void)
{
    /* leave 16 MiB of user memory to the system (newlib's heap is already reserved) */
    /* the return value says whether the resolution fell back, not whether it worked */
    vglInitExtended(0x100000, 960, 544, 16 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE);
    vglWaitVblankStart(GL_FALSE);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    fprintf(stderr, "khrevita: vitaGL up: %s / %s\n", (const char *)glGetString(GL_RENDERER),
            (const char *)glGetString(GL_VERSION));
    return 0;
}

unsigned int khr_host_poll(void)
{
    static const struct {
        unsigned int button, key;
    } map[] = {
        {SCE_CTRL_CIRCLE, KHR_KEY_A},     {SCE_CTRL_CROSS, KHR_KEY_B},   {SCE_CTRL_TRIANGLE, KHR_KEY_X},
        {SCE_CTRL_SQUARE, KHR_KEY_Y},     {SCE_CTRL_LTRIGGER, KHR_KEY_L}, {SCE_CTRL_RTRIGGER, KHR_KEY_R},
        {SCE_CTRL_START, KHR_KEY_START},  {SCE_CTRL_SELECT, KHR_KEY_SELECT}, {SCE_CTRL_UP, KHR_KEY_UP},
        {SCE_CTRL_DOWN, KHR_KEY_DOWN},    {SCE_CTRL_LEFT, KHR_KEY_LEFT}, {SCE_CTRL_RIGHT, KHR_KEY_RIGHT},
    };
    const unsigned int quit = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_START | SCE_CTRL_SELECT;
    SceCtrlData pad;
    unsigned int keys = 0, i;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0)
        return 0;
    if ((pad.buttons & quit) == quit) {
        fprintf(stderr, "khrevita: quit by buttons\n");
        sceKernelExitProcess(0);
    }
    for (i = 0; i < sizeof map / sizeof map[0]; i++)
        if (pad.buttons & map[i].button)
            keys |= map[i].key;
    if (pad.lx < 64) keys |= KHR_KEY_LEFT;
    if (pad.lx > 192) keys |= KHR_KEY_RIGHT;
    if (pad.ly < 64) keys |= KHR_KEY_UP;
    if (pad.ly > 192) keys |= KHR_KEY_DOWN;
    if ((keys & (KHR_KEY_LEFT | KHR_KEY_RIGHT)) == (KHR_KEY_LEFT | KHR_KEY_RIGHT))
        keys &= ~(KHR_KEY_LEFT | KHR_KEY_RIGHT);
    if ((keys & (KHR_KEY_UP | KHR_KEY_DOWN)) == (KHR_KEY_UP | KHR_KEY_DOWN))
        keys &= ~(KHR_KEY_UP | KHR_KEY_DOWN);
    return keys;
}

int khr_host_gl_current(void)
{
    return 1;
}

int khr_gl_offscreen_current(void)
{
    return 0;
}

void khr_host_present(const unsigned int *pixels, int w, int h)
{
    if (khr_gl_present(pixels, w, h, 960, 544))
        vglSwapBuffers(GL_FALSE);
}
