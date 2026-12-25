/* render/khr_glslpp.c: with a file named, its text preprocessed to stdout; without, the cases below (blanks do not count). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *glsl_preprocessor_run(char *mode, const char *source);
void glsl_preprocessor_clean(void);

static int same(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        a += strspn(a, " \t\n");
        b += strspn(b, " \t\n");
        if (*a != *b)
            return 0;
        if (!*a)
            return 1;
    }
}

int main(int argc, char **argv)
{
    static const char *const cases[][2] = {
        {"a // b\n/* c\nd */ e", "a e"},
        {"#define A 1\n#define B 0\n#if A\nx\n#else\ny\n#endif\n#if B\nz\n#else\nw\n#endif\n", "x w"},
        {"#ifdef N\na\n#if Q\nb\n#else\nc\n#endif\n#else\nd\n#endif\n#ifndef N\ne\n#endif", "d e"},
        {"#define F(f, a) g(a)\nv = F(p(1, 2), q);", "v = g(q);"},
        {"#define F(x) (x * x)\n#define T F(3)\nT F(F(y)) F", "(3 * 3) ((y * y) * (y * y)) F"},
        {"#define A A + 1\nA", "A + 1"},
        {"#define e 7\n1.0e5 e", "1.0e5 7"},
        {"#define V 3\n#if defined(V) && V >= 3 && !defined(W)\na\n#elif V == 3\nb\n#else\nc\n#endif", "a"},
        {"#if 0\na\n#elif 2 - 1 == 1\nb\n#elif 1\nc\n#else\nd\n#endif", "b"},
        {"#define A 1\n#undef A\nA", "A"},
        {"#pragma x\n", "#error khr_glslpp: not understood"},
        {"#if 1\n", "#error khr_glslpp: an #if without its #endif"},
    };
    size_t i;
    int failed = 0;
    if (argc > 1) {
        static char text[1 << 20];
        FILE *f = fopen(argv[1], "rb");
        if (!f)
            return 1;
        text[fread(text, 1, sizeof text - 1, f)] = 0;
        fclose(f);
        fputs(glsl_preprocessor_run("full", text), stdout);
        return 0;
    }
    for (i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const char *got = glsl_preprocessor_run("full", cases[i][0]);
        if (!same(got, cases[i][1])) {
            printf("case %d: got \"%s\", not \"%s\"\n", (int)i, got, cases[i][1]);
            failed = 1;
        }
        glsl_preprocessor_clean();
    }
    puts(failed ? "glslpp_test: FAILED" : "glslpp_test: ok");
    return failed;
}
