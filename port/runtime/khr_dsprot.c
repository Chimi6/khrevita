/* DS Protect (overlay 104), stubbed to "genuine" as the design says. Each check
 * takes (invoker, param, flags): Detect* run invoker(param) when the condition
 * holds (an emulator, a flash cart, the dummy test), DetectNot* when it does
 * not, and return what the invoker returned. On a genuine card no Detect* fires
 * and every DetectNot* does. Game callers compare the result with ~param (the
 * value InvokeOptionalCallback returns). Replace the ov104 stubs at the routines'
 * addresses (their code is encrypted on the cartridge and has no C). */
typedef unsigned int (*khr_dsprot_invoker)(void *param);

static unsigned int fire(khr_dsprot_invoker invoker, void *param)
{
    return invoker ? invoker(param) : 0;
}

unsigned int func_ov104_020d1ea0(khr_dsprot_invoker i, void *p, int f) { (void)i; (void)p; (void)f; return 0; } /* DetectFlashcart */
unsigned int func_ov104_020d1edc(khr_dsprot_invoker i, void *p, int f) { (void)f; return fire(i, p); }       /* DetectNotFlashcart */
unsigned int func_ov104_020d1f18(khr_dsprot_invoker i, void *p, int f) { (void)i; (void)p; (void)f; return 0; } /* DetectEmulator */
unsigned int func_ov104_020d1f54(khr_dsprot_invoker i, void *p, int f) { (void)f; return fire(i, p); }       /* DetectNotEmulator */
unsigned int func_ov104_020d1f90(khr_dsprot_invoker i, void *p, int f) { (void)i; (void)p; (void)f; return 0; } /* DetectDummy */
unsigned int func_ov104_020d1fcc(khr_dsprot_invoker i, void *p, int f) { (void)f; return fire(i, p); }       /* DetectNotDummy */
