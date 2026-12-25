/* Which parts of the HUD stand at the DS screen's left and right edges (khr_hud.h). */
#include "khr_hud.h"

#include "khr_hudsize.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int khr_hud_edges = 1;
int khr_hud_message;
static KhrHudPlan plans[8]; /* (3D made ahead on another thread may still read the one before) */
const KhrHudPlan *khr_hud_now = &plans[0];

int khr_hud_trace(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHR_TRACE_HUD") && atoi(getenv("KHR_TRACE_HUD"));
    return on;
}

void khr_hud_set(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], const KhrHudRoom *room, KhrHudTip tip, void *ctx)
{
    static int next = 1;
    KhrHudPlan *p = &plans[next];
    int i;
    if (!cells && !khr_hud_now->on && !khr_hud_now->size.n)
        return;
    memset(p, 0, sizeof *p);
    if (cells && (!room || room->edges))
        khr_hud_plan(cells, p);
    if (cells && room)
        khr_hudsize_plan(cells, p, room, tip, ctx);
    for (i = 0; i < 6; i++) /* the 3D's parts are built again when they change size */
        if (p->size.zone[i]) {
            const float *m = &p->size.move[p->size.zone[i] - 1].ax;
            int k;
            for (k = 0; k < 4; k++)
                p->look = (p->look ^ (uint32_t)(int32_t)(m[k] * 16.0f) ^ (uint32_t)i << 28) * 16777619u;
            p->look |= 1;
        }
    if (!memcmp(p, khr_hud_now, sizeof *p))
        return;
    khr_hud_now = p;
    if (khr_hud_trace() && room)
        for (i = 0; i < p->size.n; i++) {
            const KhrHudMove *m = &p->size.move[i];
            fprintf(stderr, "khrevita: HUD part %d of %d: dots %g %g to %g %g at %g pixels, from %g %g%s\n", i + 1, p->size.n, (double)m->x0, (double)m->y0,
                    (double)m->x1, (double)m->y1, (double)m->dy, (double)(m->ax + m->x0 * m->dx), (double)(m->ay + m->y0 * m->dy),
                    p->size.map_small ? ", minimap normal" : "");
        }
    next = (next + 1) % 8;
}

/* The cells that touch each other (corners too) are one part. One that begins at the left edge and does not reach far
 * over the middle moves left, one that ends at the right edge right; one with a message in it, or in the middle, stays. */
void khr_hud_plan(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], KhrHudPlan *plan)
{
    static const int8_t near[8][2] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 0}, {1, 1}};
    uint16_t queue[KHR_HUD_ROWS * KHR_HUD_COLS];
    int r, c, i, k;
    plan->look = 0;
    memset(plan->part, KHR_HUD_NONE, sizeof plan->part);
    for (r = 0; r < KHR_HUD_ROWS; r++) {
        plan->left[r] = 0;
        plan->right[r] = 256;
    }
    plan->on = 1;
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++) {
            int n = 0, first = c, last = c, text = 0, to;
            if (!cells[r][c] || plan->part[r][c])
                continue;
            plan->part[r][c] = KHR_HUD_STAYS;
            queue[n++] = (uint16_t)(r * KHR_HUD_COLS + c);
            for (i = 0; i < n; i++) {
                const int y = queue[i] / KHR_HUD_COLS, x = queue[i] % KHR_HUD_COLS;
                first = x < first ? x : first;
                last = x > last ? x : last;
                text |= cells[y][x] & KHR_HUD_TEXT;
                for (k = 0; k < 8; k++) {
                    const int y2 = y + near[k][0], x2 = x + near[k][1];
                    if (y2 < 0 || y2 >= KHR_HUD_ROWS || x2 < 0 || x2 >= KHR_HUD_COLS || !cells[y2][x2] || plan->part[y2][x2])
                        continue;
                    plan->part[y2][x2] = KHR_HUD_STAYS;
                    queue[n++] = (uint16_t)(y2 * KHR_HUD_COLS + x2);
                }
            }
            to = text ? KHR_HUD_STAYS : first <= 2 && last < 20 ? KHR_HUD_LEFT : last >= 29 && first >= 12 ? KHR_HUD_RIGHT : KHR_HUD_STAYS;
            if (to == KHR_HUD_STAYS)
                continue;
            for (i = 0; i < n; i++) {
                const int y = queue[i] / KHR_HUD_COLS, x = queue[i] % KHR_HUD_COLS;
                plan->part[y][x] = (uint8_t)to;
                if (to == KHR_HUD_LEFT && plan->left[y] < 8 * (x + 1))
                    plan->left[y] = (uint16_t)(8 * (x + 1));
                if (to == KHR_HUD_RIGHT && plan->right[y] > 8 * x)
                    plan->right[y] = (uint16_t)(8 * x);
            }
        }
    /* a row is cut at one place each side: with something else beyond the cut, all stays */
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++)
            if ((8 * c < plan->left[r] && plan->part[r][c] && plan->part[r][c] != KHR_HUD_LEFT) ||
                (8 * c >= plan->right[r] && plan->part[r][c] && plan->part[r][c] != KHR_HUD_RIGHT)) {
                plan->on = 0;
                return;
            }
    /* (cells with nothing in them as khr_hud_polygon has them: a name that comes or goes at an edge changes nothing) */
    plan->look = 2166136261u;
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++)
            plan->look = (plan->look ^ (plan->part[r][c] ? plan->part[r][c] : c <= 10 ? KHR_HUD_LEFT : c >= 21 ? KHR_HUD_RIGHT : KHR_HUD_STAYS)) * 16777619u;
    plan->look |= 1;
}

/* Plates and bars (no texture) go with the 2D that lies on them. The counters at the top left (points, Inklings) are
 * textured and have no 2D; other textured ones (marks over people and things) belong to a place in the 3D and stay. */
int khr_hud_polygon(const KhrHudPlan *plan, float x0, float y0, float x1, float y1, int textured)
{
    if (!plan->on)
        return KHR_HUD_STAYS;
    if (textured)
        return x1 <= 124 && y1 <= 30 ? KHR_HUD_LEFT : KHR_HUD_STAYS;
    {
        const int r = (int)((y0 + y1) / 16), c = (int)((x0 + x1) / 16);
        const int p = r >= 0 && r < KHR_HUD_ROWS && c >= 0 && c < KHR_HUD_COLS ? plan->part[r][c] : 0;
        return p ? p : x1 <= 84 && x0 >= 0 ? KHR_HUD_LEFT : x0 >= 172 && x1 <= 256 ? KHR_HUD_RIGHT : KHR_HUD_STAYS;
    }
}
