/* The battery test (docs/port/vita.md "Battery"; tools/battery_test.py starts it and shows the result): with
 * KHR_BATTERY_TEST=<minutes>, once the Vita is off its charger, the scripted scene (KHR_INPUT, a loop) runs under each step
 * of KHR_BATTERY_STEPS in turn, and one table says what each took from the battery. A step ends when its figure is good to
 * 5 % (LEAST_MINUTES at least), or after that many minutes. A step is its parts
 * joined by '/', steps by ',':
 *   performance, auto, balanced or saver     a power mode; or
 *   <CPU>/<GPU> (333/111)                    fixed clocks in MHz; or
 *   menu                                     the settings menu, still: what the screen and the system take by themselves
 *   30 or 60                                 pictures a second (a mode's own when left out; 60 with fixed clocks)
 *   1x, 2x or max                            the 3D's sharpness (the setting's when left out; 1x with fixed clocks)
 *   <minutes>m                               this step takes just that long
 * The default is the four modes. The table goes to KHR_BATTERY_FILE after each step, so a test cut short keeps what it
 * had; the readings, one every ten seconds, go beside it (.csv).
 *
 * The gauge (mAh left) moves in steps, which may be coarse. So a step's use is counted from the first move of the gauge in
 * its time to the last, and over the time between those two: a part of a move at either end is not lost or taken for a
 * whole one. "+-" is one move against what was counted, the most the figure can be off by. The voltage falls smoothly and
 * is given beside it: steps in which it falls faster took more. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_menu.h"
#include "khr_power.h"
#include "khr_runtime.h"

#define SETTLE_SECONDS 60 /* of each step's time, before its measurement starts */
#define MOST_STEPS 24
#define MOST_SAMPLES 4096
#define AIM 0.05 /* a figure this good ends its step */
#define LEAST_MINUTES 5.0

typedef struct Step {
    char name[32];
    int mode, cpu, gpu, menu, rate, sharp, minutes; /* mode -1: clocks; rate 0, sharp -1: not said */
} Step;

typedef struct Row {
    double minutes, mah, ma, off, volts, volts0, volts1, pictures;
    int moves;
} Row;

static double seconds(void)
{
    return (double)khr_host_counter() / (double)khr_host_counter_hz();
}

/* One step's text into `s`; 0: not one. */
static int parse_step(char *text, Step *s)
{
    static const char *const names[KHR_POWER_ALL] = {"sharp", "auto", "sharp-saver", "saver", "performance"};
    char *part, *rest = text;
    int i, first = 1;
    memset(s, 0, sizeof *s);
    s->mode = s->sharp = -1;
    snprintf(s->name, sizeof s->name, "%.31s", text);
    while ((part = rest) != NULL) {
        char *slash = strchr(part, '/'), *end;
        long n;
        if (slash)
            *slash = 0;
        rest = slash ? slash + 1 : NULL;
        n = strtol(part, &end, 10);
        if (first) {
            first = 0;
            for (i = 0; i < KHR_POWER_ALL; i++)
                if (!strcmp(part, names[i]))
                    s->mode = i;
            s->menu = !strcmp(part, "menu");
            if (s->mode >= 0 || s->menu)
                continue;
            if (end == part || *end || n < 41 || n > 500 || !rest)
                return 0;
            s->cpu = (int)n;
            n = strtol(rest, &end, 10);
            if (end == rest || (*end && *end != '/') || n < 41 || n > 222)
                return 0;
            s->gpu = (int)n;
            s->rate = 60;
            s->sharp = KHR_SHARP_ORIGINAL;
            rest = *end ? end + 1 : NULL;
        } else if (!strcmp(part, "30") || !strcmp(part, "60")) {
            s->rate = (int)n;
        } else if (!strcmp(part, "1x")) {
            s->sharp = KHR_SHARP_ORIGINAL;
        } else if (!strcmp(part, "2x")) {
            s->sharp = KHR_SHARP_TWICE;
        } else if (!strcmp(part, "max")) {
            s->sharp = KHR_SHARP_SCREEN;
        } else if (end != part && !strcmp(end, "m") && n > 1 && n <= 600) {
            s->minutes = (int)n;
        } else {
            return 0;
        }
    }
    return !first;
}

static Step steps[MOST_STEPS];
static Row rows[MOST_STEPS];
static int nsteps, minutes = -1, at = -1, measuring;
static const char *path;

static void read_steps(void)
{
    const char *env = getenv("KHR_BATTERY_STEPS");
    char text[1024], *p = text;
    minutes = getenv("KHR_BATTERY_TEST") ? atoi(getenv("KHR_BATTERY_TEST")) : 0;
    path = getenv("KHR_BATTERY_FILE") ? getenv("KHR_BATTERY_FILE") : "battery.txt";
    if (minutes <= 0)
        return;
    snprintf(text, sizeof text, "%s", env && *env ? env : "sharp,auto,sharp-saver,saver");
    while (p && nsteps < MOST_STEPS) {
        char *comma = strchr(p, ',');
        if (comma)
            *comma = 0;
        if (*p && parse_step(p, &steps[nsteps]))
            nsteps++;
        else
            fprintf(stderr, "khrevita: battery test: \"%s\" is no step; left out\n", p);
        p = comma ? comma + 1 : NULL;
    }
    if (nsteps == 0)
        minutes = 0;
}

/* The gauge in the step's time: its moves, by when they came. */
static struct {
    int last;               /* mAh at the reading before */
    int moves, first, now;  /* the moves so far; the mAh the first and the last one came to */
    double first_at, now_at;
    int move;               /* the largest move seen in the whole test, mAh */
} gauge;

static struct {
    float t;
    short step, mah, millivolts, percent;
} samples[MOST_SAMPLES];
static int nsamples;

static void put_samples(void)
{
    char name[300];
    FILE *f;
    int i;
    snprintf(name, sizeof name, "%s.csv", path);
    if (!(f = fopen(name, "wb")))
        return;
    fprintf(f, "seconds,step,mah,millivolts,percent\n");
    for (i = 0; i < nsamples; i++)
        fprintf(f, "%.0f,%s,%d,%d,%d\n", samples[i].t, samples[i].step < 0 ? "" : steps[samples[i].step].name, samples[i].mah,
                samples[i].millivolts, samples[i].percent);
    fclose(f);
}

static void put_table(int n, int full, const char *end)
{
    FILE *f = fopen(path, "wb");
    double least = 0;
    int i;
    if (!f)
        return;
    fprintf(f, "%-20s %7s %8s %6s %5s %6s %14s %10s %14s\n", "Step", "minutes", "mAh used", "mA", "+-", "watts", "volts", "pictures/s",
            "hours a charge");
    for (i = 0; i < n; i++) {
        const Row *r = &rows[i];
        fprintf(f, "%-20s %7.1f %8.1f ", steps[i].name, r->minutes, r->mah);
        if (r->ma > 0)
            fprintf(f, "%6.0f %4.0f%% %6.2f", r->ma, r->off * 100, r->ma * r->volts / 1000);
        else
            fprintf(f, "%6s %5s %6s", "?", "", "?");
        fprintf(f, "  %5.3f to %5.3f %10.1f ", r->volts0, r->volts1, r->pictures);
        if (r->ma > 0)
            fprintf(f, "%14.1f\n", full / r->ma);
        else
            fprintf(f, "%14s\n", "?");
        if (r->ma > 0 && (least <= 0 || r->ma < least))
            least = r->ma;
    }
    if (least > 0 && gauge.move > 0)
        fprintf(f, "The gauge moves by up to %d mAh: a step needs %.0f minutes to be sure to %.0f %%.\n", gauge.move,
                SETTLE_SECONDS / 60 + (1 / AIM + 1) * gauge.move / least * 60 + 0.5, AIM * 100);
    fprintf(f, "%s\n", end);
    fclose(f);
    put_samples();
}

static void begin_step(const Step *s)
{
    khr_power_use_mode(s->mode >= 0 ? s->mode : KHR_POWER_PERFORMANCE);
    khr_power_use_clocks(s->cpu, s->gpu);
    khr_power_use_rate(s->rate);
    khr_sharp_use(s->sharp);
    if (s->menu)
        khr_menu_request = 1; /* (khr_battery_menu goes on from there) */
}

/* whether the step being measured has had its time */
static int step_over(double for_seconds)
{
    if (steps[at].minutes)
        return for_seconds >= steps[at].minutes * 60.0;
    return for_seconds >= minutes * 60.0 ||
           (for_seconds >= LEAST_MINUTES * 60 && gauge.moves >= 2 && gauge.move <= AIM * (gauge.first - gauge.now));
}

/* once a second; `pictures`: drawn so far. 1: a step ended here */
static int tick(unsigned int pictures)
{
    static double since, started, first_volts, volts, last_sample = -100;
    static unsigned int readings, pictures0;
    static int waited;
    KhrBattery now;
    double t;
    if (!khr_host_battery(&now))
        return 0;
    t = seconds();
    if (now.on_charger) {
        if (at < 0 && waited++ % 30 == 0)
            put_table(0, now.full_mah, "Waiting for the charger to be unplugged.");
        if (at >= 0) { /* plugged in again: what is measured stays */
            put_table(at, now.full_mah, "Stopped: the charger was plugged in.");
            exit(0);
        }
        return 0;
    }
    if (at < 0)
        started = t;
    if (t - last_sample >= 10 && nsamples < MOST_SAMPLES) {
        last_sample = t;
        samples[nsamples].t = (float)(t - started);
        samples[nsamples].step = (short)(measuring ? at : -1);
        samples[nsamples].mah = (short)now.remaining_mah;
        samples[nsamples].millivolts = (short)now.millivolts;
        samples[nsamples++].percent = (short)now.percent;
    }
    if (measuring && now.remaining_mah != gauge.last) {
        const int move = gauge.last > now.remaining_mah ? gauge.last - now.remaining_mah : now.remaining_mah - gauge.last;
        gauge.move = move > gauge.move ? move : gauge.move;
        if (gauge.moves++ == 0) {
            gauge.first = now.remaining_mah;
            gauge.first_at = t;
        }
        gauge.now = now.remaining_mah;
        gauge.now_at = t;
    }
    gauge.last = now.remaining_mah;
    if (at < 0 || (measuring && step_over(t - since))) {
        if (at >= 0) {
            Row *r = &rows[at];
            r->minutes = (t - since) / 60.0;
            r->moves = gauge.moves;
            if (gauge.moves >= 2 && gauge.now < gauge.first) {
                r->mah = gauge.first - gauge.now;
                r->ma = r->mah * 3600.0 / (gauge.now_at - gauge.first_at);
                r->off = gauge.move / r->mah;
            }
            r->volts = readings ? volts / readings / 1000 : now.millivolts / 1000.0;
            r->volts0 = first_volts / 1000;
            r->volts1 = now.millivolts / 1000.0;
            r->pictures = (pictures - pictures0) / (t - since);
        }
        at++;
        put_table(at, now.full_mah, at == nsteps ? "Done." : "Running...");
        if (at == nsteps || now.percent < 8) {
            fprintf(stderr, "khrevita: battery test over\n");
            exit(0);
        }
        begin_step(&steps[at]);
        since = t;
        measuring = 0;
        return 1;
    }
    if (!measuring) {
        if (t - since < SETTLE_SECONDS)
            return 0;
        measuring = 1;
        since = t;
        pictures0 = pictures;
        readings = 0;
        volts = 0;
        first_volts = now.millivolts;
        gauge.moves = 0;
        return 0;
    }
    readings++;
    volts += now.millivolts;
    return 0;
}

/* the game's thread, at each VBlank */
void khr_battery_vblank(unsigned int pictures)
{
    static unsigned int vblanks;
    if (minutes < 0)
        read_steps();
    if (minutes <= 0 || khr_fast_clock() || ++vblanks % 60 != 0)
        return;
    tick(pictures);
}

/* the settings menu open, at each of its polls (16 ms and more): 1 when it is to close (its step is over) */
int khr_battery_menu(unsigned int pictures)
{
    static double last;
    const double t = seconds();
    if (minutes <= 0 || at < 0 || !steps[at].menu || t - last < 1.0)
        return 0;
    last = t;
    return tick(pictures) && !steps[at].menu;
}
