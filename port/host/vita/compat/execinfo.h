/* The Vita's newlib has no backtrace(): the runtime's diagnostics print nothing there. */
#ifndef KHR_VITA_EXECINFO_H
#define KHR_VITA_EXECINFO_H
static inline int backtrace(void **frames, int size)
{
    (void)frames;
    (void)size;
    return 0;
}
static inline void backtrace_symbols_fd(void *const *frames, int size, int fd)
{
    (void)frames;
    (void)size;
    (void)fd;
}
#endif
