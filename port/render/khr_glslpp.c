/* A small preprocessor for our own GLSL: comments, #define (names, and macros with arguments), #undef, #if / #ifdef / #ifndef / #elif /
 * #else / #endif with whole numbers, names, defined(), !, &&, ||, comparisons, + and -. Written for this project. On the Vita it takes the
 * place of the one inside vitaGL (glsl_preprocessor_run, glsl_preprocessor_clean), which comes from a GPL program (THIRD_PARTY.md): as the
 * link finds these two here, it leaves vitaGL's out. What it does not know becomes an #error, which the shader compiler reports. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MACROS 64
#define ARGS 8
#define DEEP 16 /* macros within macros, and #if within #if */

typedef struct Text {
    char *s;
    size_t n, room;
} Text;

typedef struct Macro {
    char *name, *body;
    char *arg[ARGS];
    int args; /* -1: a plain name */
    int busy;
} Macro;

static Macro macros[MACROS];
static int nmacros;
static Text result;

char *glsl_preprocessor_run(char *mode, const char *source);
void glsl_preprocessor_clean(void);

static void put(Text *t, const char *s, size_t n)
{
    if (t->n + n + 1 > t->room) {
        size_t room = (t->n + n + 1) * 2;
        char *p = realloc(t->s, room);
        if (!p)
            abort();
        t->s = p;
        t->room = room;
    }
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = 0;
}

static char *copy(const char *s, size_t n)
{
    Text t = {0};
    put(&t, s, n);
    return t.s;
}

static size_t name_length(const char *s)
{
    size_t n = 0;
    if (isalpha((unsigned char)*s) || *s == '_')
        while (isalnum((unsigned char)s[n]) || s[n] == '_')
            n++;
    return n;
}

static const char *blanks(const char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r')
        s++;
    return s;
}

static Macro *find(const char *s, size_t n)
{
    int i;
    for (i = 0; i < nmacros; ++i)
        if (macros[i].name && strlen(macros[i].name) == n && memcmp(macros[i].name, s, n) == 0)
            return &macros[i];
    return NULL;
}

static void forget(Macro *m)
{
    int i;
    free(m->name);
    free(m->body);
    for (i = 0; i < m->args; ++i)
        free(m->arg[i]);
    memset(m, 0, sizeof *m);
}

static void expand(const char *s, Text *out, int deep);

/* A macro's body with its arguments in place, expanded again. `s` is behind its name; returns the end of what was used. */
static const char *use(Macro *m, const char *s, Text *out, int deep)
{
    Text given[ARGS] = {{0}}, body = {0};
    int i, n = 0;
    if (m->args >= 0) {
        int open = 1;
        const char *at = s = blanks(s) + 1;
        for (; *s && open; ++s) {
            open += (*s == '(') - (*s == ')');
            if (open == 0 || (open == 1 && *s == ',')) {
                if (n < ARGS) {
                    char *one = copy(at, (size_t)(s - at));
                    put(&given[n], "", 0);
                    expand(one, &given[n++], deep + 1);
                    free(one);
                }
                at = s + 1;
            }
        }
    }
    {
        const char *b = m->body;
        while (*b) {
            size_t k = name_length(b);
            if (k == 0) {
                k = 1;
                if (isdigit((unsigned char)*b))
                    while (isalnum((unsigned char)b[k]) || b[k] == '_' || b[k] == '.')
                        k++;
                put(&body, b, k);
            } else {
                for (i = 0; i < m->args; ++i)
                    if (strlen(m->arg[i]) == k && memcmp(m->arg[i], b, k) == 0)
                        break;
                if (i < m->args && i < n)
                    put(&body, given[i].s, given[i].n);
                else
                    put(&body, b, k);
            }
            b += k;
        }
    }
    m->busy = 1;
    if (body.s)
        expand(body.s, out, deep + 1);
    m->busy = 0;
    free(body.s);
    for (i = 0; i < n; ++i)
        free(given[i].s);
    return s;
}

static void expand(const char *s, Text *out, int deep)
{
    while (*s) {
        size_t n = name_length(s);
        if (n == 0) {
            n = 1;
            if (isdigit((unsigned char)*s)) /* (the e of 1.0e5 is no name) */
                while (isalnum((unsigned char)s[n]) || s[n] == '_' || s[n] == '.')
                    n++;
            put(out, s, n);
            s += n;
        } else {
            Macro *m = find(s, n);
            if (m && !m->busy && deep < DEEP && (m->args < 0 || *blanks(s + n) == '(')) {
                s = use(m, s + n, out, deep);
            } else {
                put(out, s, n);
                s += n;
            }
        }
    }
}

/* #if's expression, from the loosest operator to the tightest */
static const char *at;
static int bad;

static long value(int level);

static int taken(const char *op)
{
    at = blanks(at);
    if (strncmp(at, op, strlen(op)) != 0)
        return 0;
    at += strlen(op);
    return 1;
}

static long single(void)
{
    char *end;
    long v;
    if (taken("!"))
        return !single();
    if (taken("-"))
        return -single();
    if (taken("(")) {
        v = value(0);
        bad |= !taken(")");
        return v;
    }
    at = blanks(at);
    if (name_length(at)) { /* a name left over is no macro: 0 */
        at += name_length(at);
        return 0;
    }
    v = strtol(at, &end, 0);
    bad |= end == at;
    at = end;
    return v;
}

static long value(int level)
{
    long v = level == 4 ? single() : value(level + 1), w;
    for (;;) {
        if (level == 0 && taken("||")) {
            w = value(1);
            v = v || w;
        } else if (level == 1 && taken("&&")) {
            w = value(2);
            v = v && w;
        } else if (level == 2 && taken("==")) {
            v = v == value(3);
        } else if (level == 2 && taken("!=")) {
            v = v != value(3);
        } else if (level == 2 && taken("<=")) {
            v = v <= value(3);
        } else if (level == 2 && taken(">=")) {
            v = v >= value(3);
        } else if (level == 2 && taken("<")) {
            v = v < value(3);
        } else if (level == 2 && taken(">")) {
            v = v > value(3);
        } else if (level == 3 && taken("+")) {
            v += value(4);
        } else if (level == 3 && taken("-")) {
            v -= value(4);
        } else {
            return v;
        }
    }
}

static int holds(const char *s)
{
    Text asked = {0}, all = {0};
    long v;
    put(&asked, "", 0);
    put(&all, "", 0);
    while (*s) { /* defined(NAME) before the names become what they stand for */
        size_t n = name_length(s);
        if (n == 7 && memcmp(s, "defined", 7) == 0) {
            const char *name = blanks(s + 7);
            const int closed = *name == '(';
            name = closed ? blanks(name + 1) : name;
            n = name_length(name);
            put(&asked, find(name, n) ? "1" : "0", 1);
            s = name + n;
            if (closed && *(s = blanks(s)) == ')')
                s++;
        } else {
            n = n ? n : 1;
            put(&asked, s, n);
            s += n;
        }
    }
    expand(asked.s, &all, 0);
    at = all.s;
    v = value(0);
    bad |= *blanks(at) != 0;
    free(asked.s);
    free(all.s);
    return v != 0;
}

static void define(const char *s)
{
    const size_t n = name_length(s);
    Macro *m = find(s, n);
    size_t end;
    if (m)
        forget(m);
    else if (nmacros < MACROS)
        m = &macros[nmacros++];
    if (!m || n == 0) {
        bad = 1;
        return;
    }
    m->name = copy(s, n);
    m->args = -1;
    s += n;
    if (*s == '(') {
        m->args = 0;
        for (s = blanks(s + 1); *s && *s != ')'; s = blanks(s)) {
            const size_t k = name_length(s);
            if (k == 0 || m->args == ARGS) {
                bad = 1;
                return;
            }
            m->arg[m->args++] = copy(s, k);
            s = blanks(s + k);
            if (*s == ',')
                s++;
        }
        s += *s == ')';
    }
    s = blanks(s);
    for (end = strlen(s); end && isspace((unsigned char)s[end - 1]);)
        end--;
    m->body = copy(s, end);
}

static int word(const char **s, const char *is)
{
    const size_t n = strlen(is);
    if (name_length(*s) != n || memcmp(*s, is, n) != 0)
        return 0;
    *s = blanks(*s + n);
    return 1;
}

/* The source without comments; their line ends stay. */
static char *uncommented(const char *s)
{
    Text t = {0};
    put(&t, "", 0);
    while (*s) {
        if (s[0] == '/' && s[1] == '/') {
            while (*s && *s != '\n')
                s++;
        } else if (s[0] == '/' && s[1] == '*') {
            put(&t, " ", 1);
            for (s += 2; *s && !(s[0] == '*' && s[1] == '/'); ++s)
                if (*s == '\n')
                    put(&t, "\n", 1);
            s += *s ? 2 : 0;
        } else {
            put(&t, s++, 1);
        }
    }
    return t.s;
}

void glsl_preprocessor_clean(void)
{
    while (nmacros > 0)
        forget(&macros[--nmacros]);
    free(result.s);
    memset(&result, 0, sizeof result);
}

/* The text stays until glsl_preprocessor_clean or the next run. */
char *glsl_preprocessor_run(char *mode, const char *source)
{
    enum { WAITS, HOLDS, DONE }; /* of an #if: no part held yet, this one does, one did */
    char state[DEEP + 1] = {HOLDS};
    int deep = 0, skipped = 0; /* skipped: #ifs inside a part left out */
    char *const all = uncommented(source);
    char *line = all;
    (void)mode;
    glsl_preprocessor_clean();
    put(&result, "", 0);
    while (*line) {
        char *end = strchr(line, '\n');
        const char *s;
        const int last = end == NULL;
        if (last)
            end = line + strlen(line);
        *end = 0;
        s = blanks(line);
        bad = 0;
        if (*s != '#') {
            if (state[deep] == HOLDS && !skipped && *s) {
                expand(line, &result, 0);
                put(&result, "\n", 1);
            }
        } else {
            int is = -1;
            s = blanks(s + 1);
            if (state[deep] != HOLDS || skipped) {
                const char *t = s;
                if (word(&t, "if") || word(&t, "ifdef") || word(&t, "ifndef")) {
                    skipped++;
                    goto next;
                }
                if (skipped) {
                    skipped -= word(&t, "endif");
                    goto next;
                }
            }
            if (word(&s, "endif")) {
                bad = deep == 0;
                deep -= deep > 0;
            } else if (word(&s, "else")) {
                state[deep] = state[deep] == WAITS ? HOLDS : DONE;
                bad = deep == 0;
            } else if (word(&s, "elif")) {
                state[deep] = state[deep] != WAITS ? DONE : holds(s) ? HOLDS : WAITS;
                bad |= deep == 0;
            } else if (state[deep] != HOLDS) {
                goto next;
            } else if (word(&s, "ifdef")) {
                is = find(s, name_length(s)) != NULL;
            } else if (word(&s, "ifndef")) {
                is = find(s, name_length(s)) == NULL;
            } else if (word(&s, "if")) {
                is = holds(s);
            } else if (word(&s, "define")) {
                define(s);
            } else if (word(&s, "undef")) {
                Macro *m = find(s, name_length(s));
                if (m)
                    forget(m);
            } else if (*s) {
                bad = 1;
            }
            if (is >= 0) {
                if (deep < DEEP)
                    state[++deep] = is ? HOLDS : WAITS;
                else
                    bad = 1;
            }
        }
    next:
        if (bad)
            put(&result, "#error khr_glslpp: not understood\n", 34);
        line = last ? end : end + 1;
    }
    if (deep || skipped)
        put(&result, "#error khr_glslpp: an #if without its #endif\n", 45);
    free(all);
    return result.s;
}
