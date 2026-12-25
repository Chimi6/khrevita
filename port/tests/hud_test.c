/* Which parts of the HUD move to the edges (render/khr_hud.c). */
#include <stdio.h>
#include <string.h>

#include "../render/khr_hud.h"

static int failed;
#define CHECK(x) ((x) ? (void)0 : (void)(failed = 1, printf("hud_test: line %d: %s\n", __LINE__, #x)))

static void put(uint8_t c[KHR_HUD_ROWS][KHR_HUD_COLS], int x0, int y0, int x1, int y1, int what)
{
    int x, y;
    for (y = y0 / 8; y <= y1 / 8; y++)
        for (x = x0 / 8; x <= x1 / 8; x++)
            c[y][x] |= (uint8_t)what;
}

int main(void)
{
    uint8_t c[KHR_HUD_ROWS][KHR_HUD_COLS];
    KhrHudPlan p;
    uint32_t look;
    memset(c, 0, sizeof c);
    put(c, 1, 116, 78, 191, KHR_HUD_SHOWS);    /* the commands */
    put(c, 173, 140, 254, 191, KHR_HUD_SHOWS); /* the health */
    put(c, 8, 9, 136, 15, KHR_HUD_SHOWS);      /* a room's bug level */
    put(c, 104, 160, 150, 170, KHR_HUD_SHOWS); /* a name in the middle */
    khr_hud_plan(c, &p);
    CHECK(p.on && p.part[20][3] == KHR_HUD_LEFT && p.part[20][30] == KHR_HUD_RIGHT);
    CHECK(p.part[1][16] == KHR_HUD_LEFT && p.part[20][15] == KHR_HUD_STAYS);
    CHECK(p.left[20] == 80 && p.right[20] == 168 && p.left[1] == 144 && p.right[1] == 256 && p.left[10] == 0);
    CHECK(khr_hud_polygon(&p, 2, 130, 69, 143, 0) == KHR_HUD_LEFT);
    CHECK(khr_hud_polygon(&p, 60, 10, 130, 14, 0) == KHR_HUD_LEFT);   /* the bug level's bar */
    CHECK(khr_hud_polygon(&p, 55, 11, 71, 27, 1) == KHR_HUD_LEFT);    /* a counter */
    CHECK(khr_hud_polygon(&p, 88, 12, 120, 20, 1) == KHR_HUD_LEFT);   /* "SP" after a long number */
    CHECK(khr_hud_polygon(&p, 236, 108, 253, 125, 1) == KHR_HUD_STAYS); /* a mark over somebody */
    CHECK(khr_hud_polygon(&p, 0, 0, 256, 192, 0) == KHR_HUD_STAYS);   /* a flash */
    put(c, 80, 160, 100, 170, KHR_HUD_TEXT); /* a message touching the commands: they stay with it */
    khr_hud_plan(c, &p);
    CHECK(p.part[20][3] == KHR_HUD_STAYS && p.part[20][30] == KHR_HUD_RIGHT && p.left[20] == 0);
    memset(c, 0, sizeof c);
    put(c, 0, 112, 78, 191, KHR_HUD_SHOWS);    /* the commands, and beside them the mark of one that went up a level */
    khr_hud_plan(c, &p);
    look = p.look;
    put(c, 89, 138, 100, 157, KHR_HUD_SHOWS);
    put(c, 120, 168, 143, 175, KHR_HUD_SHOWS); /* a short name in the middle */
    put(c, 225, 104, 250, 135, KHR_HUD_SHOWS); /* a partner, and what he thinks */
    put(c, 184, 128, 199, 143, KHR_HUD_SHOWS);
    khr_hud_plan(c, &p);
    CHECK(p.on && p.left[18] == 104 && p.left[16] == 80 && p.right[16] == 184 && p.right[14] == 224);
    CHECK(p.part[21][16] == KHR_HUD_STAYS && p.left[21] == 80);
    memset(&c[13], 0, 11 * KHR_HUD_COLS);
    put(c, 0, 112, 78, 191, KHR_HUD_SHOWS);
    put(c, 89, 138, 100, 157, KHR_HUD_SHOWS);
    khr_hud_plan(c, &p);
    CHECK(p.look == look); /* (the 3D is not built again as the mark blinks) */
    memset(c, 0, sizeof c);
    put(c, 0, 112, 78, 191, KHR_HUD_SHOWS);
    put(c, 88, 152, 167, 175, KHR_HUD_SHOWS | KHR_HUD_NAME); /* a room's name as long as to the health's gauge */
    put(c, 168, 168, 255, 191, KHR_HUD_SHOWS);
    khr_hud_plan(c, &p);
    CHECK(p.on && p.part[21][3] == KHR_HUD_LEFT && p.part[21][20] == KHR_HUD_STAYS && p.right[21] == 168 && p.left[21] == 80);
    memset(c, 0, sizeof c);
    put(c, 176, 160, 255, 191, KHR_HUD_SHOWS); /* the same writing on a plate at the edge goes with the plate */
    put(c, 184, 168, 207, 175, KHR_HUD_NAME);
    khr_hud_plan(c, &p);
    CHECK(p.on && p.part[21][24] == KHR_HUD_RIGHT && p.right[21] == 176);
    memset(c, 0, sizeof c);
    put(c, 168, 40, 255, 71, KHR_HUD_SHOWS); /* a notice; a partner's face as high up is none */
    put(c, 225, 88, 255, 103, KHR_HUD_SHOWS);
    khr_hud_find_notice(c);
    CHECK(khr_hud_notice[4] == 0 && khr_hud_notice[5] == 0xffe00000u && khr_hud_notice[8] == 0xffe00000u && khr_hud_notice[11] == 0);
    khr_hud_find_notice(NULL);
    CHECK(khr_hud_notice[5] == 0);
    memset(c, 0, sizeof c);
    put(c, 16, 40, 30, 47, KHR_HUD_SHOWS); /* a part with something else beyond it on its row: nothing moves */
    c[5][0] = KHR_HUD_TEXT;
    khr_hud_plan(c, &p);
    CHECK(!p.on && khr_hud_polygon(&p, 2, 130, 69, 143, 0) == KHR_HUD_STAYS);
    if (!failed)
        printf("hud_test: ok\n");
    return failed;
}
