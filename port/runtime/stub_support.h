/* Support for generated link stubs and crash reports during bring-up. */
#ifndef KHR_STUB_SUPPORT_H
#define KHR_STUB_SUPPORT_H

/* Called by a generated function stub: logs the name, module and DS address of a
 * game function nothing defines yet, then aborts (or returns 0 when the
 * environment variable KHR_STUB_CONTINUE=1 is set, to explore further). */
void khr_stub_hit(const char *name, const char *module, unsigned ds_address);

/* Installs SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGABRT handlers that print the faulting
 * address, the PC and the nearest symbol, and a backtrace. SIGALRM gets the same
 * report: KHR_WATCHDOG=<seconds> makes main arm it, to show where a hang is. */
void khr_install_crash_handler(void);

/* A data stub at a DS address (generated with the link stubs, ended by a NULL
 * module): placeholder storage for game data no data unit defines. */
struct khr_data_stub {
    const char *module;
    unsigned ds_address;
    unsigned size;
    unsigned char *storage;
};
extern const struct khr_data_stub khr_data_stubs[];

/* A pointer inside a data stub (the ROM holds a DS address there): the fill
 * writes `target`, the host address, at `storage + offset`. */
struct khr_data_reloc {
    const char *module;
    unsigned char *storage;
    unsigned offset;
    const char *target;
};
extern const struct khr_data_reloc khr_data_relocs[];

#endif
