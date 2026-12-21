/* Debug traces of game state that the port cannot see from outside.
 *
 * KHR_TRACE_SCRIPT=1: every command the script VM (ScriptVm_RunFrame) runs, on stderr, as
 *     SCR <frame> <vm> <group>:<index> <handler> <operand words...>
 * with "(no table)" for a command whose group has no handler table installed (the VM skips
 * it). Event scripts, the field session's script and the battle scripts all run here. The
 * hook is the named patch port/patches/arm9/ScriptVm_RunFrame_02025b18.patch. */
#define _GNU_SOURCE
#include "khr_runtime.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

void khr_trace_script(void *vm, const unsigned char *cmd, void *handler, int has_table)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHR_TRACE_SCRIPT") != NULL;
    if (!on)
        return;
    Dl_info info;
    const char *name = !has_table ? "(no table)"
                       : (handler && dladdr(handler, &info) && info.dli_sname) ? info.dli_sname : "?";
    unsigned int words = *(const unsigned short *)(cmd + 2) & 0x7ff;
    fprintf(stderr, "SCR %lu %p %02x:%02x %s", khr_frame_number(), vm, cmd[0], cmd[1], name);
    for (unsigned int i = 1; i < words && i < 12; i++)
        fprintf(stderr, " %08x", ((const unsigned int *)cmd)[i]);
    fputc('\n', stderr);
}
