/* Programs through a cache of their binaries (khr_glcache.h). Our own code.
 *
 * The key is a 64-bit FNV-1a hash of every source part and attribute name (and a format version), the
 * file `<cache>/<key>.bin`: glGetProgramBinary's bytes. vitaGL's glProgramBinary restores the
 * attribute bindings and both shaders without the compiler; a file that does not load (a vitaGL whose
 * format changed) is compiled again and replaced. Desktop GL ES drivers without program binaries
 * are not asked (only the Vita build uses the cache). */
#include "khr_glcache.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(__vita__)
/* vitaGL's (its header clashes with GLES2/gl2.h) */
void glGetProgramBinary(GLuint program, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary);
void glProgramBinary(GLuint program, GLenum binaryFormat, const void *binary, GLsizei length);
#define HAVE_BINARIES 1
#else
#define HAVE_BINARIES 0 /* desktop GL ES: compiling is fast; no cache */
#endif

volatile int khr_gl_compiling;
void (*khr_gl_making)(int before, int total);

#define FORMAT_VERSION "khr-glcache-1"
#define MAX_BINARY (512 * 1024)
#define PROGRAMS 44 /* asked for by a run (khr_gl_making) */

static uint64_t fnv(uint64_t h, const char *s)
{
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 0x100000001b3ull;
    }
    h ^= 0xff; /* a part's end */
    h *= 0x100000001b3ull;
    return h;
}

static GLuint compile(GLenum type, const char *const *parts, const char *name)
{
    GLuint s = glCreateShader(type);
    GLint ok = 0, n = 0;
    while (parts[n])
        n++;
    if (getenv("KHR_TRACE_GL"))
        fprintf(stderr, "khrevita: compiling the %s %s shader\n", name, type == GL_VERTEX_SHADER ? "vertex" : "fragment");
    glShaderSource(s, n, parts, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        log[0] = 0;
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "khrevita: %s %s shader failed to compile: %s\n", name,
                type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static int linked(GLuint p)
{
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok;
}

GLuint khr_gl_program(const char *name, const char *const *vertex, const char *const *fragment,
                      const char *const *attribs)
{
    const char *dir = getenv("KHR_SHADER_CACHE"), *shipped = getenv("KHR_SHADERS_SHIPPED"), *from;
    static int asked;
    char path[320], ready[320];
    uint64_t key = 0xcbf29ce484222325ull;
    GLuint p, vs, fs;
    int i;
    key = fnv(key, FORMAT_VERSION);
    for (i = 0; vertex[i]; i++)
        key = fnv(key, vertex[i]);
    key = fnv(key, "|");
    for (i = 0; fragment[i]; i++)
        key = fnv(key, fragment[i]);
    key = fnv(key, "|");
    for (i = 0; attribs[i]; i++)
        key = fnv(key, attribs[i]);
    path[0] = ready[0] = 0;
    if (HAVE_BINARIES && dir && *dir)
        snprintf(path, sizeof path, "%s/%08x%08x.bin", dir, (unsigned)(key >> 32), (unsigned)key);
    if (HAVE_BINARIES && shipped && *shipped)
        snprintf(ready, sizeof ready, "%s/%08x%08x.bin", shipped, (unsigned)(key >> 32), (unsigned)key);
    asked++;
    for (i = 0; i < 2; i++) { /* the package's, then those this console compiled */
        FILE *f;
        from = i ? path : ready;
        f = *from ? fopen(from, "rb") : NULL;
        if (f) {
            static unsigned char buf[MAX_BINARY];
            const size_t n = fread(buf, 1, sizeof buf, f);
            fclose(f);
            if (n > 0 && n < sizeof buf) {
                p = glCreateProgram();
#if HAVE_BINARIES
                glProgramBinary(p, 0, buf, (GLsizei)n);
#endif
                if (linked(p)) {
                    if (getenv("KHR_TRACE_GL"))
                        fprintf(stderr, "khrevita: %s program from the cache (%s)\n", name, from);
                    return p;
                }
                glDeleteProgram(p);
            }
            fprintf(stderr, "khrevita: %s: cached program %s does not load\n", name, from);
        }
    }
    if (khr_gl_making)
        khr_gl_making(asked - 1, PROGRAMS);
    khr_gl_compiling++;
    vs = compile(GL_VERTEX_SHADER, vertex, name);
    fs = vs ? compile(GL_FRAGMENT_SHADER, fragment, name) : 0;
    if (!fs) {
        khr_gl_compiling--;
        return 0;
    }
    p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    for (i = 0; attribs[i]; i++)
        glBindAttribLocation(p, (GLuint)i, attribs[i]);
    glLinkProgram(p);
    khr_gl_compiling--;
    if (!linked(p)) {
        char log[1024];
        log[0] = 0;
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "khrevita: %s program failed to link: %s\n", name, log);
        return 0;
    }
    fprintf(stderr, "khrevita: %s program compiled\n", name);
    if (path[0]) {
        static unsigned char buf[MAX_BINARY];
        GLsizei len = 0;
        GLenum format = 0;
        (void)format;
        mkdir(dir, 0777);
#if HAVE_BINARIES
        glGetProgramBinary(p, (GLsizei)sizeof buf, &len, &format, buf);
#endif
        if (len > 0 && len < (GLsizei)sizeof buf) {
            FILE *f = fopen(path, "wb");
            if (f) {
                fwrite(buf, 1, (size_t)len, f);
                fclose(f);
            }
        }
    }
    return p;
}
