/* vitaShaRK switches SceShaccCgExt on as it loads the shader compiler, and off again. That library gives Cg back a few of Sony's own
 * extensions; its release in VitaSDK is GPL and carries a header of Sony's (THIRD_PARTY.md). So it is not linked: the first two functions
 * take its place and do nothing.
 * One of the extensions, bit_cast, is used in what vitaGL puts before every GLSL shader: vglUnpack, for GL_FIXED vertices, which we do not
 * have. It is blanked before the compiler sees it (--wrap in CMakeLists.txt); a shader that did use it would fail with an error. */
#include <string.h>

#include <vitashark.h>

int sceShaccCgExtEnableExtensions(void);
void sceShaccCgExtDisableExtensions(void);
SceGxmProgram *__real_shark_compile_shader_extended(const char *src, uint32_t *size, shark_type type, shark_opt opt, int32_t fastmath,
                                                    int32_t fastprecision, int32_t fastint);
SceGxmProgram *__wrap_shark_compile_shader_extended(const char *src, uint32_t *size, shark_type type, shark_opt opt, int32_t fastmath,
                                                    int32_t fastprecision, int32_t fastint);

int sceShaccCgExtEnableExtensions(void)
{
    return 0;
}

void sceShaccCgExtDisableExtensions(void)
{
}

SceGxmProgram *__wrap_shark_compile_shader_extended(const char *src, uint32_t *size, shark_type type, shark_opt opt, int32_t fastmath,
                                                    int32_t fastprecision, int32_t fastint)
{
    char *from = strstr((char *)src, "#define GLFixedToFloat("); /* (vitaGL's own copy of the source, freed after this) */
    char *to = from ? strstr(from, "inline float4x4 vglMul(") : NULL;
    for (; from && from < to; ++from)
        if (*from != '\n')
            *from = ' ';
    return __real_shark_compile_shader_extended(src, size, type, opt, fastmath, fastprecision, fastint);
}
