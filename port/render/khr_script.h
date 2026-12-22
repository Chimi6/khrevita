/* Input scripts: buttons by frame number (KHR_INPUT, KHR_HOST_INPUT; format in docs/port/input_scripts.md). */
#ifndef KHR_SCRIPT_H
#define KHR_SCRIPT_H

typedef struct {
    unsigned long first, last;
    unsigned long period, hold; /* period 0: held over the whole range */
    unsigned int keys;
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
void khr_script_free(KhrScript *sc);

#endif
