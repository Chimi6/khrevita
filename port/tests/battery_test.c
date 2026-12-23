/* Tests of the battery test (render/khr_battery.c) on a made-up battery: a cell that gives the current of the step in
 * force, seen through a gauge that moves in steps of any size. Writes its table under the folder given as argument 1. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static jmp_buf over;
static void test_exit(int code)
{
    longjmp(over, code + 1);
}
#define exit test_exit
#include "../render/khr_battery.c"
#undef exit

static int failures, checks;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c);                                      \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static double now_s, left_mah = 2000, drawn;
static int coarse = 1, charger = 1, fast;
static int in_mode = -1, in_cpu, in_gpu, in_rate, in_sharp = -1;
int khr_menu_request;

unsigned long long khr_host_counter(void) { return (unsigned long long)(now_s * 1e6); }
unsigned long long khr_host_counter_hz(void) { return 1000000; }
int khr_fast_clock(void) { return fast; }
void khr_power_use_mode(int m) { in_mode = m; }
void khr_power_use_clocks(int c, int g) { in_cpu = c; in_gpu = g; }
void khr_power_use_rate(int r) { in_rate = r; }
void khr_sharp_use(int l) { in_sharp = l; }

static double milliamps(void)
{
    double ma = in_cpu ? in_cpu * 0.9 + in_gpu * 0.5 : in_mode == KHR_POWER_PERFORMANCE ? 520 : in_mode == KHR_POWER_SAVER ? 330 : 420;
    if (khr_menu_request)
        return 210;
    if (in_rate == 30)
        ma -= 40;
    return ma + (in_sharp > 0 ? 35 * in_sharp : 0);
}

int khr_host_battery(KhrBattery *b)
{
    b->full_mah = 2200;
    b->remaining_mah = (int)(left_mah / coarse) * coarse;
    b->percent = b->remaining_mah * 100 / b->full_mah;
    b->millivolts = 3500 + (int)(left_mah / 4);
    b->on_charger = charger;
    return 1;
}

static int run(double most)
{
    const double end = now_s + most;
    volatile int code;
    if ((code = setjmp(over)) != 0)
        return code;
    while (now_s < end) {
        now_s += 1 / 60.0;
        if (!charger)
            left_mah -= milliamps() / 3600 / 60;
        drawn += in_rate == 30 ? 0.5 : 1;
        if (khr_menu_request) {
            if (khr_battery_menu((unsigned int)drawn))
                khr_menu_request = 0;
        } else {
            khr_battery_vblank((unsigned int)drawn);
        }
    }
    return 0;
}

static void again(const char *list, const char *mins)
{
    setenv("KHR_BATTERY_STEPS", list, 1);
    setenv("KHR_BATTERY_TEST", mins, 1);
    nsteps = nsamples = measuring = 0;
    minutes = at = -1;
    memset(rows, 0, sizeof rows);
    memset(&gauge, 0, sizeof gauge);
    left_mah = 2000;
    khr_menu_request = 0;
}

static int near(double a, double b, double share)
{
    return a > b * (1 - share) && a < b * (1 + share);
}

int main(int argc, char **argv)
{
    static char file[512];
    char text[4096], one[64];
    Step s;
    FILE *f;
    size_t n;
    snprintf(file, sizeof file, "%s/battery_test.txt", argc > 1 ? argv[1] : ".");
    setenv("KHR_BATTERY_FILE", file, 1);

#define PARSE(t) (snprintf(one, sizeof one, "%s", t), parse_step(one, &s))
    CHECK(PARSE("auto") && s.mode == KHR_POWER_AUTO && s.rate == 0 && s.sharp == -1 && !s.cpu);
    CHECK(PARSE("performance/2x/30/12m") && s.mode == KHR_POWER_PERFORMANCE && s.rate == 30 && s.sharp == 1 && s.minutes == 12);
    CHECK(PARSE("333/111/60") && s.mode == -1 && s.cpu == 333 && s.gpu == 111 && s.rate == 60 && s.sharp == 0);
    CHECK(PARSE("444/222/60/max") && s.cpu == 444 && s.gpu == 222 && s.sharp == 2);
    CHECK(PARSE("333/55") && s.cpu == 333 && s.gpu == 55 && s.rate == 60);
    CHECK(PARSE("333/55/30") && s.rate == 30 && !strcmp(s.name, "333/55/30"));
    CHECK(PARSE("menu/5m") && s.menu && s.minutes == 5 && s.mode == -1);
    CHECK(!PARSE("333") && !PARSE("333/") && !PARSE("333/x") && !PARSE("fast") && !PARSE("auto/45") && !PARSE("") && !PARSE("9999/111"));

    /* the default: the three modes; nothing on the charger or the fast clock */
    unsetenv("KHR_BATTERY_STEPS");
    setenv("KHR_BATTERY_TEST", "10", 1);
    fast = 1;
    CHECK(run(100) == 0 && nsteps == 3 && at == -1);
    setenv("KHR_BATTERY_STEPS", "sharp,auto,sharp-saver,saver", 1);
    read_steps();
    fast = 0;
    CHECK(run(100) == 0 && at == -1);
    charger = 0;
    CHECK(run(5000) == 1 && at == 4 && in_mode == KHR_POWER_SAVER && in_cpu == 0);
    CHECK(near(rows[0].ma, 420, 0.02) && near(rows[1].ma, 420, 0.02) && near(rows[3].ma, 330, 0.02));
    CHECK(near(rows[0].minutes, 5, 0.01) && rows[3].minutes < 5.1); /* a fine gauge: the least time does */
    coarse = 3;
    again("performance,saver", "20");
    CHECK(run(5000) == 1 && rows[0].minutes > 6.9 && rows[0].minutes < 8 && rows[1].minutes > 10.9 && rows[1].minutes < 12);
    CHECK(near(rows[0].ma, 520, 0.02) && near(rows[1].ma, 330, 0.02) && rows[1].off <= 0.05);

    /* a list with clocks, the menu and minutes of its own, a coarse gauge */
    coarse = 10;
    again("performance/2x,333/111/60,nonsense,menu,333/55/30/20m,444/222/60/max", "15");
    CHECK(run(8000) == 1 && nsteps == 5 && at == 5);
    CHECK(near(rows[0].ma, 555, 0.02) && near(rows[1].ma, 355.2, 0.02) && near(rows[2].ma, 210, 0.02));
    CHECK(near(rows[3].ma, 287.2, 0.02) && near(rows[4].ma, 580.6, 0.02));
    CHECK(near(rows[3].minutes, 20, 0.01) && near(rows[1].minutes, 15, 0.01));
    CHECK(near(rows[1].pictures, 60, 0.02) && near(rows[3].pictures, 30, 0.02));
    CHECK(gauge.move == 10 && near(rows[1].off, 10 / rows[1].mah, 0.01));
    f = fopen(file, "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    text[n] = 0;
    if (f)
        fclose(f);
    CHECK(strstr(text, "Done.") && strstr(text, "333/55/30/20m") && strstr(text, "moves by up to 10 mAh"));

    CHECK(near(rows[0].minutes, 15, 0.01));
    /* a gauge too coarse for the time: no figure rather than a wrong one */
    coarse = 100;
    again("auto,saver", "5");
    CHECK(run(2000) == 1 && rows[0].ma == 0);

    /* the charger back in: what is done stays */
    coarse = 1;
    again("auto,saver", "5");
    CHECK(run(500) == 0 && at == 1);
    charger = 1;
    CHECK(run(10) == 1 && near(rows[0].ma, 420, 0.03));

    printf("battery_test: %d of %d checks passed\n", checks - failures, checks);
    printf("%s", text);
    return failures != 0;
}
