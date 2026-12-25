/* Photo mode's camera (khr_photo.h). Our own code. */
#include "khr_photo.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gfx/g3d_interp.h"

int khr_view_all;

static volatile int requested;
void khr_photo_request(void)
{
    requested = 1;
}

int khr_photo_requested(void)
{
    const int r = requested;
    requested = 0;
    return r;
}

/* --- Tests' own requests --- */
#define DUE_MAX 512
static struct {
    unsigned long frame;
    int polls;
} due[DUE_MAX];
static int due_count = -1;

void khr_photo_add(const char *spec)
{
    if (due_count < 0)
        due_count = 0;
    while (spec && *spec && due_count < DUE_MAX) {
        if (sscanf(spec, "%lu:%d", &due[due_count].frame, &due[due_count].polls) == 2 && due[due_count].polls > 0)
            due_count++;
        spec = strchr(spec, '+');
        spec = spec ? spec + 1 : NULL;
    }
}

int khr_photo_due(unsigned long frame)
{
    int i;
    if (due_count < 0)
        khr_photo_add(getenv("KHR_PHOTO"));
    for (i = 0; i < due_count; i++)
        if (due[i].frame == frame)
            return due[i].polls;
    return 0;
}

/* --- The camera --- */
#define MOVE 7.0       /* units a second, the stick all the way (Sora runs 6) */
#define TURN 2.2       /* radians a second */
#define STEEP 1.5      /* no further up or down than this */
#define ROUND 12.0     /* so far from what the game's camera looked at, at the most (or a little beyond where it stood) */
#define BELOW 1.0      /* and so far below it: Sora's feet, about */

static KhrPhotoView now, start;
static double centre[3], reach, lowest;

static void matrices(const KhrG3dCamera *camera, double *view, double *proj)
{
    int r, c;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c) {
            view[4 * r + c] = c < 3 ? camera->view[3 * r + c] / 4096.0 : r == 3;
            proj[4 * r + c] = camera->proj[4 * r + c] / 4096.0;
        }
}

/* The camera most of the list's polygons in perspective were drawn with, from 1; 0: none. */
static int main_camera(const KhrG3dList *list)
{
    int32_t count[KHR_G3D_CAMERAS + 1] = {0}, i;
    int c, best = 0;
    for (i = 0; i < list->npre; ++i)
        if ((list->pre[i].flags & 0xff) <= KHR_G3D_CAMERAS)
            ++count[list->pre[i].flags & 0xff];
    for (c = 1; c <= list->ncameras && c <= KHR_G3D_CAMERAS; ++c)
        if (list->cameras[c - 1].proj[11] != 0 && count[c] > 0 && (best == 0 || count[c] > count[best]))
            best = c;
    return best;
}

/* The size of a view's axes: 1, unless the game scales its world by the view. */
static double axis_size(const double *view)
{
    return sqrt(view[0] * view[0] + view[4] * view[4] + view[8] * view[8]);
}

int khr_photo_begin(const KhrG3dList *list, double look)
{
    double view[16], proj[16], size, front[3];
    const int c = main_camera(list);
    int k;
    if (!c)
        return 0;
    matrices(&list->cameras[c - 1], view, proj);
    size = axis_size(view);
    if (size < 1e-3)
        return 0;
    memset(&start, 0, sizeof start);
    for (k = 0; k < 3; ++k) {
        start.eye[k] = -(view[12] * view[4 * k] + view[13] * view[4 * k + 1] + view[14] * view[4 * k + 2]) / (size * size);
        front[k] = -view[4 * k + 2] / size;
    }
    start.pitch = asin(front[1] > 1 ? 1 : front[1] < -1 ? -1 : front[1]);
    start.yaw = atan2(-front[0], -front[2]);
    look = look < 2 ? 2 : look > 20 ? 20 : look;
    for (k = 0; k < 3; ++k)
        centre[k] = start.eye[k] + front[k] * look;
    reach = look + 2 > ROUND ? look + 2 : ROUND;
    lowest = centre[1] - BELOW < start.eye[1] ? centre[1] - BELOW : start.eye[1];
    now = start;
    return 1;
}

void khr_photo_reset(void)
{
    now = start;
}

const KhrPhotoView *khr_photo_view(void)
{
    return &now;
}

void khr_photo_move(double seconds, double right, double back, double up, double turn_right, double turn_down)
{
    const double step = MOVE * seconds;
    double d[3], far = 0;
    int k;
    if (right == 0 && back == 0 && up == 0 && turn_right == 0 && turn_down == 0)
        return;
    now.moved = 1;
    now.yaw -= TURN * seconds * turn_right;
    now.pitch -= TURN * seconds * turn_down;
    now.pitch = now.pitch > STEEP ? STEEP : now.pitch < -STEEP ? -STEEP : now.pitch;
    /* forward is where it looks, along the ground: L and R are for the height */
    now.eye[0] += step * (cos(now.yaw) * right + sin(now.yaw) * back);
    now.eye[2] += step * (-sin(now.yaw) * right + cos(now.yaw) * back);
    now.eye[1] += step * up;
    if (now.eye[1] < lowest)
        now.eye[1] = lowest;
    for (k = 0; k < 3; ++k) {
        d[k] = now.eye[k] - centre[k];
        far += d[k] * d[k];
    }
    far = sqrt(far);
    for (k = 0; k < 3 && far > reach; ++k) /* along the edge of the ball it may be in */
        now.eye[k] = centre[k] + d[k] * reach / far;
    if (now.eye[1] < lowest)
        now.eye[1] = lowest;
}

/* world to eye, for that place and look */
static void view_of(const KhrPhotoView *v, double size, double *out)
{
    const double sy = sin(v->yaw), cy = cos(v->yaw), sp = sin(v->pitch), cp = cos(v->pitch);
    const double axes[3][3] = {{cy, 0, -sy}, {sy * sp, cp, cy * sp}, {sy * cp, -sp, cy * cp}}; /* right, up, back */
    int r, c;
    memset(out, 0, 16 * sizeof *out);
    out[15] = 1;
    for (c = 0; c < 3; ++c)
        for (r = 0; r < 3; ++r) {
            out[4 * r + c] = size * axes[c][r];
            out[12 + c] -= size * axes[c][r] * v->eye[r];
        }
}

static int32_t fixed(float f)
{
    const float w = f < -262144.0f ? -262144.0f : f > 262143.0f ? 262143.0f : f; /* (so far beside the view that it is only clipped) */
    return (int32_t)(w * 4096.0f + (w < 0 ? -0.5f : 0.5f));
}

const KhrG3dList *khr_photo_list(const KhrG3dList *held, const KhrPhotoView *view)
{
    static KhrG3dList out;
    static uint32_t made;
    float way[KHR_G3D_CAMERAS + 1][16];
    int there[KHR_G3D_CAMERAS + 1] = {0}, c, k;
    const int most = main_camera(held);
    KhrG3dFinish f;
    int32_t i;
    if (!most || !khr_g3d_list_reserve(&out, held->npre, held->npre_verts))
        return NULL;
    for (c = 1; c <= held->ncameras && c <= KHR_G3D_CAMERAS; ++c) {
        double was[16], proj[16], no_view[16], no_proj[16], to[16], m[16], n[16];
        if (held->cameras[c - 1].proj[11] == 0)
            continue; /* flat on the screen */
        matrices(&held->cameras[c - 1], was, proj);
        if (!khr_g3d_matrix_inverse(was, no_view) || !khr_g3d_matrix_inverse(proj, no_proj))
            continue;
        view_of(view, axis_size(was), to);
        khr_g3d_matrix_product(no_proj, no_view, m); /* from its picture back to the world, and from there to the new one */
        khr_g3d_matrix_product(m, to, n);
        khr_g3d_matrix_product(n, proj, m);
        for (k = 0; k < 16; ++k)
            way[c][k] = (float)m[k];
        there[c] = 1;
    }
    khr_g3d_finish_begin(&f, held, &out);
    for (i = 0; i < held->npre; ++i) {
        const KhrG3dPolygon *p = &held->pre[i];
        const KhrG3dPreVertex *v = &held->pre_verts[p->first];
        KhrG3dPreVertex at[4];
        const float *m;
        c = p->flags & 0xff;
        if (c == 0 || c > KHR_G3D_CAMERAS) { /* not known which: by its places, and the main one's */
            if (v[0].word[3] == v[1].word[3] && v[1].word[3] == v[2].word[3])
                continue;
            c = most;
        }
        if (!there[c] || p->count > 4)
            continue;
        if (!view->moved) {
            khr_g3d_finish_polygon(&f, v, p, &held->pre_info[i]);
            continue;
        }
        m = way[c];
        for (k = 0; k < p->count; ++k) {
            const float x = (float)v[k].word[0] * (1.0f / 4096.0f), y = (float)v[k].word[1] * (1.0f / 4096.0f);
            const float z = (float)v[k].word[2] * (1.0f / 4096.0f), w = (float)v[k].word[3] * (1.0f / 4096.0f);
            int n;
            at[k] = v[k];
            for (n = 0; n < 4; ++n)
                at[k].word[n] = fixed(x * m[n] + y * m[4 + n] + z * m[8 + n] + w * m[12 + n]);
        }
        khr_g3d_finish_polygon(&f, at, p, &held->pre_info[i]);
    }
    if (!khr_g3d_finish_end(&f))
        return NULL;
    out.serial = 0x40000000u | (made += 2); /* a new picture each time, and none of the game's nor the next of one (khr_gl3d_draw) */
    return &out;
}
