/* Which parts of the HUD stand at the DS screen's left and right edges (khr_hud.h). */
#include "khr_hud.h"

#include "khr_hudsize.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int khr_hud_edges = 1;
int khr_hud_message;
static KhrHudPlan plans[8]; /* (3D made ahead on another thread may still read the one before) */
const KhrHudPlan *volatile khr_hud_now = &plans[0];

int khr_hud_trace(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHR_TRACE_HUD") ? atoi(getenv("KHR_TRACE_HUD")) : 0;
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
    for (i = 0; i < KHR_HUD_ZONES; i++) /* the 3D's parts are built again when they change size */
        if (p->size.zone[i]) {
            const float *m = &p->size.move[p->size.zone[i] - 1].ax;
            int k;
            for (k = 0; k < 4; k++)
                p->look = (p->look ^ (uint32_t)(int32_t)(m[k] * 16.0f) ^ (uint32_t)i << 28) * 16777619u;
            p->look |= 1;
        }
    if (!memcmp(p, khr_hud_now, sizeof *p))
        return;
    if (khr_hud_trace() > 1 && cells) { /* a line a row: '.' nothing, '|' stays, '<' and '>' go with an edge, '#' a message */
        int r, c;
        for (r = 0; r < KHR_HUD_ROWS; r++) {
            char line[KHR_HUD_COLS + 1] = {0};
            for (c = 0; c < KHR_HUD_COLS; c++)
                line[c] = cells[r][c] & KHR_HUD_TEXT ? '#' : ".|<>"[p->part[r][c]];
            fprintf(stderr, "HUD %2d %s%s\n", r, line, r || p->on ? "" : " (all in the middle)");
        }
    }
    __sync_synchronize(); /* (its contents before the pointer, for the threads that make 3D ahead: ARM may show them the other way round) */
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

/* Between the enemy's name and the commands' and health's rows only plates that slid in reach so far from an edge. */
volatile uint32_t khr_hud_notice[KHR_HUD_ROWS];
void khr_hud_find_notice(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS])
{
    enum { FIRST = 3, LAST = 13, LEAST = 8 };
    int r, c;
    for (r = 0; r < KHR_HUD_ROWS; r++) {
        uint32_t left = 0, right = 0;
        if (cells && r >= FIRST && r <= LAST) {
            for (c = 0; c < KHR_HUD_COLS && (cells[r][c] & (KHR_HUD_SHOWS | KHR_HUD_TEXT)) == KHR_HUD_SHOWS; c++)
                left |= 1u << c;
            left = c < LEAST ? 0 : left;
            for (c = 0; c < KHR_HUD_COLS && (cells[r][KHR_HUD_COLS - 1 - c] & (KHR_HUD_SHOWS | KHR_HUD_TEXT)) == KHR_HUD_SHOWS; c++)
                right |= 0x80000000u >> c;
            right = c < LEAST ? 0 : right;
        }
        khr_hud_notice[r] = left | right;
    }
}

/* The cells that touch each other (corners too) are one part. One that begins at the left edge and does not reach far
 * over the middle moves left, one that ends at the right edge right; one with a message in it, or in the middle, stays.
 * A room's name (the bottom rows' middle) may be long enough to touch the health: then they are two parts.
 * A small one just beside a part that moves goes with it: the mark of a command that went up a level, what a partner thinks. */
#define SMALL 5       /* cells across and down */
#define SMALL_ONES 32
#define BESIDE 3      /* cells between it and the part */
#define BESIDE_FROM 13 /* the first row of the commands and of the health */

/* A finish command's ring is a message to the plan, and touches the plates at the left edge ("Combo limit", an ability's
 * name). They go to the edge all the same, from under it: the plates are the HUD's own BG. A balloon's body, which is on that
 * BG too, has its text on it; the ring lies mostly on nothing. Where the plate would reach the ring in its new place, all
 * stays. */
#define RING 24      /* cells of a message with nothing under them, at least */
#define SIDE (5 * 8) /* dots a part moves, at least */
static void from_under(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], KhrHudPlan *plan)
{
    uint8_t seen[KHR_HUD_ROWS][KHR_HUD_COLS];
    uint16_t queue[KHR_HUD_ROWS * KHR_HUD_COLS];
    int r, c, i, first_row;
    memset(seen, 0, sizeof seen);
    for (first_row = 0; first_row < KHR_HUD_ROWS; first_row++) {
        int n = 0, plate, last = 0, bottom = first_row, fits = 1;
        if (seen[first_row][0] || !(cells[first_row][0] & KHR_HUD_SHOWS) || plan->part[first_row][0] != KHR_HUD_STAYS)
            continue;
        seen[first_row][0] = 1;
        queue[n++] = (uint16_t)(first_row * KHR_HUD_COLS);
        for (plate = -1, i = 0; i < n || plate < 0; i++) { /* the plate, then the message's cells beyond it */
            int y, x, y2, x2;
            if (i == n) {
                plate = n;
                i = 0;
            }
            y = queue[i] / KHR_HUD_COLS;
            x = queue[i] % KHR_HUD_COLS;
            if (plate < 0) {
                last = x > last ? x : last;
                bottom = y > bottom ? y : bottom;
            }
            for (y2 = y - 1; y2 <= y + 1; y2++)
                for (x2 = x - 1; x2 <= x + 1; x2++)
                    if (y2 >= 0 && y2 < KHR_HUD_ROWS && x2 >= 0 && x2 < KHR_HUD_COLS && !seen[y2][x2] &&
                        (cells[y2][x2] & (plate < 0 ? KHR_HUD_SHOWS : KHR_HUD_TEXT)) && plan->part[y2][x2] == KHR_HUD_STAYS) {
                        seen[y2][x2] = plate < 0 ? 1 : 2;
                        queue[n++] = (uint16_t)(y2 * KHR_HUD_COLS + x2);
                    }
        }
        for (i = plate; i < n; i++)
            seen[queue[i] / KHR_HUD_COLS][queue[i] % KHR_HUD_COLS] = 0; /* (the next plate may touch the same ring) */
        if (n - plate < RING || last >= 12)
            continue;
        for (r = first_row; r <= bottom; r++) {
            int end = 0;
            for (c = 0; c < KHR_HUD_COLS; c++)
                end = seen[r][c] == 1 && c <= last ? c + 1 : end;
            for (c = 0; c < KHR_HUD_COLS; c++)
                fits &= !((cells[r][c] & KHR_HUD_TEXT) && 8 * c + SIDE < 8 * end);
        }
        if (!fits)
            continue;
        for (i = 0; i < plate; i++) {
            r = queue[i] / KHR_HUD_COLS;
            c = queue[i] % KHR_HUD_COLS;
            plan->part[r][c] = KHR_HUD_LEFT;
            plan->under[r] = 1;
            if (plan->left[r] < 8 * (c + 1))
                plan->left[r] = (uint16_t)(8 * (c + 1));
        }
    }
}

void khr_hud_plan(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], KhrHudPlan *plan)
{
    static const int8_t near[8][2] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 0}, {1, 1}};
    uint16_t queue[KHR_HUD_ROWS * KHR_HUD_COLS];
    int16_t small[SMALL_ONES][4]; /* its rows and columns, first and last */
    int r, c, i, k, nsmall = 0;
    plan->look = 0;
    memset(plan->part, KHR_HUD_NONE, sizeof plan->part);
    memset(plan->under, 0, sizeof plan->under);
    plan->covered = 0;
    for (r = 0; r < KHR_HUD_ROWS; r++) {
        plan->left[r] = 0;
        plan->right[r] = 256;
    }
    plan->on = 1;
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++) {
            int n = 0, first = c, last = c, bottom = r, text = 0, name = 0, to;
            if (!cells[r][c] || plan->part[r][c])
                continue;
            plan->part[r][c] = KHR_HUD_STAYS;
            queue[n++] = (uint16_t)(r * KHR_HUD_COLS + c);
            for (i = 0; i < n; i++) {
                const int y = queue[i] / KHR_HUD_COLS, x = queue[i] % KHR_HUD_COLS;
                first = x < first ? x : first;
                last = x > last ? x : last;
                bottom = y > bottom ? y : bottom;
                text |= cells[y][x] & KHR_HUD_TEXT;
                name |= cells[y][x] & KHR_HUD_NAME;
                for (k = 0; k < 8; k++) {
                    const int y2 = y + near[k][0], x2 = x + near[k][1];
                    if (y2 < 0 || y2 >= KHR_HUD_ROWS || x2 < 0 || x2 >= KHR_HUD_COLS || !cells[y2][x2] || plan->part[y2][x2])
                        continue;
                    if ((cells[y][x] & KHR_HUD_APART) && ((cells[y][x] ^ cells[y2][x2]) & KHR_HUD_NAME))
                        continue;
                    plan->part[y2][x2] = KHR_HUD_STAYS;
                    queue[n++] = (uint16_t)(y2 * KHR_HUD_COLS + x2);
                }
            }
            plan->covered |= text && r <= 1 && last - first >= 27; /* (the box INFORMATION) */
            to = text ? KHR_HUD_STAYS : first <= 2 && last < 20 ? KHR_HUD_LEFT : last >= 29 && first >= 12 ? KHR_HUD_RIGHT : KHR_HUD_STAYS;
            if (to == KHR_HUD_STAYS && r >= BESIDE_FROM && !text && name && (first <= 2 || last >= 29) && !(cells[r][c] & KHR_HUD_APART)) {
                for (i = 0; i < n; i++) { /* once more, the name apart from the rest */
                    cells[queue[i] / KHR_HUD_COLS][queue[i] % KHR_HUD_COLS] |= KHR_HUD_APART;
                    plan->part[queue[i] / KHR_HUD_COLS][queue[i] % KHR_HUD_COLS] = KHR_HUD_NONE;
                }
                c--;
                continue;
            }
            if (to == KHR_HUD_STAYS) {
                if (!text && !name && last - first < SMALL && bottom - r < SMALL && nsmall < SMALL_ONES) {
                    small[nsmall][0] = (int16_t)r;
                    small[nsmall][1] = (int16_t)bottom;
                    small[nsmall][2] = (int16_t)first;
                    small[nsmall++][3] = (int16_t)last;
                }
                continue;
            }
            for (i = 0; i < n; i++) {
                const int y = queue[i] / KHR_HUD_COLS, x = queue[i] % KHR_HUD_COLS;
                plan->part[y][x] = (uint8_t)to;
                if (to == KHR_HUD_LEFT && plan->left[y] < 8 * (x + 1))
                    plan->left[y] = (uint16_t)(8 * (x + 1));
                if (to == KHR_HUD_RIGHT && plan->right[y] > 8 * x)
                    plan->right[y] = (uint16_t)(8 * x);
            }
        }
    from_under(cells, plan);
    for (i = 0; i < nsmall; i++) {
        const int first = small[i][2], last = small[i][3];
        int left = 0, right = 256, to_left, clear = 1;
        if (small[i][0] < BESIDE_FROM)
            continue;
        for (r = small[i][0]; r <= small[i][1]; r++) {
            left = plan->left[r] > left ? plan->left[r] : left;
            right = plan->right[r] < right ? plan->right[r] : right;
        }
        to_left = left && 8 * first - left <= 8 * BESIDE;
        if (!to_left && !(right < 256 && right - 8 * (last + 1) <= 8 * BESIDE))
            continue;
        for (r = small[i][0]; r <= small[i][1]; r++) /* (something that stays may lie between, or further out on one of its rows) */
            for (c = to_left ? 0 : last + 1; c < (to_left ? first : KHR_HUD_COLS); c++)
                clear &= plan->part[r][c] == KHR_HUD_NONE || plan->part[r][c] == (to_left ? KHR_HUD_LEFT : KHR_HUD_RIGHT);
        if (!clear)
            continue;
        for (r = small[i][0]; r <= small[i][1]; r++) {
            for (c = first; c <= last; c++)
                plan->part[r][c] = KHR_HUD_NONE; /* (the 3D has nothing there to go with it, and need not be built again as it blinks) */
            if (to_left)
                plan->left[r] = (uint16_t)(8 * (last + 1));
            else
                plan->right[r] = (uint16_t)(8 * first);
        }
    }
    /* a row is cut at one place each side: with something else beyond the cut, all stays */
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++)
            if ((8 * c < plan->left[r] && plan->part[r][c] && plan->part[r][c] != KHR_HUD_LEFT && !plan->under[r]) ||
                (8 * c >= plan->right[r] && plan->part[r][c] && plan->part[r][c] != KHR_HUD_RIGHT)) {
                plan->on = 0;
                return;
            }
    /* (cells with nothing in them as khr_hud_polygon has them: a name that comes or goes at an edge changes nothing) */
    plan->look = 2166136261u;
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++)
            plan->look = (plan->look ^ (plan->part[r][c] ? plan->part[r][c] : c <= 10 ? KHR_HUD_LEFT : c >= 21 ? KHR_HUD_RIGHT : KHR_HUD_STAYS)) * 16777619u;
    plan->look = ((plan->look ^ (uint32_t)plan->covered) * 16777619u) | 1;
}

/* Plates and bars (no texture) go with the 2D that lies on them. The counters at the top left (points, Inklings) are
 * textured and have no 2D; other textured ones (marks over people and things) belong to a place in the 3D and stay. */
int khr_hud_polygon(const KhrHudPlan *plan, float x0, float y0, float x1, float y1, int textured)
{
    if (!plan->on)
        return KHR_HUD_STAYS;
    if (textured && plan->covered)
        return KHR_HUD_STAYS; /* (at the edge the box would cover half of the counters) */
    if (textured)
        return x1 <= 124 && (y1 <= 30 || (plan->size.zone[0] && y0 >= 16 && y1 <= KHR_HUD_COUNTERS + 6)) ? KHR_HUD_LEFT : KHR_HUD_STAYS;
    {
        const int r = (int)((y0 + y1) / 16), c = (int)((x0 + x1) / 16);
        const int p = r >= 0 && r < KHR_HUD_ROWS && c >= 0 && c < KHR_HUD_COLS ? plan->part[r][c] : 0;
        return p ? p : x1 <= 84 && x0 >= 0 ? KHR_HUD_LEFT : x0 >= 172 && x1 <= 256 ? KHR_HUD_RIGHT : KHR_HUD_STAYS;
    }
}
