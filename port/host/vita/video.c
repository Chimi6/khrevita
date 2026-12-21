/* The display and input on the Vita: vitaGL (GL ES 2 class) on the 960x544 screen, both DS
 * screens stacked and scaled to the screen's height (render/khr_gl_present.c), no vsync wait
 * (the runtime paces frames to the DS's VBlank). Buttons by position, as the DS has them:
 * circle = A, cross = B, triangle = X, square = Y, L, R, START, SELECT, D-pad or left stick (eight
 * directions, as the D-pad). Start and Select together: the settings menu (render/khr_menu.h), where the
 * game is quit. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>
#include <vitashark.h>

#include "khr_runtime.h"
#include "../../render/khr_gl3d.h"
#include "../../render/khr_render3d.h"
#include "../../render/khr_layout.h"

/* vitaGL's pools (docs/port/vita.md, Memory) */
#define KHR_VGL_RAM (32 * 1024 * 1024)
#define KHR_VGL_CDRAM (64 * 1024 * 1024)
#define KHR_VGL_PHYCONT (8 * 1024 * 1024)

/* The shader compiler's messages (SceShaccCg through vitaShaRK, which vitaGL calls at glLinkProgram)
 * into the log: vitaGL's own build does not check a failed compile and faults in sceGxm. */
static void shader_log(const char *msg, shark_log_level level, int line)
{
    static const char *const names[] = {"info", "warning", "error"};
    fprintf(stderr, "khrevita: shader compiler %s (line %d): %s\n", (unsigned)level < 3 ? names[level] : "?", line,
            msg ? msg : "");
}

int khr_host_video_init(void)
{
    /* An explicit budget, not "all but a threshold" (vglInitExtended took every byte of CDRAM and
     * phycont and all user memory but 16 MiB): the game draws a 256x192 picture per screen, a few
     * textures and one FBO. vitaGL falls back to newlib's heap when a pool runs out (extra mem).
     * The return value says whether the resolution fell back, not whether it worked. */
    vglInitWithCustomSizes(0x100000, 960, 544, KHR_VGL_RAM, KHR_VGL_CDRAM, KHR_VGL_PHYCONT, 0,
                           SCE_GXM_MULTISAMPLE_NONE);
    vglWaitVblankStart(GL_FALSE);
    shark_install_log_cb(shader_log);
    shark_set_warnings_level(SHARK_WARN_MEDIUM);
    /* compile at glCompileShader (vertex then fragment, as the renderers do), so that the compile
     * status is real and a failed shader is reported and left out instead of faulting at the link */
    vglSetSemanticBindingMode(VGL_MODE_SHADER_PAIR);
    /* End vitaGL's boot splash now: it runs on its own thread (priority 64, all cores) until the
     * first scene begins, and an exit while it runs faults in it (a crash dump and an error dialog
     * that blocks the next launch). The first glClear waits for its fade-out (about 1 s). */
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    vglSwapBuffers(GL_FALSE);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    fprintf(stderr, "khrevita: vitaGL up: %s / %s\n", (const char *)glGetString(GL_RENDERER),
            (const char *)glGetString(GL_VERSION));
    return 0;
}

/* Shader compile checks (KHR_SHADER_CHECK in env.txt, run at stage 3 of a staged run, host/vita/main.c):
 * "1" compiles the 3D program's shaders, "file" ux0:data/khrevita/check.vert and check.frag (either
 * may be missing: the 3D program's is used), vertex then fragment, and logs which compile; nothing
 * is linked. SceShaccCg fails every later compile after a "fatal internal error" (and restarting it
 * faults), so one run checks one pair; write new GLSL to the files and run again. */
static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *text;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    text = malloc((size_t)n + 1);
    n = (long)fread(text, 1, (size_t)n, f);
    text[n] = 0;
    fclose(f);
    return text;
}

static int try_compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    glDeleteShader(s);
    return ok;
}

void khr_vita_shader_check(void (*crumb)(const char *fmt, ...))
{
    const char *which = getenv("KHR_SHADER_CHECK"), *vs, *fs;
    char *fv = NULL, *ff = NULL;
    int okv, okf;
    if (!which)
        return;
    khr_gl3d_sources(&vs, &fs);
    if (!strcmp(which, "file")) {
        fv = read_text("ux0:data/khrevita/check.vert");
        ff = read_text("ux0:data/khrevita/check.frag");
    }
    okv = try_compile(GL_VERTEX_SHADER, fv ? fv : vs);
    okf = okv && try_compile(GL_FRAGMENT_SHADER, ff ? ff : fs);
    fprintf(stderr, "khrevita: shader check (%s): vertex %s, fragment %s\n", which, okv ? "ok" : "FAILED",
            okf ? "ok" : "FAILED");
    crumb("shader check: %d %d", okv, okf);
    free(fv);
    free(ff);
}

/* The left stick as the D-pad (the game reads eight directions): past a dead zone, the direction's
 * sector of 45 degrees gives one or two of the arrows. */
static unsigned int stick_keys(int x, int y)
{
    const int dx = x - 128, dy = y - 128;
    const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    unsigned int keys = 0;
    if (dx * dx + dy * dy < 48 * 48)
        return 0;
    /* tan(22.5 degrees) ~ 0.4142 = 53/128 */
    if (ax * 128 > ay * 53)
        keys |= dx < 0 ? KHR_KEY_LEFT : KHR_KEY_RIGHT;
    if (ay * 128 > ax * 53)
        keys |= dy < 0 ? KHR_KEY_UP : KHR_KEY_DOWN;
    return keys;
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
    /* Start and Select pressed together open the settings menu (the game uses each alone, never both): the
     * game gets those two buttons CHORD_WAIT VBlanks late (a short press stays as long), so that the other
     * has time to join; from a chord until both are released, neither reaches the game. */
    enum { CHORD_WAIT = 3 };
    const unsigned int chord = SCE_CTRL_START | SCE_CTRL_SELECT;
    static unsigned int history[CHORD_WAIT + 1], at, in_chord;
    SceCtrlData pad;
    unsigned int keys = 0, i, buttons;
    /* every idle timer (screen dimming and off, suspend), as a button press would: the game is played
     * with the buttons the system sees, but scripted and demo runs press none */
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0)
        return 0;
    buttons = pad.buttons;
    if ((buttons & chord) == chord && !in_chord) {
        in_chord = 1;
        khr_menu_request = 1;
        for (i = 0; i <= CHORD_WAIT; i++)
            history[i] = 0; /* the first of the two, still on its way, never reaches the game */
    }
    if (!(buttons & chord))
        in_chord = 0;
    at = (at + 1) % (CHORD_WAIT + 1);
    history[at] = in_chord ? 0 : buttons & chord;
    buttons = (buttons & ~chord) | history[(at + 1) % (CHORD_WAIT + 1)]; /* CHORD_WAIT VBlanks ago */
    for (i = 0; i < sizeof map / sizeof map[0]; i++)
        if (buttons & map[i].button)
            keys |= map[i].key;
    {
        /* The rear touch pad: a tap in its top right corner shows or hides the bottom screen's overlay (the
         * minimap box; the settings menu does the same); the rest of the pad does nothing, so that holding the
         * Vita does not press anything. The front one (1920x1088 for the 960x544 picture) goes through the
         * active layout to the DS's lower screen, which the game reads as its touch panel. */
        static int back_down, back_corner;
        SceTouchData t;
        if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &t, 1) >= 0) {
            if (t.reportNum > 0 && !back_down)
                back_corner = t.report[0].x > 1500 && t.report[0].y < 300;
            if (t.reportNum == 0 && back_down && back_corner)
                khr_layout_set_overlay(!khr_layout_overlay());
            if (t.reportNum > 0 && !(t.report[0].x > 1500 && t.report[0].y < 300))
                back_corner = 0; /* slid out of the corner: not a tap */
            back_down = t.reportNum > 0;
        }
        khr_touch.down = 0;
        if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) >= 0 && t.reportNum > 0)
            khr_touch.down = khr_layout_touch(t.report[0].x / 2, t.report[0].y / 2, &khr_touch.x, &khr_touch.y);
    }
    keys |= stick_keys(pad.lx, pad.ly);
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

int khr_host_present_gl(int upper_engine, const unsigned int *pixels)
{
    if (!khr_layout_present_gl(upper_engine, pixels, 960, 544))
        return 0;
    vglSwapBuffers(GL_FALSE);
    return 1;
}
