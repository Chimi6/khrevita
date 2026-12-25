/* The window and input on SDL2: both DS screens stacked (top above bottom) in
 * a 256x384 picture, scaled 2x to start with (the window can be resized; the
 * picture keeps its aspect), presented with vsync, so at the host's refresh.
 * The window has a GL ES 2 context when SDL gives one: the 3D renderer draws
 * with it and the picture is presented with it (render/khr_gl_present.c).
 * Otherwise SDL's software renderer presents and the 3D gets an offscreen
 * context (host/linux/gl_offscreen.c), or is drawn in software. Keyboard and game controllers map to DS buttons:
 *
 *   keyboard: arrows = D-pad, X = A, Z = B, S = X, A = Y, Q = L, W = R,
 *             Enter = Start, Right Shift or Backspace = Select, Escape quits,
 *             F1 = the next one-screen layout (render/khr_layout.h), F2 = the settings menu,
 *             I, K, J, L = the right stick up, down, left, right (the shortcuts, render/khr_shortcuts.h)
 *   controller (SDL's Xbox layout): right face (B) = DS A, bottom (A) = DS B,
 *             top (Y) = DS X, left (X) = DS Y, shoulders = L/R, Start, Back =
 *             Select, D-pad or left stick = D-pad,
 *             right stick = the shortcuts, or the camera
 *
 * (DS A on the right face button and DS B on the bottom one, as khdays-port
 * maps them; this file's code is our own.) */
#include <GLES2/gl2.h>
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_runtime.h"
#include "../../render/khr_menu.h"
#include "../../render/khr_render3d.h"
#include "../../render/khr_layout.h"
#include "../../render/khr_shortcuts.h"

static SDL_Window *window;
static SDL_GLContext gl;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static SDL_GameController *pads[4];

static void open_pad(int index)
{
    int i;
    if (!SDL_IsGameController(index))
        return;
    for (i = 0; i < 4; i++) /* already open (the start-up scan, then its added event) */
        if (pads[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[i])) ==
                           SDL_JoystickGetDeviceInstanceID(index))
            return;
    for (i = 0; i < 4; i++) {
        if (!pads[i]) {
            pads[i] = SDL_GameControllerOpen(index);
            if (pads[i])
                fprintf(stderr, "khrevita: controller %s\n", SDL_GameControllerName(pads[i]));
            return;
        }
    }
}

int khr_host_video_init(void)
{
    int i;
    if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "khrevita: SDL video: %s\n", SDL_GetError());
        return -1;
    }
    for (i = 0; i < SDL_NumJoysticks(); i++)
        open_pad(i);
    if (!getenv("KHR_NO_GL")) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        window = SDL_CreateWindow("khReVita", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 960, 544,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL);
        if (window && (gl = SDL_GL_CreateContext(window)) != NULL) {
            SDL_GL_MakeCurrent(window, gl);
            SDL_GL_SetSwapInterval(1);
            fprintf(stderr, "khrevita: window with GL ES context\n");
            return 0;
        }
        fprintf(stderr, "khrevita: no GL ES window (%s): SDL's software renderer presents\n", SDL_GetError());
        if (window)
            SDL_DestroyWindow(window);
    }
    /* SDL's own renderer, in software, so that it shares no GL state with the 3D's context */
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
    window = SDL_CreateWindow("khReVita", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 512, 768,
                              SDL_WINDOW_RESIZABLE);
    if (!window) {
        fprintf(stderr, "khrevita: window: %s\n", SDL_GetError());
        return -1;
    }
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer)
        renderer = SDL_CreateRenderer(window, -1, 0);
    if (!renderer) {
        fprintf(stderr, "khrevita: renderer: %s\n", SDL_GetError());
        return -1;
    }
    SDL_RenderSetLogicalSize(renderer, 256, 384);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 256, 384);
    if (!texture) {
        fprintf(stderr, "khrevita: texture: %s\n", SDL_GetError());
        return -1;
    }
    return 0;
}

/* A line typed for the settings menu (render/khr_menu.h), which shows it as it grows. Headless there is nobody to type:
 * KHR_HOST_TEXT is the answer, or none. */
static char line[KHR_TEXT_MAX];
static int line_state, line_most;

void khr_host_text_start(const char *title, const char *text, int most, int address)
{
    (void)title;
    (void)address;
    line_most = most < KHR_TEXT_MAX ? most : KHR_TEXT_MAX - 1;
    if (khr_headless()) {
        const char *answer = getenv("KHR_HOST_TEXT");
        snprintf(line, sizeof line, "%.*s", line_most, answer ? answer : "");
        line_state = answer ? KHR_TEXT_DONE : KHR_TEXT_CANCELLED;
        return;
    }
    snprintf(line, sizeof line, "%.*s", line_most, text);
    line_state = KHR_TEXT_TYPING;
    SDL_StartTextInput();
}

int khr_host_text(char out[KHR_TEXT_MAX])
{
    const int state = line_state;
    memcpy(out, line, sizeof line);
    if (state != KHR_TEXT_TYPING) {
        line_state = KHR_TEXT_NONE;
        memset(line, 0, sizeof line);
    }
    return state;
}

static void line_add(const char *s)
{
    size_t n = strlen(line);
    for (; *s && (int)n < line_most; s++)
        if (*s >= 32 && *s < 127)
            line[n++] = *s;
    line[n] = 0;
}

/* 1: the event was the line's */
static int line_event(const SDL_Event *ev)
{
    if (line_state != KHR_TEXT_TYPING)
        return 0;
    if (ev->type == SDL_TEXTINPUT) {
        line_add(ev->text.text);
        return 1;
    }
    if (ev->type != SDL_KEYDOWN)
        return 0;
    switch (ev->key.keysym.scancode) {
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
        if (!ev->key.repeat) /* (held since it opened the line: not the end of it) */
            line_state = KHR_TEXT_DONE;
        break;
    case SDL_SCANCODE_ESCAPE: line_state = KHR_TEXT_CANCELLED; break;
    case SDL_SCANCODE_BACKSPACE:
        if (*line)
            line[strlen(line) - 1] = 0;
        break;
    case SDL_SCANCODE_V:
        if (ev->key.keysym.mod & KMOD_CTRL) {
            char *s = SDL_GetClipboardText();
            if (s)
                line_add(s);
            SDL_free(s);
        }
        break;
    default: break;
    }
    if (line_state != KHR_TEXT_TYPING)
        SDL_StopTextInput();
    return 1;
}

static unsigned int keyboard_keys(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    unsigned int keys = 0;
    if (k[SDL_SCANCODE_X]) keys |= KHR_KEY_A;
    if (k[SDL_SCANCODE_Z]) keys |= KHR_KEY_B;
    if (k[SDL_SCANCODE_S]) keys |= KHR_KEY_X;
    if (k[SDL_SCANCODE_A]) keys |= KHR_KEY_Y;
    if (k[SDL_SCANCODE_Q]) keys |= KHR_KEY_L;
    if (k[SDL_SCANCODE_W]) keys |= KHR_KEY_R;
    if (k[SDL_SCANCODE_RETURN]) keys |= KHR_KEY_START;
    if (k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_BACKSPACE]) keys |= KHR_KEY_SELECT;
    if (k[SDL_SCANCODE_UP]) keys |= KHR_KEY_UP;
    if (k[SDL_SCANCODE_DOWN]) keys |= KHR_KEY_DOWN;
    if (k[SDL_SCANCODE_LEFT]) keys |= KHR_KEY_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) keys |= KHR_KEY_RIGHT;
    if (k[SDL_SCANCODE_I]) keys |= KHR_KEY_RS_UP;
    if (k[SDL_SCANCODE_K]) keys |= KHR_KEY_RS_DOWN;
    if (k[SDL_SCANCODE_J]) keys |= KHR_KEY_RS_LEFT;
    if (k[SDL_SCANCODE_L]) keys |= KHR_KEY_RS_RIGHT;
    return keys;
}

static unsigned int pad_keys(SDL_GameController *c, unsigned int *flick)
{
    static const struct {
        SDL_GameControllerButton button;
        unsigned int key;
    } map[] = {
        {SDL_CONTROLLER_BUTTON_B, KHR_KEY_A},
        {SDL_CONTROLLER_BUTTON_A, KHR_KEY_B},
        {SDL_CONTROLLER_BUTTON_Y, KHR_KEY_X},
        {SDL_CONTROLLER_BUTTON_X, KHR_KEY_Y},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, KHR_KEY_L},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, KHR_KEY_R},
        {SDL_CONTROLLER_BUTTON_START, KHR_KEY_START},
        {SDL_CONTROLLER_BUTTON_BACK, KHR_KEY_SELECT},
        {SDL_CONTROLLER_BUTTON_DPAD_UP, KHR_KEY_UP},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, KHR_KEY_DOWN},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, KHR_KEY_LEFT},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, KHR_KEY_RIGHT},
    };
    const int dead = 16000;
    unsigned int keys = 0;
    size_t i;
    int x, y;
    for (i = 0; i < sizeof map / sizeof map[0]; i++)
        if (SDL_GameControllerGetButton(c, map[i].button))
            keys |= map[i].key;
    x = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
    y = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);
    if (x < -dead) keys |= KHR_KEY_LEFT;
    if (x > dead) keys |= KHR_KEY_RIGHT;
    if (y < -dead) keys |= KHR_KEY_UP;
    if (y > dead) keys |= KHR_KEY_DOWN;
    if (abs(x) > dead / 2 || abs(y) > dead / 2) {
        khr_sticks.lx = x / 256;
        khr_sticks.ly = y / 256;
    }
    x = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX) / 256;
    y = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY) / 256;
    if (x * x + y * y > khr_sticks.rx * khr_sticks.rx + khr_sticks.ry * khr_sticks.ry) { /* (of several the one that is out furthest) */
        khr_sticks.rx = x;
        khr_sticks.ry = y;
    }
    keys |= khr_stick_flick(x, y, flick);
    return keys;
}

unsigned int khr_host_poll(void)
{
    static unsigned int flick[4];
    SDL_Event ev;
    unsigned int keys;
    int i;
    while (SDL_PollEvent(&ev)) {
        if (line_event(&ev))
            continue;
        if (ev.type == SDL_QUIT || (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE)) {
            fprintf(stderr, "khrevita: window closed\n");
            exit(0);
        }
        if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_F1)
            khr_layout_cycle(1); /* F1: the next layout (after the last: by the rules again) */
        if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_F2)
            khr_menu_request = 1; /* F2: the settings menu (Start and Select together on the Vita) */
        if ((ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEMOTION || ev.type == SDL_MOUSEBUTTONUP) && gl) {
            /* the mouse as the touch pen, through the active layout (the window shows the 960x544 picture
             * as large as fits, centred) */
            int ww, wh, mx, my;
            const int held = khr_touch.down;
            const Uint32 b = SDL_GetMouseState(&mx, &my);
            SDL_GetWindowSize(window, &ww, &wh);
            khr_touch.down = 0;
            if ((b & SDL_BUTTON_LMASK) && ww > 0 && wh > 0) {
                const float s = (float)ww / 960 < (float)wh / 544 ? (float)ww / 960 : (float)wh / 544;
                const int px = (int)((mx - (ww - 960 * s) / 2) / s), py = (int)((my - (wh - 544 * s) / 2) / s);
                khr_touch.down = khr_layout_touch(px, py, held, &khr_touch.x, &khr_touch.y);
            }
        }
        if (ev.type == SDL_CONTROLLERDEVICEADDED)
            open_pad(ev.cdevice.which);
        if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
            for (i = 0; i < 4; i++) {
                if (pads[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[i])) == ev.cdevice.which) {
                    SDL_GameControllerClose(pads[i]);
                    pads[i] = NULL;
                }
            }
        }
    }
    memset(&khr_sticks, 0, sizeof khr_sticks);
    keys = keyboard_keys();
    for (i = 0; i < 4; i++)
        if (pads[i])
            keys |= pad_keys(pads[i], &flick[i]);
    /* the D-pad cannot hold both opposites */
    if ((keys & (KHR_KEY_LEFT | KHR_KEY_RIGHT)) == (KHR_KEY_LEFT | KHR_KEY_RIGHT))
        keys &= ~(KHR_KEY_LEFT | KHR_KEY_RIGHT);
    if ((keys & (KHR_KEY_UP | KHR_KEY_DOWN)) == (KHR_KEY_UP | KHR_KEY_DOWN))
        keys &= ~(KHR_KEY_UP | KHR_KEY_DOWN);
    return keys;
}

/* The window's context handed to a render thread (KHR_TEST_THREADS: khr_host_render_thread): from the thread that has it, then
 * by the one that takes it. */
static SDL_threadID gl_thread; /* 0: whoever asks */

int khr_video_gl_give(void)
{
    return gl && SDL_GL_MakeCurrent(window, NULL) == 0;
}

void khr_video_gl_take(void)
{
    gl_thread = SDL_ThreadID();
    SDL_GL_MakeCurrent(window, gl);
}

int khr_host_gl_current(void)
{
    if (gl_thread && SDL_ThreadID() != gl_thread)
        return 1; /* (as on the Vita: there is one, and the thread that draws uses it) */
    if (gl)
        return SDL_GL_MakeCurrent(window, gl) == 0;
    return khr_gl_offscreen_current();
}

void khr_host_present(const unsigned int *pixels, int w, int h)
{
    if (gl) {
        int dw, dh;
        SDL_GL_MakeCurrent(window, gl);
        SDL_GL_GetDrawableSize(window, &dw, &dh);
        if (khr_gl_present(pixels, w, h, dw, dh))
            SDL_GL_SwapWindow(window);
        return;
    }
    SDL_UpdateTexture(texture, NULL, pixels, w * 4);
    (void)h;
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

/* KHR_GRAB=<frame>:<count>:<file> (tests, as on the Vita): what so many swaps from that frame on show, with the threads and the clock as they
 * run (the frame dumps draw on the game's thread): RGBA, bottom row first, one after the other. */
static void grab(int w, int h)
{
    static int count = -1;
    static unsigned long from;
    static char name[256];
    static FILE *f;
    unsigned char *p;
    if (count < 0) {
        const char *env = getenv("KHR_GRAB");
        count = 0;
        if (env && sscanf(env, "%lu:%d:%255s", &from, &count, name) == 3 && count > 0 && !(f = fopen(name, "wb")))
            count = 0;
    }
    if (count == 0 || khr_frame_number() < from || !(p = malloc((size_t)w * (size_t)h * 4)))
        return;
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, p);
    fwrite(p, 4, (size_t)w * (size_t)h, f);
    free(p);
    if (--count == 0) {
        fclose(f);
        fprintf(stderr, "khrevita: pictures of %dx%d grabbed into %s\n", w, h, name);
    }
}

int khr_host_present_gl(int upper_engine, const unsigned int *pixels)
{
    int dw, dh;
    if (!gl)
        return 0;
    SDL_GL_MakeCurrent(window, gl);
    SDL_GL_GetDrawableSize(window, &dw, &dh);
    if (!khr_layout_present_gl(upper_engine, pixels, dw, dh))
        return 0;
    grab(dw, dh);
    SDL_GL_SwapWindow(window);
    return 1;
}
