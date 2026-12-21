/* Tables of code addresses in the ARM9 static module and the ITCM that have no
 * data unit in the decomp: the link gives them zeroed stubs, and the ROM's words
 * are DS addresses, which natively must be the linked functions. Each is filled
 * here at start-up, after the placed data (khr_placed_init). The entries were
 * read from the ARM9 image's ITCM autoload block (addresses only).
 *
 * data_01ffae38 (ITCM): NNS G3D's texture matrix builders, indexed by the
 * material's texture matrix mode (SendTexMtxAltBuilders). */
#include "khr_runtime.h"

typedef void (*CodePtr)(void);

extern CodePtr data_01ffae38[8];
extern void BuildTextureTransformVariantB_0201cd74(void);
extern void BuildTextureTransformVariantE_0201ce78(void);
extern void BuildTextureTransformVariantG_0201cf50(void);
extern void BuildTextureTranslationMatrix_0201cfc4(void);
extern void BuildTextureTransformVariantC_0201d010(void);
extern void BuildTextureTransformVariantF_0201d104(void);
extern void BuildTextureScaleMatrix_0201d1cc(void);
extern void func_01ffae58(void);

void khr_code_tables_init(void)
{
    static const CodePtr texmtx[8] = {
        BuildTextureTransformVariantB_0201cd74, /* 0x0201cd74 */
        BuildTextureTransformVariantE_0201ce78, /* 0x0201ce78 */
        BuildTextureTransformVariantG_0201cf50, /* 0x0201cf50 */
        BuildTextureTranslationMatrix_0201cfc4, /* 0x0201cfc4 */
        BuildTextureTransformVariantC_0201d010, /* 0x0201d010 */
        BuildTextureTransformVariantF_0201d104, /* 0x0201d104 */
        BuildTextureScaleMatrix_0201d1cc,       /* 0x0201d1cc */
        func_01ffae58,                          /* 0x01ffae58 */
    };
    int i;
    for (i = 0; i < 8; i++)
        data_01ffae38[i] = texmtx[i];
}
