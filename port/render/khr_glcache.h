/* GL ES 2 programs made through a cache of their compiled binaries (render/khr_glcache.c): the Vita's
 * shader compiler takes seconds a shader, so a program compiled once is kept on the card and loaded
 * from there on later runs. Our own code. */
#ifndef KHR_GLCACHE_H
#define KHR_GLCACHE_H

#include <GLES2/gl2.h>

/* A program from the vertex and fragment sources (each the concatenation of its parts, NULL-ended
 * lists), with the attributes in `attribs` (NULL-ended) bound to locations 0, 1, ... in order. From the
 * cache folder ($KHR_SHADER_CACHE; none when unset) when it holds the program's binary, else compiled,
 * linked and stored there. `name` is for the log. 0 when it does not compile or link. */
GLuint khr_gl_program(const char *name, const char *const *vertex, const char *const *fragment,
                      const char *const *attribs);

/* Non-zero while a program is being compiled (the Vita's watchdog waits; a compile takes seconds). */
extern volatile int khr_gl_compiling;

/* Called (when set) before a program is compiled, with how many programs were asked for before it and about
 * how many a run asks for. */
extern void (*khr_gl_making)(int before, int total);

#endif
