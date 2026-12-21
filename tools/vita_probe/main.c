/* Stage 1 of the staged device runs (docs/port/vita.md): the smallest eboot, with the game's newlib
 * heap size, that writes a few lines with sceIo and exits. Our own code. */
#include <stdio.h>
#include <string.h>

#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#define OUT "ux0:data/khrevita/probe.txt"

/* the same heap as the game's build (port/host/vita/main.c) */
unsigned int _newlib_heap_size_user = 96 * 1024 * 1024;

static void line(const char *s, int trunc)
{
    SceUID fd = sceIoOpen(OUT, SCE_O_WRONLY | SCE_O_CREAT | (trunc ? SCE_O_TRUNC : SCE_O_APPEND), 0666);
    if (fd < 0)
        return;
    sceIoWrite(fd, s, strlen(s));
    sceIoSyncByFd(fd, 0);
    sceIoClose(fd);
}

int main(void)
{
    char buf[200];
    SceKernelFreeMemorySizeInfo info;
    line("probe: main\n", 1);
    info.size = sizeof info;
    sceKernelGetFreeMemorySize(&info);
    snprintf(buf, sizeof buf, "probe: free user %d KiB, cdram %d KiB, phycont %d KiB\n", info.size_user / 1024,
             info.size_cdram / 1024, info.size_phycont / 1024);
    line(buf, 0);
    line("probe: exiting\n", 0);
    sceKernelExitProcess(0);
    return 0;
}
