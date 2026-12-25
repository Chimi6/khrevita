/* Input scripts: buttons by frame number (KHR_INPUT, KHR_HOST_INPUT; format in docs/port/input_scripts.md). */
#ifndef KHR_SCRIPT_H
#define KHR_SCRIPT_H

typedef struct {
    unsigned long first, last;
    unsigned long period, hold; /* period 0: held over the whole range */
    unsigned int keys;
    int touch;                  /* the stylus is down, going from (x0, y0) to (x1, y1) over the step */
    int x0, y0, x1, y1;         /* dots of the lower DS screen */
    int stick;                  /* 1 the left, 2 the right stick at (x0, y0), going to (x1, y1) */
} KhrScriptStep;

typedef struct {
    KhrScriptStep *step; /* grown as needed: no limit on the number of steps */
    int len, cap;
} KhrScript;

/* Steps joined by ';' (KHR_INPUT="..."), or "@path" for a file. Returns 0, or -1 if a file cannot be read. */
int khr_script_load(KhrScript *sc, const char *env);
/* A file, one step per line; "include PATH [OFFSET]" lines add another file's steps (PATH relative to this
 * file's folder, every frame number moved by OFFSET, which may be negative). Returns 0, or -1. */
int khr_script_load_file(KhrScript *sc, const char *path, long offset);
/* The steps of a string, joined by ';'. */
void khr_script_parse(KhrScript *sc, const char *s);
/* The keys held at frame (or poll) number at. */
unsigned int khr_script_keys(const KhrScript *sc, unsigned long at);
/* "A+LEFT": the keys named between s and end. */
unsigned int khr_script_parse_keys(const char *s, const char *end);
/* Whether a step has held the stylus by then, or will within half a second; and whether one does at that frame,
 * with where. (A panel that answers from the start changes some menus' timing, so scripts that never touch and
 * the part before the first touch run without.) */
int khr_script_has_touch(const KhrScript *sc, unsigned long at);
int khr_script_touch(const KhrScript *sc, unsigned long at, int *x, int *y);
/* The left (1) or right (2) stick at that number, -128 to 127, y down: 1 when a step moves it. */
int khr_script_stick(const KhrScript *sc, unsigned long at, int stick, int *x, int *y);
void khr_script_free(KhrScript *sc);

#endif
