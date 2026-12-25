/* No mods: what render/khr_gl3d.c asks of them, for tests that draw without port/mods. */
#include "../mods/khr_mods.h"

int khr_mods_tex;
int khr_mods_tex_changed(void) { return 0; }

KhrTexId khr_mods_tex_id(const KhrVramPages *vram, uint32_t param, uint32_t pltt)
{
    (void)vram;
    (void)param;
    (void)pltt;
    return (KhrTexId){0, 0};
}

int khr_mods_tex_find(KhrTexId id)
{
    (void)id;
    return -1;
}

int khr_mods_tex_how;
volatile unsigned int khr_mods_tex_frame;
int khr_mods_tex_level_bytes(int form, int w, int h)
{
    (void)form;
    return w * h * 4;
}

const KhrModPicture *khr_mods_tex_get(int n, int width, int height, int alpha, int *state)
{
    (void)n, (void)width, (void)height, (void)alpha;
    *state = -1;
    return 0;
}

unsigned int khr_mods_tex_in_hand(void)
{
    return 0;
}

int khr_mods_tex_crowded(void)
{
    return 0;
}

void khr_mods_tex_forget(int n)
{
    (void)n;
}

void khr_mods_tex_done(int n)
{
    (void)n;
}

void khr_mods_tex_seen(KhrTexId id, const uint8_t *rgba, int width, int height)
{
    (void)id, (void)rgba, (void)width, (void)height;
}

int khr_headless(void)
{
    return 1;
}

const char *khr_setting(const char *key, const char *otherwise)
{
    (void)key;
    return otherwise;
}
