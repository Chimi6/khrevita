/* Which parts of the HUD move to the edges (render/khr_hud.c). */
#include <stdio.h>
#include <string.h>

#include "../render/khr_hud.h"
#include "../render/khr_hudsize.h"

static int failed;
#define CHECK(x) ((x) ? (void)0 : (void)(failed = 1, printf("hud_test: line %d: %s\n", __LINE__, #x)))

static void put(uint8_t c[KHR_HUD_ROWS][KHR_HUD_COLS], int x0, int y0, int x1, int y1, int what)
{
    int x, y;
    for (y = y0 / 8; y <= y1 / 8; y++)
        for (x = x0 / 8; x <= x1 / 8; x++)
            c[y][x] |= (uint8_t)what;
}

/* --- Parts drawn larger (render/khr_hudsize.c) --- */

/* Widescreen on the Vita's screen, with the minimap where layouts/field.txt has it. */
static KhrHudRoom wide_room(void)
{
    KhrHudRoom r;
    float x = 752, y = 108, w = 200, h = 107;
    memset(&r, 0, sizeof r);
    r.cols = 41;
    r.edges = 1;
    r.w = 960;
    r.h = 544;
    r.has_map = r.has_box = 1;
    r.map_normal = (KhrRect){x, y, x + w, y + h};
    khr_hudsize_map(&x, &y, &w, &h, 1, 960, 544);
    r.map = (KhrRect){x, y, x + w, y + h};
    return r;
}

static KhrRect placed(const KhrHudMove *m)
{
    return (KhrRect){m->ax + m->x0 * m->dx, m->ay + m->y0 * m->dy, m->ax + m->x1 * m->dx, m->ay + m->y1 * m->dy};
}

static int overlap(KhrRect a, KhrRect b)
{
    return a.x0 < b.x1 - 0.5f && b.x0 < a.x1 - 0.5f && a.y0 < b.y1 - 0.5f && b.y0 < a.y1 - 0.5f;
}

/* No two parts over each other, none over the minimap or cut off, whole pixels a dot or half ones; and the pieces cover the
 * picture once: `pieces` area is all of it, none overlaps. */
static void check_sizes(const KhrHudPlan *p, const KhrHudRoom *room, int line)
{
    static KhrHudPiece piece[KHR_HUDSIZE_PIECES];
    const KhrHudSizes *s = &p->size;
    const float span = (float)(256 + 2 * room->cols);
    float area = 0;
    int i, k, n;
    for (i = 0; i < s->n; i++) {
        const KhrRect a = placed(&s->move[i]);
        if (s->move[i].ay != -8 && !room->scene && (a.x0 < -0.5f || a.y0 < -0.5f || a.x1 > room->w + 0.5f || a.y1 > room->h + 0.5f))
            failed = 1, printf("hud_test: line %d: part %d is cut off\n", line, i);
        if (room->has_map && room->edges && overlap(a, s->map_small ? room->map_normal : room->map) && s->move[i].ay != -8)
            failed = 1, printf("hud_test: line %d: part %d is under the minimap\n", line, i);
        for (k = 0; k < i; k++)
            if (overlap(a, placed(&s->move[k])))
                failed = 1, printf("hud_test: line %d: parts %d and %d overlap\n", line, i, k);
    }
    n = khr_hudsize_pieces(p, piece, KHR_HUDSIZE_PIECES);
    if (!n)
        failed = 1, printf("hud_test: line %d: no pieces\n", line);
    for (i = 0; i < n; i++) {
        area += (piece[i].to.x1 - piece[i].to.x0) * (piece[i].to.y1 - piece[i].to.y0);
        for (k = 0; k < i; k++)
            if (piece[i].to.x0 < piece[k].to.x1 && piece[k].to.x0 < piece[i].to.x1 && piece[i].to.y0 < piece[k].to.y1 && piece[k].to.y0 < piece[i].to.y1)
                failed = 1, printf("hud_test: line %d: pieces %d and %d overlap\n", line, i, k);
    }
    if (area < span * 192 - 1 || area > span * 192 + 1)
        failed = 1, printf("hud_test: line %d: the pieces cover %.1f dots of %.1f\n", line, area, span * 192);
}

static int tip_down(void *ctx, int x0, int y0, int x1, int y1, float *tx, float *ty)
{
    (void)ctx, (void)y0, (void)x1;
    *tx = (float)x0 + 40;
    *ty = (float)y1;
    return 1;
}

static void sizes(void)
{
    static uint8_t c[KHR_HUD_ROWS][KHR_HUD_COLS];
    static KhrHudPlan p;
    KhrHudRoom room;
    KhrHudPiece one[2];
    float m[4];
    int size, i;
#define PLAN() (memset(&p, 0, sizeof p), khr_hud_plan(c, &p), khr_hudsize_plan(c, &p, &room, tip_down, NULL))
#define SIZE_OF(zone_) (p.size.zone[zone_] ? p.size.move[p.size.zone[zone_] - 1].dy : 0.0f)
    memset(c, 0, sizeof c);
    put(c, 0, 112, 79, 191, KHR_HUD_SHOWS);
    put(c, 168, 136, 255, 191, KHR_HUD_SHOWS);
    khr_hudsize_hud = khr_hudsize_talk = 0;
    room = wide_room();
    PLAN();
    CHECK(p.size.n == 0 && room.map.x0 == room.map_normal.x0 && !khr_hudsize_polygon(&p, KHR_HUD_LEFT, 180, m));
    CHECK(khr_hudsize_pieces(&p, one, 2) <= 1);
    for (size = 1; size <= 2; size++) {
        khr_hudsize_hud = size;
        room = wide_room();
        memset(c, 0, sizeof c);
        put(c, 0, 112, 79, 191, KHR_HUD_SHOWS);    /* the commands */
        put(c, 168, 136, 255, 191, KHR_HUD_SHOWS); /* the health */
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size && SIZE_OF(5) == 3 + size && SIZE_OF(0) >= 3.5f);
        check_sizes(&p, &room, __LINE__);
        CHECK(khr_hudsize_polygon(&p, KHR_HUD_LEFT, 180, m) && m[1] == 0 && 192 * m[2] + m[3] > 191.9f && 192 * m[2] + m[3] < 192.1f);
        CHECK(khr_hudsize_polygon(&p, KHR_HUD_RIGHT, 180, m) && 256 * m[0] + m[1] > 255.9f && 256 * m[0] + m[1] < 256.1f);
        put(c, 0, 152, 87, 159, KHR_HUD_SHOWS); /* the chosen command stands out: the same size */
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size);
        put(c, 96, 144, 111, 151, KHR_HUD_SHOWS); /* a mark that blinks beside it goes along and changes no size */
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size && SIZE_OF(5) == 3 + size);
        for (i = 0; i < p.size.n; i++)
            if (p.size.move[i].x0 == 96 && p.size.move[i].x1 == 112 && p.size.move[i].dy == 3 + size)
                break;
        CHECK(i < p.size.n);
        memset(c[18] + 12, 0, 2);
        put(c, 188, 0, 255, 21, KHR_HUD_SHOWS); /* an enemy's name and health */
        PLAN();
        CHECK(SIZE_OF(2) >= 4);
        check_sizes(&p, &room, __LINE__);
        put(c, 0, 80, 87, 103, KHR_HUD_SHOWS), put(c, 0, 104, 23, 111, KHR_HUD_SHOWS); /* a banner over the commands */
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size && SIZE_OF(6) > 2.8f && SIZE_OF(6) <= 3 + size); /* the commands keep their size */
        CHECK(khr_hudsize_polygon(&p, KHR_HUD_LEFT, 90, m));
        check_sizes(&p, &room, __LINE__);
        put(c, 0, 40, 100, 71, KHR_HUD_SHOWS); /* and "Obtained" over that */
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size && SIZE_OF(7) > 2.8f);
        check_sizes(&p, &room, __LINE__);
        memset(c[10], 0, 4 * sizeof c[0]);
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size && SIZE_OF(7) >= (size == 1 ? 3.5f : 2.8f) && khr_hudsize_polygon(&p, KHR_HUD_LEFT, 56, m)); /* (an enemy is named) */
        check_sizes(&p, &room, __LINE__);
        memset(c[5], 0, 4 * sizeof c[0]);
        put(c, 0, 80, 87, 103, KHR_HUD_SHOWS), put(c, 0, 104, 23, 111, KHR_HUD_SHOWS);
        put(c, 8, 8, 111, 15, KHR_HUD_SHOWS); /* a challenge's gauge: the points under it go with it when it grows */
        PLAN();
        CHECK(SIZE_OF(1) == 3 + size);
        CHECK(khr_hud_polygon(&p, 5, 19, 12, 31, 1) == (SIZE_OF(0) > 0 ? KHR_HUD_LEFT : KHR_HUD_STAYS));
        CHECK(khr_hud_polygon(&p, 2, 21, 48, 42, 1) == (SIZE_OF(0) > 0 ? KHR_HUD_LEFT : KHR_HUD_STAYS)); /* points lost, at their largest */
        check_sizes(&p, &room, __LINE__);
        memset(c[10], 0, 4 * sizeof c[0]);
        PLAN();
        CHECK(SIZE_OF(0) >= 3.5f && khr_hud_polygon(&p, 5, 19, 12, 31, 1) == KHR_HUD_LEFT);
        check_sizes(&p, &room, __LINE__);
        memset(c, 0, sizeof c);
        put(c, 0, 112, 87, 191, KHR_HUD_SHOWS);
        put(c, 168, 136, 255, 191, KHR_HUD_SHOWS);
        put(c, 232, 72, 255, 135, KHR_HUD_SHOWS); /* two partners over the health: beside it */
        PLAN();
        CHECK(SIZE_OF(5) >= 4 && SIZE_OF(4) >= 3.5f);
        check_sizes(&p, &room, __LINE__);
        for (i = 40; i <= 72; i += 8) { /* a room's name, in the middle, short and long */
            memset(c, 0, sizeof c);
            put(c, 0, 112, 78, 191, KHR_HUD_SHOWS);
            put(c, 184, 136, 255, 191, KHR_HUD_SHOWS);
            put(c, 96, 160, 95 + i, 175, KHR_HUD_SHOWS | KHR_HUD_NAME);
            PLAN();
            CHECK(p.size.n >= 3);
            check_sizes(&p, &room, __LINE__);
        }
        memset(c, 0, sizeof c);
        put(c, 0, 0, 255, 39, KHR_HUD_TEXT); /* the line of information: larger, over the counters, which stay behind it */
        put(c, 0, 112, 78, 191, KHR_HUD_SHOWS);
        put(c, 184, 136, 255, 191, KHR_HUD_SHOWS);
        PLAN();
        CHECK(p.size.n == 3 && SIZE_OF(0) == 0 && p.size.move[0].dy == 3.5f);
        check_sizes(&p, &room, __LINE__);
    }
    /* a finish command's ring touches the plates at the left edge: they go to it all the same, each row's from under the ring */
    khr_hudsize_hud = 2;
    room = wide_room();
    memset(c, 0, sizeof c);
    put(c, 0, 80, 87, 103, KHR_HUD_SHOWS);   /* an ability's name */
    put(c, 0, 128, 79, 167, KHR_HUD_SHOWS);  /* "Combo limit" */
    put(c, 56, 24, 71, 143, KHR_HUD_TEXT);   /* the ring's left side, below and right */
    put(c, 64, 136, 183, 159, KHR_HUD_TEXT);
    put(c, 184, 24, 199, 143, KHR_HUD_TEXT);
    put(c, 208, 136, 255, 191, KHR_HUD_SHOWS); /* the health */
    PLAN();
    CHECK(p.on && p.part[11][2] == KHR_HUD_LEFT && p.part[18][2] == KHR_HUD_LEFT && p.part[11][24] == KHR_HUD_STAYS);
    CHECK(p.under[11] && p.left[11] == 88 && p.under[18] && p.left[18] == 80 && !p.under[14] && p.left[14] == 0 && p.right[18] == 208);
    CHECK(p.size.n == 0);
    put(c, 32, 80, 47, 103, KHR_HUD_TEXT); /* a message the plate would lie on at the edge: both stay */
    PLAN();
    CHECK(!p.under[11] && p.part[11][2] == KHR_HUD_STAYS && p.under[18]);
    memset(c, 0, sizeof c);
    put(c, 0, 24, 95, 79, KHR_HUD_SHOWS); /* a balloon at the left edge */
    put(c, 8, 32, 87, 63, KHR_HUD_TEXT);
    PLAN();
    CHECK(p.part[4][0] == KHR_HUD_STAYS && !p.under[4]);
    /* the box INFORMATION covers the counters' place on the DS: they stay under it, at every size */
    for (khr_hudsize_hud = 0; khr_hudsize_hud <= 2; khr_hudsize_hud++) {
        uint32_t clear;
        memset(c, 0, sizeof c);
        put(c, 0, 112, 87, 191, KHR_HUD_SHOWS);
        put(c, 168, 136, 255, 191, KHR_HUD_SHOWS);
        PLAN();
        clear = p.look;
        CHECK(p.on && !p.covered && khr_hud_polygon(&p, 6, 4, 23, 21, 1) == KHR_HUD_LEFT);
        put(c, 0, 0, 255, 39, KHR_HUD_SHOWS | KHR_HUD_TEXT);
        PLAN();
        CHECK(p.on && p.covered && khr_hud_polygon(&p, 6, 4, 23, 21, 1) == KHR_HUD_STAYS && p.look != clear);
        CHECK(khr_hud_polygon(&p, 10, 150, 60, 160, 0) == KHR_HUD_LEFT); /* the commands' backings go all the same */
    }
    khr_hudsize_hud = 2;
    /* bubbles: about the tail's end, inside the picture, clear of the commands */
    khr_hudsize_hud = 0;
    khr_hudsize_talk = 1;
    room = wide_room();
    memset(c, 0, sizeof c);
    put(c, 64, 80, 167, 135, KHR_HUD_SHOWS | KHR_HUD_TEXT);
    PLAN();
    CHECK(p.size.n == 1 && p.size.move[0].dy == 4);
    if (p.size.n == 1) {
        const KhrHudMove *b = &p.size.move[0];
        const float x = b->ax + (64 + 40 + 41) * b->dx - (64 + 40 + 41) * 960.0f / 338, y = b->ay + 136 * b->dy - 136 * 544.0f / 192;
        CHECK(x > -1 && x < 1 && y > -1 && y < 1);
    }
    check_sizes(&p, &room, __LINE__);
    memset(c, 0, sizeof c);
    put(c, 40, 8, 199, 79, KHR_HUD_SHOWS | KHR_HUD_TEXT); /* at the top: less, so that its tail need not go far down */
    put(c, 96, 112, 159, 167, KHR_HUD_SHOWS | KHR_HUD_TEXT);
    PLAN();
    CHECK(p.size.n == 2 && p.size.move[0].dy == 3.5f);
    check_sizes(&p, &room, __LINE__);
    room.scene = 1; /* a talk scene: inside the DS's own columns */
    room.edges = 0;
    room.has_map = room.has_box = 0;
    memset(c, 0, sizeof c);
    put(c, 0, 8, 95, 71, KHR_HUD_TEXT);
    memset(&p, 0, sizeof p);
    khr_hudsize_plan(c, &p, &room, tip_down, NULL);
    CHECK(p.size.n == 1 && p.size.move[0].ax + 41 * p.size.move[0].dx >= 41 * 960.0f / 338 - 0.5f);
    check_sizes(&p, &room, __LINE__);
    khr_hudsize_talk = 0;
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
    sizes();
    if (!failed)
        printf("hud_test: ok\n");
    return failed;
}
