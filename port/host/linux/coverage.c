/* KHR_COVERAGE=<file>: which of the game's functions a run enters (docs/port/coverage.md).
 *
 * The first byte of every function named in <the program's folder>/link/coverage.txt (tools/coverage.py table) becomes
 * a breakpoint (int3); the first call puts the byte back and marks the function in <file>, one byte per function in the
 * table's order. A function costs one signal the first time and nothing after, so the binary, its timing on the fast
 * clock and its layout are those of any other run. The file is a shared mapping: a run that crashes keeps its marks,
 * and runs may share one (functions marked there already get no breakpoint). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#if defined(__i386__)

typedef struct {
    unsigned char *at;
    unsigned int index;
    unsigned char byte;
} Site;

static Site *sites;
static int site_count;
static unsigned char *marks;

static int by_address(const void *a, const void *b)
{
    const Site *x = a, *y = b;
    return x->at < y->at ? -1 : x->at > y->at;
}

static void on_trap(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    unsigned char *pc = (unsigned char *)uc->uc_mcontext.gregs[REG_EIP] - 1;
    int lo = 0, hi = site_count - 1;
    (void)si;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (sites[mid].at == pc) {
            *pc = sites[mid].byte;
            marks[sites[mid].index] = 1;
            uc->uc_mcontext.gregs[REG_EIP] = (int)pc;
            return;
        }
        if (sites[mid].at < pc)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    signal(sig, SIG_DFL); /* not ours: a real trap (the shift-trapping build uses ud2, SIGILL) */
}

void khr_coverage_init(void)
{
    extern char __executable_start[], etext[];
    const char *path = getenv("KHR_COVERAGE");
    char table[4096];
    struct sigaction sa;
    unsigned long at;
    unsigned int n = 0;
    ssize_t len;
    char *slash, line[256];
    FILE *f;
    int fd, i, kept = 0;
    if (!path || !*path)
        return;
    len = readlink("/proc/self/exe", table, sizeof table - 32);
    if (len <= 0)
        return;
    table[len] = 0;
    slash = strrchr(table, '/');
    strcpy(slash ? slash + 1 : table, "link/coverage.txt");
    f = fopen(table, "r");
    if (!f) {
        fprintf(stderr, "khrevita: KHR_COVERAGE: no %s (python3 tools/coverage.py table)\n", table);
        exit(2);
    }
    sites = malloc(sizeof *sites * 32768);
    while (n < 32768 && fgets(line, sizeof line, f))
        if (sscanf(line, "%lx", &at) == 1) {
            sites[n].at = (unsigned char *)at;
            sites[n].index = n;
            n++;
        }
    fclose(f);
    fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd < 0 || ftruncate(fd, n) != 0 ||
        (marks = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) {
        perror("khrevita: KHR_COVERAGE");
        exit(2);
    }
    close(fd);
    {
        const unsigned long page = (unsigned long)getpagesize();
        unsigned long from = (unsigned long)__executable_start & ~(page - 1), to = ((unsigned long)etext + page - 1) & ~(page - 1);
        if (mprotect((void *)from, to - from, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
            perror("khrevita: KHR_COVERAGE: mprotect");
            exit(2);
        }
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_trap;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigfillset(&sa.sa_mask);
    sigaction(SIGTRAP, &sa, 0);
    for (i = 0; i < (int)n; i++) /* address 0: not in this build */
        if ((char *)sites[i].at >= __executable_start && (char *)sites[i].at < etext && !marks[sites[i].index])
            sites[kept++] = sites[i];
    site_count = kept;
    qsort(sites, (size_t)kept, sizeof *sites, by_address);
    for (i = 0; i < kept; i++) {
        sites[i].byte = i && sites[i].at == sites[i - 1].at ? sites[i - 1].byte : *sites[i].at;
        *sites[i].at = 0xcc;
    }
    fprintf(stderr, "khrevita: coverage: %d functions to find of %u (%s)\n", kept, n, path);
}

#else

void khr_coverage_init(void)
{
}

#endif
