/* The display and input on the Vita: vitaGL (GL ES 2 class) on the 960x544 screen, both DS
 * screens stacked and scaled to the screen's height (render/khr_gl_present.c), no vsync wait
 * (the runtime paces frames to the DS's VBlank). Buttons by position, as the DS has them:
 * circle = A, cross = B, triangle = X, square = Y, L, R, START, SELECT, D-pad or left stick (eight
 * directions, as the D-pad). The right stick: the shortcuts, or the camera (render/khr_shortcuts.h). Start and Select together: the settings menu (render/khr_display.c tells the
 * chord apart, render/khr_menu.h). Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/touch.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/ime_dialog.h>
#include <psp2/system_param.h>
#include <psp2/power.h>
#include <vitaGL.h>
#include <vitashark.h>

#include "khr_runtime.h"
#include "../../runtime/khr_prof.h"
#include "../../render/khr_gl3d.h"
#include "../../render/khr_render3d.h"
#include "../../render/khr_layout.h"
#include "../../render/khr_menu.h"
#include "../../render/khr_power.h"
#include "../../render/khr_shortcuts.h"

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

/* Memory the GPU reads, for the 3D's vertices (render/khr_gl3d.h): written by the CPU once, never read by it. */

static void *stream_alloc(unsigned int size)
{
    void *p = vglAlloc(size, VGL_MEM_RAM);
    return p ? p : vglAlloc(size, VGL_MEM_VRAM);
}

static void stream_free(void *memory)
{
    if (memory)
        vglFree(memory);
}

static void stream_use(unsigned int target, void *memory)
{
    vglBufferData(target, memory); /* vitaGL draws from it and leaves it to us */
}

/* A start that has to compile the programs (some 20 s, else with a black screen) says so: a picture drawn by the CPU and
 * handed to the display itself, so that nothing of GL's state is touched. vitaGL's next swap shows its own again. */
static SceUID notice_block = -1;
static int notice_swaps;

extern void (*khr_gl_making)(int before, int total); /* render/khr_glcache.h (its GL ES header clashes with vitaGL.h) */

static void show_notice(const char *title, const char *line, int before, int total)
{
    SceDisplayFrameBuf fb;
    void *base = NULL;
    if (notice_block < 0)
        notice_block = sceKernelAllocMemBlock("khr notice", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 0x200000, NULL);
    if (notice_block < 0 || sceKernelGetMemBlockBase(notice_block, &base) < 0)
        return; /* no room: a black screen, as before */
    notice_swaps = 0;
    khr_menu_notice(base, 960, title, line, before, total);
    memset(&fb, 0, sizeof fb);
    fb.size = sizeof fb;
    fb.base = base;
    fb.pitch = 960;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = 960;
    fb.height = 544;
    {
        const int r = sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
        if (r < 0)
            fprintf(stderr, "khrevita: the start's notice cannot be shown (0x%08x)\n", (unsigned)r);
    }
}

static void notice(int before, int total)
{
    show_notice("Preparing the graphics", "First start only. This takes about a minute.", before, total);
}

/* What keeps the game from starting, said on the screen until a button is pressed; then the app closes. Before vitaGL is up. */
void khr_vita_cannot_start(const char *title, const char *line)
{
    SceCtrlData pad;
    int i;
    fprintf(stderr, "khrevita: cannot start: %s: %s\n", title, line);
    show_notice(title, line, 0, 0);
    sceKernelDelayThread(1000000); /* the press that opened the app is over */
    for (i = 0; i < 20 * 300; i++) {
        memset(&pad, 0, sizeof pad);
        if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && pad.buttons)
            break;
        sceKernelDelayThread(50000);
    }
    sceKernelExitProcess(0);
}

/* The pictures as the display takes them (vitaGL's display thread, just before each is handed over): how many came in the same refresh as the one
 * before, and how many refreshes went by without a new one. For the log (khr_vita_display_report). */
static volatile unsigned int shown_all, shown_same, shown_missed;

static void on_display(void *picture)
{
    static int last;
    const int now = sceDisplayGetVcount();
    (void)picture;
    if (shown_all) {
        if (now == last)
            shown_same++;
        else
            shown_missed += (unsigned int)((now - last) & 0xffff) - 1;
    }
    last = now;
    shown_all++;
}

int khr_vita_display_report(char *text, unsigned int size)
{
    static unsigned int all, same, missed;
    const unsigned int a = shown_all, s = shown_same, m = shown_missed;
    const int n = snprintf(text, size, "khrevita: display: %u pictures, %u in the same refresh as the one before, %u refreshes without a new one\n",
                           a - all, s - same, m - missed);
    all = a;
    same = s;
    missed = m;
    return n;
}

/* A mod's texture as it was made ready (mods/khr_mods_texmake.c): all its sizes in one block, in the GPU's own order, so that nothing is left to
 * do but to copy it. Through glCompressedTexImage2D each size would move the ones before, while the GPU may still be putting them in order. */
static int mod_texture(const void *data, unsigned int bytes, int form, int w, int h, int levels)
{
    static const SceGxmTextureFormat formats[] = {SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR, SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR};
    void *to = vglForceAllocAligned(16, bytes, GL_TRUE);
    if (!to)
        return 0;
    memcpy(to, data, bytes);
    vglSetupTexture(GL_TEXTURE_2D, to, formats[form], SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, w, h, levels); /* (vitaGL frees it with the texture) */
    return 1;
}

static void notice_swapped(void)
{
    if (notice_block >= 0 && ++notice_swaps > 8) { /* long off the screen */
        sceKernelFreeMemBlock(notice_block);
        notice_block = -1;
    }
}

int khr_host_video_init(void)
{
    /* An explicit budget, not "all but a threshold" (vglInitExtended took every byte of CDRAM and
     * phycont and all user memory but 16 MiB): the game draws a 256x192 picture per screen, a few
     * textures and one FBO. vitaGL falls back to newlib's heap when a pool runs out (extra mem).
     * The return value says whether the resolution fell back, not whether it worked. */
    /* KHR_VITA_MSAA=2|4 (measuring): this vitaGL has multisampling for all targets at once or none, from the start on */
    const int msaa = getenv("KHR_VITA_MSAA") ? atoi(getenv("KHR_VITA_MSAA")) : 0;
    vglInitWithCustomSizes(0x100000, 960, 544, KHR_VGL_RAM, KHR_VGL_CDRAM, KHR_VGL_PHYCONT, 0,
                           msaa == 4 ? SCE_GXM_MULTISAMPLE_4X : msaa == 2 ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE);
    /* One picture a refresh. Without the wait two pictures could be handed over in one refresh (the game's 59.83 Hz slide along the display's
     * 59.94), and the third was drawn into the buffer still being shown: torn and flickering, about every nine seconds for a while.
     * The wait is the display thread's; the drawing goes on in the third buffer. KHR_VITA_VSYNC=0: as it was. */
    vglWaitVblankStart(getenv("KHR_VITA_VSYNC") && !atoi(getenv("KHR_VITA_VSYNC")) ? GL_FALSE : GL_TRUE);
    vglSetDisplayCallback(on_display);
    if (!getenv("KHR_3D_STREAM") || atoi(getenv("KHR_3D_STREAM"))) {
        khr_gl3d_stream_alloc = stream_alloc;
        khr_gl3d_stream_use = stream_use;
        khr_gl3d_stream_free = stream_free;
    }
    khr_gl3d_mod_texture = mod_texture;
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
    khr_gl_making = notice;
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

/* The system's idle timers (the screen dimmed, then off, then the console asleep) held off while someone plays: until
 * AWAKE_MINUTES after the last button, stick or touch (a movie or a long scene is watched with hands off). After that
 * the system's own settings run: it dims and sleeps as anywhere else, and the first press starts this again. A
 * scripted run (KHR_INPUT) presses nothing the system sees and always stays awake. */
#define AWAKE_MINUTES 5
static volatile SceUInt64 last_input;

void khr_vita_stay_awake(void)
{
    static int scripted = -1;
    if (scripted < 0)
        scripted = getenv("KHR_INPUT") != NULL || getenv("KHR_HOST_INPUT") != NULL;
    if (scripted || sceKernelGetProcessTimeWide() - last_input < AWAKE_MINUTES * 60ull * 1000000ull)
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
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
    SceCtrlData pad;
    unsigned int keys = 0, i, buttons;
    memset(&khr_sticks, 0, sizeof khr_sticks);
    if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0)
        return 0;
    khr_sticks.lx = pad.lx - 128;
    khr_sticks.ly = pad.ly - 128;
    khr_sticks.rx = pad.rx - 128;
    khr_sticks.ry = pad.ry - 128;
    if (pad.buttons || stick_keys(pad.lx, pad.ly) || stick_keys(pad.rx, pad.ry))
        last_input = sceKernelGetProcessTimeWide();
    buttons = pad.buttons; /* Start and Select as they are: the display tells the menu's chord apart */
    if (khr_host_buttons_swapped()) { /* back to the button that is really pressed */
        buttons &= ~(unsigned int)(SCE_CTRL_CIRCLE | SCE_CTRL_CROSS);
        buttons |= (pad.buttons & SCE_CTRL_CIRCLE ? SCE_CTRL_CROSS : 0) | (pad.buttons & SCE_CTRL_CROSS ? SCE_CTRL_CIRCLE : 0);
    }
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
                khr_layout_set_bottom(!khr_layout_bottom());
            if (t.reportNum > 0 && !(t.report[0].x > 1500 && t.report[0].y < 300))
                back_corner = 0; /* slid out of the corner: not a tap */
            back_down = t.reportNum > 0;
        }
        {
            const int held = khr_touch.down;
            khr_touch.down = 0;
            if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) >= 0 && t.reportNum > 0) {
                last_input = sceKernelGetProcessTimeWide();
                khr_touch.down = khr_layout_touch(t.report[0].x / 2, t.report[0].y / 2, held, &khr_touch.x, &khr_touch.y);
            }
        }
    }
    keys |= stick_keys(pad.lx, pad.ly);
    {
        static unsigned int flick;
        keys |= khr_stick_flick(pad.rx - 128, pad.ry - 128, &flick);
    }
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
    if (khr_gl_present(pixels, w, h, 960, 544)) {
        vglSwapBuffers(GL_FALSE);
        notice_swapped();
    }
}

/* KHR_GRAB=<frame>:<count>[:<file>]: what the display shows after each of so many swaps from that frame on, every second dot of every second row, kept
 * in memory and then written (480 x 272, 32 bits a dot, one after the other; default ux0:data/khrevita/grab.raw). The frame dumps draw on the game's
 * thread, so they do not show what the threads do. */
static void grab(void)
{
    static uint32_t *kept;
    static int count = -1, have;
    static unsigned long from;
    static char name[128] = "ux0:data/khrevita/grab.raw";
    SceDisplayFrameBuf fb;
    int x, y;
    if (count < 0) {
        const char *env = getenv("KHR_GRAB");
        count = 0;
        if (env && sscanf(env, "%lu:%d:%127s", &from, &count, name) >= 2 && count > 0) {
            SceUID b = sceKernelAllocMemBlock("khr grab", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (480 * 272 * 4 * count + 0xfffff) & ~0xfffff, NULL);
            if (b < 0 || sceKernelGetMemBlockBase(b, (void **)&kept) < 0)
                count = 0;
        }
    }
    if (have >= count || khr_frame_number() < from)
        return;
    memset(&fb, 0, sizeof fb);
    fb.size = sizeof fb;
    if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 || !fb.base)
        return;
    for (y = 0; y < 272; y++)
        for (x = 0; x < 480; x++)
            kept[have * 480 * 272 + y * 480 + x] = ((const uint32_t *)fb.base)[2 * y * fb.pitch + 2 * x];
    if (++have == count) {
        FILE *f = fopen(name, "wb");
        if (f) {
            fwrite(kept, 480 * 272 * 4, (size_t)count, f);
            fclose(f);
        }
        fprintf(stderr, "khrevita: %d pictures grabbed into %s\n", count, name);
    }
}

/* A line typed for the settings menu (render/khr_menu.h) with the system's own keyboard dialog. The dialog draws itself into
 * the picture as vitaGL hands it over (vglSwapBuffers(GL_TRUE)), so everything of it is done by the thread that swaps, between
 * two pictures: the menu's thread asks, by line_state, and looks. */
static volatile int line_state;
static int line_open, line_address, line_most;
static char line[KHR_TEXT_MAX], line_title[32];
static SceWChar16 line_text[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1]; /* the dialog's */

void khr_host_text_start(const char *title, const char *text, int most, int address)
{
    snprintf(line_title, sizeof line_title, "%s", title);
    snprintf(line, sizeof line, "%s", text);
    line_most = most < KHR_TEXT_MAX ? most : KHR_TEXT_MAX - 1;
    line_address = address;
    __sync_synchronize();
    line_state = KHR_TEXT_TYPING;
}

int khr_host_text(char out[KHR_TEXT_MAX])
{
    const int state = line_state;
    __sync_synchronize();
    if (state != KHR_TEXT_TYPING) {
        memcpy(out, line, sizeof line);
        memset(line, 0, sizeof line);
        line_state = KHR_TEXT_NONE;
    } else
        out[0] = 0;
    return state;
}

static int line_begin(void)
{
    static SceCommonDialogConfigParam config;
    static SceImeDialogParam param; /* (it stays where it is: the system checks its address) */
    static SceWChar16 title[sizeof line_title], first[KHR_TEXT_MAX];
    static int configured;
    int i, r;
    if (!configured) {
        sceCommonDialogConfigParamInit(&config);
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, (int *)&config.language);
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, (int *)&config.enterButtonAssign);
        r = sceCommonDialogSetConfigParam(&config);
        if (r < 0)
            fprintf(stderr, "khrevita: keyboard: sceCommonDialogSetConfigParam 0x%08x\n", (unsigned)r);
        configured = 1;
    }
    memset(title, 0, sizeof title);
    memset(first, 0, sizeof first);
    memset(line_text, 0, sizeof line_text);
    for (i = 0; line_title[i]; i++)
        title[i] = (unsigned char)line_title[i];
    for (i = 0; line[i]; i++)
        first[i] = (unsigned char)line[i];
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0x0001ffff;
    param.languagesForced = SCE_TRUE;
    param.type = line_address ? SCE_IME_TYPE_URL : SCE_IME_TYPE_BASIC_LATIN;
    param.option = SCE_IME_OPTION_NO_AUTO_CAPITALIZATION | SCE_IME_OPTION_NO_ASSISTANCE;
    param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    param.title = title;
    param.maxTextLength = (SceUInt32)line_most;
    param.initialText = first;
    param.inputTextBuffer = line_text;
    r = sceImeDialogInit(&param);
    if (r < 0) {
        fprintf(stderr, "khrevita: keyboard: sceImeDialogInit 0x%08x\n", (unsigned)r);
        return 0;
    }
    return 1;
}

static void line_step(void)
{
    static SceImeDialogResult result;
    int state, i, n = 0;
    if (line_state != KHR_TEXT_TYPING)
        return;
    if (!line_open) {
        line_open = line_begin();
        if (!line_open) {
            __sync_synchronize();
            line_state = KHR_TEXT_FAILED;
        }
        return;
    }
    if (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING)
        return;
    memset(&result, 0, sizeof result);
    i = sceImeDialogGetResult(&result);
    sceImeDialogTerm();
    line_open = 0;
    state = i >= 0 && result.button == SCE_IME_DIALOG_BUTTON_ENTER ? KHR_TEXT_DONE : KHR_TEXT_CANCELLED;
    if (state == KHR_TEXT_DONE) {
        for (i = 0; line_text[i] && n < line_most; i++)
            if (line_text[i] >= 32 && line_text[i] < 127)
                line[n++] = (char)line_text[i];
        line[n] = 0;
    }
    __sync_synchronize();
    line_state = state;
}

int khr_host_present_gl(int upper_engine, const unsigned int *pixels)
{
    if (!khr_layout_present_gl(upper_engine, pixels, 960, 544))
        return 0;
    if (khr_power_probe()) {
        glFinish();
        khr_power_gpu_done();
    }
    khr_prof_begin(KHR_PROF_SWAP);
    {
        const unsigned long long t0 = khr_host_counter();
        vglSwapBuffers(line_open ? GL_TRUE : GL_FALSE);
        grab();
        khr_power_swap((unsigned int)((khr_host_counter() - t0) * 1000000ull / khr_host_counter_hz()));
    }
    khr_prof_end(KHR_PROF_SWAP);
    line_step();
    notice_swapped();
    return 1;
}
