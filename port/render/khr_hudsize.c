/* Where the HUD's parts and the speech bubbles stand when they are drawn larger (khr_hudsize.h). */
#include "khr_hudsize.h"

#include <string.h>

int khr_hudsize_hud, khr_hudsize_talk;

/* The heights (rows of 8 dots) that tell the parts at an edge apart: at the left the counters and gauges above the commands; at the
 * right an enemy's name and health, a notice, the partners, and the health. */
enum { LEFT_TOP, LEFT_BOTTOM, RIGHT_TOP, NOTICE, PARTNERS, RIGHT_BOTTOM, BANNER, FOUND, ZONES };
/* What slides in from the left over the commands has places of its own: what was found ("Obtained"), under the counters, and
 * a counter command's name. */
#define FOUND_TOP 5
#define FOUND_END 9
#define BANNER_TOP 10
#define BANNER_END 14
static int zone_of(const KhrHudPlan *plan, int to, int row)
{
    if (to != KHR_HUD_LEFT)
        return row < 4 ? RIGHT_TOP : row < 9 ? NOTICE : row < 17 ? PARTNERS : RIGHT_BOTTOM;
    if (row >= FOUND_TOP && row < FOUND_END && !(plan->left[FOUND_TOP - 1] && plan->left[FOUND_TOP]))
        return FOUND;
    if (row >= BANNER_TOP && row < BANNER_END && !(plan->left[BANNER_END - 1] > 32 && plan->left[BANNER_END])) /* (not a taller part) */
        return BANNER;
    return row < 9 ? LEFT_TOP : LEFT_BOTTOM;
}

/* The parts change as the game plays (a chosen command stands out, a gauge fills): they count for at least this much, dots from
 * their corner, so that the size does not follow. */
static const uint8_t zone_least[ZONES][2] = {{124, KHR_HUD_COUNTERS}, {88, 80}, {0, 0}, {0, 0}, {0, 0}, {82, 56}, {88, 32}, {104, 32}};

/* Pixels a dot takes. Whole ones, so that every dot is as large as the next; 3.5 where only that fits. (Normal: 2.83.) */
#define STEPS 3
static const float steps[STEPS] = {3.5f, 4.0f, 5.0f};
#define INFORMATION 3.5f
#define NORMAL 0.0f

#define PARTS 40
typedef struct {
    KhrRect home, now; /* pixels: at the normal size, and as placed */
} Placed;
typedef struct {
    const KhrHudRoom *room;
    float ux, uy; /* a dot at the normal size */
    float left, right; /* the picture's part that is shown, across */
    Placed placed[PARTS];
    int n;
} Work;

static int over(const KhrRect *a, const KhrRect *b)
{
    return a->x0 < b->x1 - 0.5f && b->x0 < a->x1 - 0.5f && a->y0 < b->y1 - 0.5f && b->y0 < a->y1 - 0.5f;
}

static KhrRect at(const KhrHudMove *m, const KhrRect *r)
{
    const KhrRect p = {m->ax + r->x0 * m->dx, m->ay + r->y0 * m->dy, m->ax + r->x1 * m->dx, m->ay + r->y1 * m->dy};
    return p;
}

/* Whether a part may stand there: inside the picture and over nothing it was not over at the normal size. */
static int fits(const Work *w, const KhrRect *home, const KhrRect *now)
{
    int i;
    if (now->x0 < w->left - 0.5f || now->y0 < -0.5f || now->x1 > w->right + 0.5f || now->y1 > w->room->h + 0.5f)
        return 0;
    for (i = 0; i < w->n; i++)
        if (over(now, &w->placed[i].now) && !over(home, &w->placed[i].home))
            return 0;
    return 1;
}

static void put(Work *w, const KhrRect *home, const KhrRect *now)
{
    if (w->n < PARTS) {
        w->placed[w->n].home = *home;
        w->placed[w->n++].now = *now;
    }
}

static KhrRect home_of(const Work *w, const KhrRect *dots)
{
    const KhrRect p = {dots->x0 * w->ux, dots->y0 * w->uy, dots->x1 * w->ux, dots->y1 * w->uy};
    return p;
}

static float whole(float v)
{
    return (float)(int)(v < 0 ? v - 0.5f : v + 0.5f);
}

/* Pixels across for a dot `dy` high: as much wider as at the normal size (the stretched view), in half steps. */
static float across(const Work *w, float dy)
{
    return whole(2.0f * dy * w->ux / w->uy) / 2.0f;
}

static void add(KhrHudSizes *s, const KhrRect *dots, const KhrHudMove *m, int zone)
{
    if (s->n == KHR_HUD_MOVES)
        return;
    s->move[s->n] = *m;
    s->move[s->n].x0 = dots->x0;
    s->move[s->n].y0 = dots->y0;
    s->move[s->n].x1 = dots->x1;
    s->move[s->n].y1 = dots->y1;
    s->n++;
    if (zone >= 0)
        s->zone[zone] = s->n;
}

typedef struct {
    int first, last, top, bottom, text;
} Part; /* cells */

/* Which edge a cell goes with. A small mark beside a part goes with it though the plan's `part` leaves it out (khr_hud_plan): `mark`. */
static int goes(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], const KhrHudPlan *plan, int r, int c, int *mark)
{
    const int part = plan->on ? plan->part[r][c] : KHR_HUD_NONE;
    *mark = 0;
    if (!plan->on || !cells[r][c] || part != KHR_HUD_NONE)
        return part;
    *mark = 1;
    return 8 * c < plan->left[r] ? KHR_HUD_LEFT : 8 * c >= plan->right[r] ? KHR_HUD_RIGHT : KHR_HUD_STAYS;
}

/* The parts in the middle: cells that touch, corners too. */
static int middle_parts(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], const KhrHudPlan *plan, Part *out, int most)
{
    uint8_t seen[KHR_HUD_ROWS][KHR_HUD_COLS];
    uint16_t queue[KHR_HUD_ROWS * KHR_HUD_COLS];
    int r, c, i, mark, n = 0;
    memset(seen, 0, sizeof seen);
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++) {
            Part p = {c, c, r, r, 0};
            int k = 0;
            if (!cells[r][c] || seen[r][c] || (plan->on && goes(cells, plan, r, c, &mark) != KHR_HUD_STAYS))
                continue;
            seen[r][c] = 1;
            queue[k++] = (uint16_t)(r * KHR_HUD_COLS + c);
            for (i = 0; i < k; i++) {
                const int y = queue[i] / KHR_HUD_COLS, x = queue[i] % KHR_HUD_COLS;
                int y2, x2;
                p.first = x < p.first ? x : p.first;
                p.last = x > p.last ? x : p.last;
                p.bottom = y > p.bottom ? y : p.bottom;
                p.text |= cells[y][x] & KHR_HUD_TEXT;
                for (y2 = y - 1; y2 <= y + 1; y2++)
                    for (x2 = x - 1; x2 <= x + 1; x2++) {
                        if (y2 < 0 || y2 >= KHR_HUD_ROWS || x2 < 0 || x2 >= KHR_HUD_COLS || !cells[y2][x2] || seen[y2][x2] ||
                            (plan->on && goes(cells, plan, y2, x2, &mark) != KHR_HUD_STAYS))
                            continue;
                        seen[y2][x2] = 1;
                        queue[k++] = (uint16_t)(y2 * KHR_HUD_COLS + x2);
                    }
            }
            if (n < most)
                out[n++] = p;
        }
    return n;
}

/* A bubble, larger about the end of its tail, or about its middle; pushed back into the picture. */
static void bubble(Work *w, KhrHudSizes *s, const Part *p, KhrHudTip tip, void *ctx)
{
    const float cols = (float)w->room->cols;
    const KhrRect box = {8.0f * (float)p->first + cols, 8.0f * (float)p->top, 8.0f * (float)(p->last + 1) + cols, 8.0f * (float)(p->bottom + 1)};
    const KhrRect home = home_of(w, &box);
    float tx = (box.x0 + box.x1) / 2 - cols, ty = (box.y0 + box.y1) / 2;
    const float edge = 6; /* pixels kept free at the picture's edges, or what there is */
    const float left = home.x0 - w->left < edge ? w->left : w->left + edge, right = w->right - home.x1 < edge ? w->right : w->right - edge;
    const float top = home.y0 < edge ? 0 : edge, bottom = w->room->h - home.y1 < edge ? w->room->h : w->room->h - edge;
    int k;
    if (tip && !tip(ctx, 8 * p->first, 8 * p->top, 8 * (p->last + 1), 8 * (p->bottom + 1), &tx, &ty) && box.y0 >= 16 * 8)
        ty = box.y1; /* a line at the bottom stands on its place */
    for (k = 1; k >= 0 && khr_hudsize_talk; k--) {
        KhrHudMove m;
        KhrRect now, all;
        float down;
        m.dy = steps[k];
        m.dx = across(w, m.dy);
        m.ax = whole((tx + cols) * (w->ux - m.dx));
        m.ay = whole(ty * (w->uy - m.dy));
        now = at(&m, &box);
        down = top - now.y0;
        if (now.x0 < left)
            m.ax += (float)(int)(left - now.x0 + 0.99f);
        else if (now.x1 > right)
            m.ax -= (float)(int)(now.x1 - right + 0.99f);
        if (now.y0 < top)
            m.ay += (float)(int)(down + 0.99f);
        else if (now.y1 > bottom)
            m.ay -= (float)(int)(now.y1 - bottom + 0.99f);
        now = at(&m, &box);
        if (w->room->has_box && home.x1 <= w->room->map_normal.x0 && over(&now, &w->room->map_normal) && now.x1 - w->room->map_normal.x0 < 48) {
            m.ax -= (float)(int)(now.x1 - w->room->map_normal.x0 + 0.99f); /* a little aside for the minimap */
            now = at(&m, &box);
        }
        if ((k > 0 && down > 32) || !fits(w, &home, &now)) /* (its tail would leave the mouth it comes from) */
            continue;
        if (w->room->has_box && over(&now, &w->room->map_normal) && !over(&home, &w->room->map_normal))
            continue;
        s->map_small |= w->room->has_box && over(&now, &w->room->map);
        /* the mark to go on hangs over the corner: a sprite, of which the cells know nothing */
        all = box;
        if (w->room->scene) {
            all.x0 -= 8;
            all.x1 += 16;
            all.y1 += 16;
        }
        add(s, &all, &m, -1);
        put(w, &home, &now);
        return;
    }
    s->map_small |= w->room->has_box && over(&home, &w->room->map);
    put(w, &home, &home);
}

/* What slides in over the commands: over them still (`floor_`: where they, or what stands on them, begin) if that leaves the
 * counters their normal size; else a banner beside the commands and a find at the top, beside the counters. As large as there
 * is room for; the commands keep their size. */
static int slid_in(Work *w, KhrHudSizes *s, int zone, const KhrRect *home, const KhrRect *dots, const KhrRect *commands, float *floor_,
                   const KhrRect *counters, int named, int most)
{
    const int has_counters = counters->x1 > counters->x0;
    int k;
    for (k = 2 * most + 3; k >= 0; k--) { /* (the last two: normal size) */
        const int over_them = k & 1;
        KhrHudMove m;
        KhrRect now;
        m.dy = k >= 2 ? steps[k / 2 - 1] : w->uy;
        m.dx = k >= 2 ? across(w, m.dy) : w->ux;
        m.ax = over_them ? 0 : whole(zone == BANNER ? commands->x1 : has_counters ? counters->x1 * w->ux + 1 : 0);
        m.ay = whole(over_them ? *floor_ - dots->y1 * m.dy : (zone == BANNER ? commands->y0 : 8) - dots->y0 * m.dy);
        now = at(&m, dots);
        if (zone == FOUND && !over_them && k >= 2 && named)
            continue; /* (an enemy's name comes from the other side) */
        if ((over_them && has_counters && now.y0 < counters->y1 * w->uy) || !fits(w, home, &now))
            continue;
        add(s, dots, &m, zone);
        put(w, home, &now);
        if (over_them)
            *floor_ = now.y0;
        return 1;
    }
    return 0;
}

/* All that is there, no part above step `most` (-1: the HUD as it is). 0: something cannot stand anywhere. */
static int arrange(Work *w, KhrHudPlan *plan, const Part *parts, int nparts, const KhrRect *zones, const KhrRect *marks, KhrHudTip tip, void *ctx, int most)
{
    static const int8_t order[ZONES] = {LEFT_BOTTOM, RIGHT_BOTTOM, BANNER, FOUND, RIGHT_TOP, NOTICE, PARTNERS, LEFT_TOP};
    KhrHudSizes *s = &plan->size;
    const KhrHudRoom *room = w->room;
    const float cols = (float)room->cols, span = 256.0f + 2.0f * cols;
    float gap0 = 0, gap1 = room->w, health = room->w, floor_ = room->h, on_top; /* between the commands and the health; its left edge; above it */
    KhrRect name = {0, 0, 0, 0}, commands;
    int i, k, hud0, hud1, information = 0;
    s->n = 0;
    memset(s->zone, 0, sizeof s->zone);
    memset(s->move, 0, sizeof s->move);
    s->map_small = 0;
    w->n = 0;
    for (i = 0; i < nparts; i++) {
        const Part *p = &parts[i];
        const KhrRect box = {8.0f * (float)p->first + cols, 8.0f * (float)p->top, 8.0f * (float)(p->last + 1) + cols, 8.0f * (float)(p->bottom + 1)};
        const KhrRect home = home_of(w, &box);
        if (p->top <= 1 && p->last - p->first >= 27 && p->bottom < 9 && !room->scene) { /* the line of information across the top */
            information |= p->text != 0;
            if (room->edges && khr_hudsize_hud && most >= 0 && 256 * across(w, INFORMATION) <= room->w) {
                KhrHudMove m;
                const KhrRect all = {cols, 0, cols + 256, box.y1};
                KhrRect now;
                m.dy = INFORMATION;
                m.dx = across(w, m.dy);
                m.ax = whole(span / 2 * (w->ux - m.dx));
                m.ay = -8; /* (its frame begins 6 dots down) */
                add(s, &all, &m, -1);
                now = at(&m, &box);
                put(w, &home, &now);
            } else {
                put(w, &home, &home);
            }
        } else if (!p->text && p->top >= 17 && room->edges && plan->on) { /* a room's name, in one or two lines */
            if (name.x1 == 0)
                name = box;
            name.x0 = box.x0 < name.x0 ? box.x0 : name.x0;
            name.x1 = box.x1 > name.x1 ? box.x1 : name.x1;
            name.y0 = box.y0 < name.y0 ? box.y0 : name.y0;
            name.y1 = box.y1 > name.y1 ? box.y1 : name.y1;
        } else if (!p->text && p->last - p->first < 5 && p->bottom - p->top < 5) {
            /* a mark over somebody: it may be covered */
        } else if (!p->text) {
            put(w, &home, &home);
        }
    }
    hud0 = w->n;
    for (i = 0; i < ZONES; i++) /* (the bubbles make room for the HUD's normal size) */
        if (zones[i].x1 > zones[i].x0) {
            const KhrRect home = home_of(w, &zones[i]);
            put(w, &home, &home);
        }
    hud1 = w->n;
    for (i = 0; i < nparts; i++) {
        const Part *p = &parts[i];
        if (p->text && !(p->top <= 1 && p->last - p->first >= 27 && p->bottom < 9 && !room->scene))
            bubble(w, s, p, tip, ctx);
    }
    if (!room->edges || !plan->on || most < 0)
        return 1;
    memmove(&w->placed[hud0], &w->placed[hud1], (size_t)(w->n - hud1) * sizeof w->placed[0]); /* the HUD's own places are given anew */
    w->n -= hud1 - hud0;
    if (room->has_map)
        put(w, &room->map_normal, &room->map);
    commands.x0 = commands.x1 = 0;
    on_top = commands.y0 = commands.y1 = room->h - 80 * steps[most];
    for (i = 0; i < ZONES; i++) {
        const int z = order[i];
        const KhrRect *dots = &zones[z];
        KhrRect home, now;
        if (dots->x1 <= dots->x0)
            continue;
        now = home = home_of(w, dots);
        if (z == BANNER || z == FOUND) {
            if (!slid_in(w, s, z, &home, dots, &commands, &on_top, &zones[LEFT_TOP], zones[RIGHT_TOP].x1 > 0, most))
                return 0;
            continue;
        }
        for (k = z == LEFT_TOP && information ? -1 : most; k >= 0; k--) {
            KhrHudMove m;
            m.dy = steps[z == PARTNERS && k > 1 ? 1 : k];
            m.dx = across(w, m.dy);
            m.ax = z == LEFT_TOP || z == LEFT_BOTTOM ? 0 : room->w - span * m.dx;
            m.ay = z == LEFT_BOTTOM || z == RIGHT_BOTTOM ? room->h - 192 * m.dy : 0;
            if (z == NOTICE)
                m.ay = whole(dots->y0 * w->uy) - dots->y0 * m.dy; /* from its own height */
            if (z == PARTNERS) { /* beside the health, which grows into their place */
                m.ax = health - span * m.dx;
                m.ay = room->h - 136 * m.dy;
            }
            now = at(&m, dots);
            if (fits(w, &home, &now)) {
                add(s, dots, &m, z);
                break;
            }
        }
        if (k < 0) {
            now = home;
            if (!fits(w, &home, &now))
                return 0;
        }
        put(w, &home, &now);
        if (z == LEFT_BOTTOM) {
            commands = now;
            on_top = now.y0;
            gap0 = now.x1;
        }
        if (z == RIGHT_BOTTOM) {
            gap1 = health = now.x0;
            floor_ = now.y0;
        }
        if (z == PARTNERS && now.y1 > room->h - 8 * w->uy)
            gap1 = now.x0;
    }
    if (name.x1 > 0) { /* between the commands and the health, or over the health; under the minimap */
        const KhrRect home = home_of(w, &name);
        for (k = 2 * most + 3; k >= 0; k--) {
            const float dy = k >= 2 ? steps[k / 2 - 1] : w->uy, dx = k >= 2 ? across(w, dy) : w->ux;
            const float wide = (name.x1 - name.x0) * dx, high = (name.y1 - name.y0) * dy;
            const float x0 = gap0 + 8, x1 = k & 1 ? gap1 - 8 : (room->has_map && room->map.y1 + high + 4 > floor_ ? room->map.x0 : room->w) - 8;
            const float y1 = k & 1 ? room->h - (192 - name.y1) * dy : floor_ - 4;
            float x = whole((home.x0 + home.x1 - wide) / 2);
            KhrHudMove m;
            KhrRect now;
            if (wide > x1 - x0)
                continue;
            x = x < x0 ? (float)(int)(x0 + 0.99f) : x + wide > x1 ? (float)(int)(x1 - wide) : x;
            m.dx = dx;
            m.dy = dy;
            m.ax = x - name.x0 * dx;
            m.ay = whole(y1 - high) - name.y0 * dy;
            now = at(&m, &name);
            if (!fits(w, &home, &now))
                continue;
            add(s, &name, &m, -1);
            break;
        }
        if (k < 0)
            return 0;
    }
    for (i = 0; i < ZONES; i++) /* the marks go along, behind all else: they come and go, and no size follows them */
        if (s->zone[i] && marks[i].x1 > marks[i].x0) {
            const KhrHudMove m = s->move[s->zone[i] - 1];
            add(s, &marks[i], &m, -1);
        }
    return 1;
}

void khr_hudsize_plan(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], KhrHudPlan *plan, const KhrHudRoom *room, KhrHudTip tip, void *ctx)
{
    KhrHudSizes *s = &plan->size;
    KhrRect zones[ZONES], marks[ZONES];
    int counters_only = 0; /* nothing of the 2D's at the top left */
    Part parts[24];
    Work w;
    int r, c, z, nparts, most;
    memset(s, 0, sizeof *s);
    if ((!khr_hudsize_hud || !room->edges || !plan->on) && !khr_hudsize_talk)
        return;
    if (room->w <= 0 || room->h <= 0)
        return;
    for (r = 0; r < KHR_HUD_ROWS; r++)
        if (plan->on && plan->under[r])
            return; /* a finish command's ring, which takes the whole height: all at its normal size */
    memset(&w, 0, sizeof w);
    w.room = room;
    w.ux = room->w / (float)(256 + 2 * room->cols);
    w.uy = room->h / 192.0f;
    w.left = room->scene ? (float)room->cols * w.ux : 0;
    w.right = room->w - w.left;
    s->w = room->w;
    s->h = room->h;
    s->cols = room->cols;
    s->scene = room->scene;
    memset(zones, 0, sizeof zones);
    memset(marks, 0, sizeof marks);
    s->blank_x = -1;
    for (r = 0; r < KHR_HUD_ROWS; r++)
        for (c = 0; c < KHR_HUD_COLS; c++) {
            int mark;
            const int part = goes(cells, plan, r, c, &mark);
            const float x = 8.0f * (float)c + (part == KHR_HUD_RIGHT ? 2.0f * (float)room->cols : 0);
            KhrRect *q;
            if (!cells[r][c] && !part && s->blank_x < 0 && r > 5) {
                s->blank_x = 8 * c + 4;
                s->blank_y = 8 * r + 4;
            }
            if (part != KHR_HUD_LEFT && part != KHR_HUD_RIGHT)
                continue;
            q = &(mark ? marks : zones)[zone_of(plan, part, r)];
            if (q->x1 == 0) {
                q->x0 = x;
                q->y0 = 8.0f * (float)r;
            }
            q->x0 = x < q->x0 ? x : q->x0;
            q->x1 = x + 8 > q->x1 ? x + 8 : q->x1;
            q->y1 = 8.0f * (float)(r + 1);
        }
    if (s->blank_x < 0)
        return;
    if (plan->on && (zones[LEFT_BOTTOM].x1 > 0 || zones[RIGHT_BOTTOM].x1 > 0) && zones[LEFT_TOP].x1 == 0)
        zones[LEFT_TOP].x1 = 1, counters_only = 1; /* the counters have no 2D: they may be there */
    s->blank_x += room->cols;
    for (z = 0; z < ZONES; z++) {
        KhrRect *q = &zones[z];
        const float wide = zone_least[z][0], high = zone_least[z][1], span = (float)(256 + 2 * room->cols);
        if (q->x1 <= q->x0)
            continue;
        if (z == LEFT_TOP || z == LEFT_BOTTOM || z == BANNER || z == FOUND) {
            q->x0 = 0;
            q->x1 = q->x1 < wide ? wide : q->x1;
        } else {
            q->x1 = span;
            q->x0 = q->x0 > span - wide ? span - wide : q->x0;
        }
        if (z == LEFT_TOP || z == RIGHT_TOP) {
            q->y0 = 0;
            q->y1 = q->y1 < high ? high : q->y1;
        } else if (z == BANNER) {
            q->y0 = 8 * BANNER_TOP;
            q->y1 = 8 * BANNER_END;
        } else if (z == FOUND) {
            q->y0 = 8 * FOUND_TOP;
            q->y1 = 8 * FOUND_END;
        } else if (z == LEFT_BOTTOM || z == RIGHT_BOTTOM) {
            q->y1 = 192;
            q->y0 = q->y0 > 192 - high ? 192 - high : q->y0;
        }
    }
    nparts = middle_parts(cells, plan, parts, (int)(sizeof parts / sizeof parts[0]));
    /* what cannot stand beside the larger ones makes them all a step smaller */
    for (most = khr_hudsize_hud > 0 ? khr_hudsize_hud : -1; most >= -1; most--)
        if (arrange(&w, plan, parts, nparts, zones, marks, tip, ctx, most))
            break;
    if (counters_only && s->zone[LEFT_TOP]) /* (something else may lie there, as a finish command's ring: it stays) */
        s->move[s->zone[LEFT_TOP] - 1].x1 = s->move[s->zone[LEFT_TOP] - 1].x0;
}

static int cut(float *at_, int n, float v, float last)
{
    int i, k;
    if (v <= 0 || v >= last)
        return n;
    for (i = 0; i < n && at_[i] < v; i++)
        ;
    if (i < n && at_[i] - v < 0.001f)
        return n;
    if (i > 0 && v - at_[i - 1] < 0.001f)
        return n;
    for (k = n; k > i; k--)
        at_[k] = at_[k - 1];
    at_[i] = v;
    return n + 1;
}

int khr_hudsize_pieces(const KhrHudPlan *plan, KhrHudPiece *out, int most)
{
    const KhrHudSizes *s = &plan->size;
    const float span = (float)(256 + 2 * s->cols), ux = s->w / span, uy = s->h / 192.0f;
    float xs[4 * KHR_HUD_MOVES + 2], ys[4 * KHR_HUD_MOVES + 2];
    KhrRect to[KHR_HUD_MOVES];
    int nx = 0, ny = 0, i, x, y, n = 0, above = 0, row = 0;
    xs[nx++] = 0;
    xs[nx++] = span;
    ys[ny++] = 0;
    ys[ny++] = 192;
    for (i = 0; i < s->n; i++) {
        const KhrHudMove *m = &s->move[i];
        if (m->x1 <= m->x0)
            continue;
        to[i].x0 = (m->ax + m->x0 * m->dx) / ux;
        to[i].x1 = (m->ax + m->x1 * m->dx) / ux;
        to[i].y0 = (m->ay + m->y0 * m->dy) / uy;
        to[i].y1 = (m->ay + m->y1 * m->dy) / uy;
        nx = cut(xs, cut(xs, cut(xs, cut(xs, nx, to[i].x0, span), to[i].x1, span), m->x0, span), m->x1, span);
        ny = cut(ys, cut(ys, cut(ys, cut(ys, ny, to[i].y0, 192), to[i].y1, 192), m->y0, 192), m->y1, 192);
    }
    for (y = 0; y + 1 < ny; y++) {
        const float yc = (ys[y] + ys[y + 1]) / 2;
        int was = -3, same, k;
        above = row;
        row = n;
        for (x = 0; x + 1 < nx; x++) {
            const float xc = (xs[x] + xs[x + 1]) / 2;
            int what = -1; /* as it is; -2: what stood there is elsewhere now */
            for (i = 0; i < s->n; i++) {
                const KhrHudMove *m = &s->move[i];
                if (m->x1 <= m->x0)
                    continue;
                if (xc > to[i].x0 && xc < to[i].x1 && yc > to[i].y0 && yc < to[i].y1) {
                    what = i;
                    break;
                }
                if (xc > m->x0 && xc < m->x1 && yc > m->y0 && yc < m->y1)
                    what = -2;
            }
            if (what == was) {
                out[n - 1].to.x1 = xs[x + 1];
                if (what >= 0)
                    out[n - 1].from.x1 = (xs[x + 1] * ux - s->move[what].ax) / s->move[what].dx;
                else if (what == -1)
                    out[n - 1].from.x1 = xs[x + 1];
                continue;
            }
            if (n == most)
                return 0;
            out[n].to.x0 = xs[x];
            out[n].to.x1 = xs[x + 1];
            out[n].to.y0 = ys[y];
            out[n].to.y1 = ys[y + 1];
            if (what >= 0) {
                const KhrHudMove *m = &s->move[what];
                out[n].from.x0 = (xs[x] * ux - m->ax) / m->dx;
                out[n].from.x1 = (xs[x + 1] * ux - m->ax) / m->dx;
                out[n].from.y0 = (ys[y] * uy - m->ay) / m->dy;
                out[n].from.y1 = (ys[y + 1] * uy - m->ay) / m->dy;
            } else if (what == -1) {
                out[n].from = out[n].to;
            } else {
                out[n].from.x0 = out[n].from.x1 = (float)s->blank_x;
                out[n].from.y0 = out[n].from.y1 = (float)s->blank_y;
            }
            was = what;
            n++;
        }
        /* the same as the row above but for its height: one with it */
        same = y > 0 && n - row == row - above;
        for (k = 0; same && k < n - row; k++) {
            const KhrHudPiece *a = &out[above + k], *b = &out[row + k];
            const int blank_a = a->from.x0 == a->from.x1, blank_b = b->from.x0 == b->from.x1;
            const float gap = a->from.y1 - b->from.y0;
            same = a->to.x0 == b->to.x0 && a->to.x1 == b->to.x1 && a->from.x0 == b->from.x0 && a->from.x1 == b->from.x1 && blank_a == blank_b &&
                   gap < 0.001f && gap > -0.001f;
        }
        if (same) {
            for (k = 0; k < n - row; k++) {
                out[above + k].to.y1 = out[row + k].to.y1;
                out[above + k].from.y1 = out[row + k].from.y1;
            }
            n = row;
            row = above;
        }
    }
    return n;
}

int khr_hudsize_polygon(const KhrHudPlan *plan, int to, float yc, float m[4])
{
    const KhrHudSizes *s = &plan->size;
    const int i = to == KHR_HUD_LEFT || to == KHR_HUD_RIGHT ? s->zone[zone_of(plan, to, (int)(yc / 8))] : 0;
    float across_;
    if (!i)
        return 0;
    across_ = 256.0f / s->w;
    m[0] = s->move[i - 1].dx * (float)(256 + 2 * s->cols) / s->w;
    m[1] = s->move[i - 1].ax * across_;
    m[2] = s->move[i - 1].dy * 192.0f / s->h;
    m[3] = s->move[i - 1].ay * 192.0f / s->h;
    return 1;
}

void khr_hudsize_map(float *x, float *y, float *w, float *h, int own_place, float picture_w, float picture_h)
{
    static const float times[3] = {1.0f, 1.25f, 1.31f}; /* (the larger one ends where the health begins, and leaves a banner room beside the commands) */
    const float wide = whole(*w * times[khr_hudsize_hud]), high = whole(*h * times[khr_hudsize_hud]);
    if (!khr_hudsize_hud || wide > picture_w || high > picture_h)
        return;
    /* where the file has it, a little lower, so that the information line has room above; one put elsewhere by the player keeps its
     * share of the room at each side */
    if (picture_w > *w)
        *x = own_place ? *x + *w - wide : whole(*x * (picture_w - wide) / (picture_w - *w));
    if (own_place)
        *y += 14;
    else if (picture_h > *h)
        *y = whole(*y * (picture_h - high) / (picture_h - *h));
    *w = wide;
    *h = high;
}
