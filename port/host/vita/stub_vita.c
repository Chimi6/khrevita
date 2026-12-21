/* Link-stub logging on the Vita (runtime/stub_support.c's counterpart, without signals or
 * backtraces: a crash leaves the system's core dump in ux0:data). Our own code. */
#include "stub_support.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/processmgr.h>

#define MAX_SEEN 256
static const char *seen[MAX_SEEN];
static int seen_count;

void khr_stub_hit(const char *name, const char *module, unsigned ds_address)
{
    int i;
    const char *cont = getenv("KHR_STUB_CONTINUE");
    for (i = 0; i < seen_count; i++)
        if (seen[i] == name)
            return;
    if (seen_count < MAX_SEEN)
        seen[seen_count++] = name;
    fprintf(stderr, "khrevita: STUB reached: %s (module %s, DS address 0x%08x)\n", name, module, ds_address);
    if (cont && strcmp(cont, "1") == 0)
        return;
    fprintf(stderr, "khrevita: stopping at the first stub (set KHR_STUB_CONTINUE=1 to go on)\n");
    fflush(stderr);
    sceKernelExitProcess(1);
}

void khr_install_crash_handler(void)
{
}
