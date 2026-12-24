/* The clock (runtime/khr_irq.c) and the sound's alarms (runtime/khr_pxi.c) on a made-up host counter: the settings menu, a
 * long load, the console asleep, days of play, and a stream's refills after a stall (docs/port/threads.md). */
#include "../runtime/khr_irq.c"

#include <stdint.h>
#include <string.h>

static int checks, failed_checks;
#define CHECK(x)                                                                  \
    do {                                                                          \
        checks++;                                                                 \
        if (!(x)) {                                                               \
            failed_checks++;                                                      \
            fprintf(stderr, "clock_test.c:%d: %s\n", __LINE__, #x);               \
        }                                                                         \
    } while (0)

unsigned char khr_hw_io[KHR_IO_SIZE], khr_hw_shared[KHR_SHARED_SIZE];
unsigned int khr_cpsr = 0x1f; unsigned int data_020569cc[4];
static unsigned long long counter; /* microseconds, as the Vita's */
static unsigned int vblanks, locked;
static unsigned long long sound_saw; /* the sound's clock the moment it may go on after a hold */
static int awake;

unsigned long long khr_host_counter(void) { return counter; }
unsigned long long khr_host_counter_hz(void) { return 1000000; }
void khr_host_sleep_us(unsigned int us) { counter += us; }
void khr_host_sleep_ms(unsigned int ms) { khr_host_sleep_us(ms * 1000u); }
int khr_headless(void) { return 0; }
int khr_irq_take(void) { return 0; }
long long khr_alarm_cycles_left(void) { return -1; }
void khr_alarm_poll(void) {}
void khr_display_loaded(void) {}
void khr_display_vblank(void) { vblanks++; }
void khr_dma_vblank(void) {}
unsigned long khr_frame_number(void) { return vblanks; }
void khr_gx_flush(void) {}
void khr_power_awake(void) { awake++; }
void khr_power_late(unsigned int n) { (void)n; }
void khr_power_worked(unsigned int us) { (void)us; }
void khr_prof_begin(int what) { (void)what; }
void khr_prof_end(int what) { (void)what; }
void khr_prof_count(int what, unsigned long n) { (void)what, (void)n; }
void khr_prof_ticks(unsigned long n) { (void)n; }
void khr_sound_lock(void) { CHECK(!locked); locked = 1; }
void khr_sound_unlock(void) { CHECK(locked); locked = 0; }
void khr_sound_hold(int on)
{
    if (!on)
        CHECK(khr_bus_cycles_sound(&sound_saw));
}
void khr_sound_poll(void) {}
void khr_sound_sync(void) {}
int khr_sound_word(unsigned int data) { (void)data; return 1; }
void khr_backup_request(unsigned int data, unsigned int err) { (void)data, (void)err; }
void khr_rtc_request(unsigned int data) { (void)data; }
void khr_wm_request(void *request) { (void)request; }
void khr_wm_vblank(void) {}

/* `us` of play: the game's thread and the sound's look at the clock as they do */
static void play(unsigned long long us, int game, int sound)
{
    const unsigned long long end = counter + us;
    unsigned long long c;
    while (counter < end) {
        counter += 5333;
        if (sound)
            CHECK(khr_bus_cycles_sound(&c));
        if (game)
            khr_irq_wait();
    }
}

static unsigned int counted(void) { return *(unsigned int *)(khr_hw_shared + 0xc3c); }

static void clocks(unsigned long long from)
{
    unsigned long long before, c;
    unsigned int n;
    counter = from;
    looked_at = 0;
    khr_time_start();
    memset(khr_hw_shared, 0, sizeof khr_hw_shared);
    awake = 0;
    play(10000000, 1, 1);
    CHECK(counted() >= 597 && counted() <= 600);

    /* the settings menu for five minutes: neither the game nor the sound sees them pass */
    before = khr_bus_cycles();
    khr_clock_hold(1);
    counter += 300000000;
    khr_clock_hold(0);
    CHECK(sound_saw - before < 1000);
    CHECK(khr_bus_cycles() - before < 1000 && awake == 0);

    /* a load of ten seconds: the sound goes on, the VBlanks were (one interrupt, all counted) */
    n = counted();
    play(10000000, 0, 1);
    khr_irq_wait();
    CHECK(counted() - n >= 597 && counted() - n <= 601 && awake == 0);

    /* the console asleep for eight hours: no time passed; the sound's thread, if first, waits for the game's */
    before = khr_bus_cycles();
    n = counted();
    counter += 8ull * 3600 * 1000000;
    CHECK(!khr_bus_cycles_sound(&c));
    CHECK(khr_bus_cycles() - before < 33514 * 3);
    CHECK(awake == 1 && khr_bus_cycles_sound(&c) && c - before < 33514 * 3);
    khr_irq_wait();
    CHECK(counted() - n <= 2);

    /* asleep with the menu open */
    before = khr_bus_cycles();
    khr_clock_hold(1);
    counter += 3600ull * 1000000;
    (void)khr_bus_cycles();
    counter += 3600ull * 1000000;
    khr_clock_hold(0);
    CHECK(khr_bus_cycles() - before < 1000 && awake == 1);
    play(1000000, 1, 1);
    CHECK(awake == 1);

    /* twice the speed: no jump as it starts and ends, twice the VBlanks between, the sound's clock the same; the menu holds it too */
    before = khr_bus_cycles();
    khr_speed_set(2);
    CHECK(khr_bus_cycles() - before < 1000 && khr_speed() == 2);
    n = counted();
    play(10000000, 1, 1);
    CHECK(counted() - n >= 1194 && counted() - n <= 1200);
    before = khr_bus_cycles();
    CHECK(khr_bus_cycles_sound(&c) && c == before);
    khr_clock_hold(1);
    counter += 60000000;
    khr_clock_hold(0);
    CHECK(khr_bus_cycles() - before < 1000);
    khr_speed_set(1);
    CHECK(khr_bus_cycles() - before < 1000 && awake == 1);
    n = counted();
    play(10000000, 1, 1);
    CHECK(counted() - n >= 597 && counted() - n <= 600 && awake == 1);
}

typedef struct { void *next; uint32_t id, arg[4]; } Command;

/* a stream's alarm of `ms`, the game away for `stall_us`: the parts refilled keep step with the parts played */
static void stream(unsigned long long stall_us)
{
    static Command start = {NULL, 0x0c, {0, 0, 1, 0}}, setup = {&start, 0x12, {0, 20000, 20000, 7}}; /* 38.2 ms */
    unsigned long long began;
    unsigned int refilled = 0, tag, data, err, played;
    int i;
    counter += 1000;
    khr_pxi_send(7, (uint32_t)(uintptr_t)&setup, 0);
    began = khr_bus_cycles();
    for (i = 0; i < 3000; i++) {
        unsigned long long c;
        if (i == 1000)
            counter += stall_us;
        counter += 1000;
        khr_bus_cycles_sound(&c);
        khr_sound_alarms();
        while (khr_pxi_recv(&tag, &data, &err) == 0)
            refilled++;
    }
    played = (unsigned int)((khr_bus_cycles() - began) / (20000 * 64ull));
    CHECK(refilled % 4 == played % 4);
    CHECK(refilled <= played);
}

int main(void)
{
    static const unsigned long long hours[] = {0, 1, 5, 12, 48};
    unsigned int i;
    for (i = 0; i < sizeof hours / sizeof hours[0]; i++)
        clocks(hours[i] * 3600 * 1000000 + 12345);
    clocks(0xffffffffull * 1024 - 5000000); /* the word both threads note their looks in runs over */
    clocks(0x7fffffffull * 1024 - 5000000);
    khr_time_start();
    for (i = 0; i <= 200; i++)
        stream(i * 9973);
    /* two days of play at a stroke, the sound looking on: the VBlanks and the bus clock stay in step */
    khr_irq_wait();
    {
        const unsigned long long c0 = khr_bus_cycles();
        const unsigned int n0 = counted();
        double off;
        for (i = 0; i < 48 * 3600; i++) {
            unsigned long long c;
            counter += 1000000;
            khr_bus_cycles_sound(&c);
        }
        khr_irq_wait();
        off = (double)(khr_bus_cycles() - c0) / 560190.0 - (double)(counted() - n0);
        CHECK(off > -2 && off < 2);
    }
    printf("clock_test: %d checks, %d failed\n", checks, failed_checks);
    return failed_checks != 0;
}
