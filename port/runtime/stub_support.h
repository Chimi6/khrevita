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

#endif
