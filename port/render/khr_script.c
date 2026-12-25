/* Input scripts: buttons by frame number (KHR_INPUT, KHR_HOST_INPUT; format in docs/port/input_scripts.md).
 * A step is "FIRST[-LAST][/PERIOD[*HOLD]] KEYS", or "... TOUCH@X,Y[>X2,Y2]" for the stylus, "... RS@X,Y[>X2,Y2]" and LS@ for the sticks; a file holds one per line ('#' starts a comment) and may include
 * other files ("include PATH [OFFSET]"). The steps are kept in a growing array: there is no limit on their number. */
#include "khr_script.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "khr_runtime.h" /* KHR_KEY_* */

#define INCLUDE_DEPTH 8

unsigned int khr_script_keys(const KhrScript *sc, unsigned long at)
{
    unsigned int keys = 0;
    int i;
    for (i = 0; i < sc->len; i++)
        if (at >= sc->step[i].first && at <= sc->step[i].last &&
            (!sc->step[i].period || (at - sc->step[i].first) % sc->step[i].period < sc->step[i].hold))
            keys |= sc->step[i].keys;
    return keys;
}

int khr_script_has_touch(const KhrScript *sc, unsigned long at)
{
    int i;
    for (i = 0; i < sc->len; i++)
        if (sc->step[i].touch && at + 30 >= sc->step[i].first)
            return 1;
    return 0;
}

static int point_at(const KhrScript *sc, unsigned long at, int stick, int *x, int *y)
{
    int i;
    for (i = 0; i < sc->len; i++) {
        const KhrScriptStep *st = &sc->step[i];
        if ((stick ? st->stick == stick : st->touch) && at >= st->first && at <= st->last) {
            const long n = (long)(st->last - st->first), k = (long)(at - st->first);
            *x = st->x0 + (n ? (int)((st->x1 - st->x0) * k / n) : 0);
            *y = st->y0 + (n ? (int)((st->y1 - st->y0) * k / n) : 0);
            return 1;
        }
    }
    return 0;
}

int khr_script_touch(const KhrScript *sc, unsigned long at, int *x, int *y)
{
    return point_at(sc, at, 0, x, y);
}

int khr_script_stick(const KhrScript *sc, unsigned long at, int stick, int *x, int *y)
{
    return point_at(sc, at, stick, x, y);
}

static const struct {
    const char *name;
    unsigned int bit;
} key_names[] = {
    {"A", KHR_KEY_A},         {"B", KHR_KEY_B},       {"SELECT", KHR_KEY_SELECT}, {"START", KHR_KEY_START},
    {"RIGHT", KHR_KEY_RIGHT}, {"LEFT", KHR_KEY_LEFT}, {"UP", KHR_KEY_UP},         {"DOWN", KHR_KEY_DOWN},
    {"R", KHR_KEY_R},         {"L", KHR_KEY_L},       {"X", KHR_KEY_X},           {"Y", KHR_KEY_Y},
    {"RS_UP", KHR_KEY_RS_UP}, {"RS_DOWN", KHR_KEY_RS_DOWN}, {"RS_LEFT", KHR_KEY_RS_LEFT}, {"RS_RIGHT", KHR_KEY_RS_RIGHT},
};

unsigned int khr_script_parse_keys(const char *s, const char *end)
{
    unsigned int keys = 0;
    while (s < end) {
        const char *plus = memchr(s, '+', (size_t)(end - s));
        size_t n = (size_t)((plus ? plus : end) - s);
        size_t i;
        for (i = 0; i < sizeof key_names / sizeof key_names[0]; i++)
            if (strlen(key_names[i].name) == n && strncasecmp(s, key_names[i].name, n) == 0)
                keys |= key_names[i].bit;
        s += n + (plus ? 1 : 0);
    }
    return keys;
}

static KhrScriptStep *new_step(KhrScript *sc)
{
    if (sc->len == sc->cap) {
        int cap = sc->cap ? sc->cap * 2 : 256;
        KhrScriptStep *p = realloc(sc->step, (size_t)cap * sizeof *p);
        if (!p) {
            fprintf(stderr, "khrevita: input script: out of memory\n");
            exit(2);
        }
        sc->step = p;
        sc->cap = cap;
    }
    memset(&sc->step[sc->len], 0, sizeof sc->step[0]);
    return &sc->step[sc->len];
}

/* One step, every frame number moved by offset (a step moved before frame 0 starts at 0; one wholly before it
 * is dropped). */
static void parse_step(KhrScript *sc, const char *s, const char *end, long offset)
{
    char *q;
    KhrScriptStep *st;
    long first, last;
    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    if (s >= end || *s == '#')
        return;
    st = new_step(sc);
    st->first = strtoul(s, &q, 10);
    if (q == s) {
        fprintf(stderr, "khrevita: input script: no frame number in \"%.*s\"\n", (int)(end - s), s);
        return;
    }
    st->last = *q == '-' ? strtoul(q + 1, &q, 10) : st->first;
    if (*q == '/') {
        st->period = strtoul(q + 1, &q, 10);
        st->hold = *q == '*' ? strtoul(q + 1, &q, 10) : 4;
    }
    while (q < end && (*q == ':' || *q == ' ' || *q == '\t'))
        q++;
    {
        const char *kend = q;
        while (kend < end && *kend != '#' && *kend != ' ' && *kend != '\t' && *kend != '\r')
            kend++;
        const int stick = kend - q > 3 && !strncasecmp(q, "LS@", 3) ? 1 : kend - q > 3 && !strncasecmp(q, "RS@", 3) ? 2 : 0;
        if (stick || (kend - q > 6 && !strncasecmp(q, "TOUCH@", 6))) {
            int n = sscanf(q + (stick ? 3 : 6), "%d,%d>%d,%d", &st->x0, &st->y0, &st->x1, &st->y1);
            st->touch = !stick && n >= 2;
            st->stick = n >= 2 ? stick : 0;
            if (n < 4) {
                st->x1 = st->x0;
                st->y1 = st->y0;
            }
        } else {
            st->keys = khr_script_parse_keys(q, kend);
        }
    }
    first = (long)st->first + offset;
    last = (long)st->last + offset;
    if (last < 0 || (!st->keys && !st->touch && !st->stick))
        return;
    if (first < 0) { /* keep a periodic step's phase */
        long skip = -first;
        if (st->period)
            skip = (skip + (long)st->period - 1) / (long)st->period * (long)st->period;
        first += skip;
        if (first > last)
            return;
    }
    st->first = (unsigned long)first;
    st->last = (unsigned long)last;
    sc->len++;
}

void khr_script_parse(KhrScript *sc, const char *s)
{
    while (*s) {
        const char *semi = strchr(s, ';'), *end = semi ? semi : s + strlen(s);
        parse_step(sc, s, end, 0);
        s = semi ? semi + 1 : end;
    }
}

static int load_file(KhrScript *sc, const char *path, long offset, int depth)
{
    char line[512];
    FILE *f;
    if (depth > INCLUDE_DEPTH) {
        fprintf(stderr, "khrevita: input script %s: includes nested too deep\n", path);
        return -1;
    }
    if (!(f = fopen(path, "r"))) {
        fprintf(stderr, "khrevita: cannot read input script %s: %s\n", path, strerror(errno));
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        char *s = line, *nl = strchr(line, '\n');
        if (nl)
            *nl = 0;
        while (*s == ' ' || *s == '\t')
            s++;
        if (!strncmp(s, "include", 7) && (s[7] == ' ' || s[7] == '\t')) {
            /* include PATH [OFFSET]: PATH relative to this file's folder */
            char name[512], full[1024];
            long off = 0;
            const char *slash = strrchr(path, '/');
            int n;
            if (sscanf(s + 8, "%511s %ld", name, &off) < 1) {
                fprintf(stderr, "khrevita: input script %s: include without a path\n", path);
                fclose(f);
                return -1;
            }
            if (name[0] == '/' || !slash)
                n = snprintf(full, sizeof full, "%s", name);
            else
                n = snprintf(full, sizeof full, "%.*s/%s", (int)(slash - path), path, name);
            if (n >= (int)sizeof full || load_file(sc, full, offset + off, depth + 1) < 0) {
                fclose(f);
                return -1;
            }
            continue;
        }
        parse_step(sc, s, s + strlen(s), offset);
    }
    fclose(f);
    return 0;
}

int khr_script_load_file(KhrScript *sc, const char *path, long offset)
{
    return load_file(sc, path, offset, 0);
}

int khr_script_load(KhrScript *sc, const char *env)
{
    if (!env || !*env)
        return 0;
    if (*env == '@') {
        int r = khr_script_load_file(sc, env + 1, 0);
        if (!r)
            fprintf(stderr, "khrevita: input script %s: %d steps\n", env + 1, sc->len);
        return r;
    }
    khr_script_parse(sc, env);
    return 0;
}

void khr_script_free(KhrScript *sc)
{
    free(sc->step);
    sc->step = NULL;
    sc->len = sc->cap = 0;
}
