/* A host without threads, for programs that link the GX hook (gfx/g3d_queue.c then runs the geometry engine at once). */
#include <stddef.h>

int khr_host_geometry_thread(void (*fn)(void));
void *khr_host_sem(int initial);
void khr_host_sem_post(void *sem);
int khr_host_sem_wait(void *sem, unsigned int timeout_us);

int khr_host_geometry_thread(void (*fn)(void))
{
    (void)fn;
    return 0;
}

void *khr_host_sem(int initial)
{
    (void)initial;
    return NULL;
}

void khr_host_sem_post(void *sem)
{
    (void)sem;
}

int khr_host_sem_wait(void *sem, unsigned int timeout_us)
{
    (void)sem;
    (void)timeout_us;
    return 0;
}
