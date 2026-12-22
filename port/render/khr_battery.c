/* The battery test (docs/port/vita.md "Battery test"; tools/battery_test.py starts it and shows the result): with
 * KHR_BATTERY_TEST=<minutes>, once the Vita is off its charger, the scripted scene (KHR_INPUT, a loop) runs under each
 * power mode in turn for that long, and one table says what each took from the battery. Rows go to
 * KHR_BATTERY_FILE as they are done, so a test cut short keeps them. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_power.h"
#include "khr_runtime.h"

#define SETTLE_SECONDS 60 /* of each mode's time, before its measurement starts */

typedef struct Row {
    int mode;
    double minutes, mah, millivolts, pictures;
} Row;

static double seconds(void)
{
    return (double)khr_host_counter() / (double)khr_host_counter_hz();
}

static void put_row(FILE *f, const Row *r, int full)
{
    const double ma = r->minutes > 0 ? r->mah * 60.0 / r->minutes : 0;
    fprintf(f, "%-14s %8.1f %10.0f %8.0f %8.2f %12.1f %14.1f\n", khr_power_title(r->mode), r->minutes, r->mah, ma,
            ma * r->millivolts / 1e6, r->pictures, ma > 0 ? full / ma : 0);
}

static void put_table(const char *path, const Row *rows, int n, int full, const char *end)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f)
        return;
    fprintf(f, "Mode            minutes   mAh used       mA    watts   pictures/s   hours a charge\n");
    for (i = 0; i < n; i++)
        put_row(f, &rows[i], full);
    fprintf(f, "%s\n", end);
    fclose(f);
}

/* the game's thread, at each VBlank (`pictures`: drawn so far) */
void khr_battery_vblank(unsigned int pictures)
{
    static const int order[] = {KHR_POWER_PERFORMANCE, KHR_POWER_AUTO, KHR_POWER_BALANCED, KHR_POWER_SAVER};
    enum { MODES = sizeof order / sizeof order[0] };
    static Row rows[MODES];
    static int minutes = -1, at = -1, measuring;
    static double since, millivolts;
    static unsigned int samples, pictures0, vblanks;
    static KhrBattery start;
    static const char *path;
    KhrBattery now;
    double t;
    if (minutes < 0) {
        minutes = getenv("KHR_BATTERY_TEST") ? atoi(getenv("KHR_BATTERY_TEST")) : 0;
        path = getenv("KHR_BATTERY_FILE") ? getenv("KHR_BATTERY_FILE") : "battery.txt";
    }
    if (minutes <= 0 || khr_fast_clock() || ++vblanks % 60 != 0)
        return; /* once a second */
    if (!khr_host_battery(&now))
        return;
    t = seconds();
    if (now.on_charger) {
        if (at < 0 && vblanks % 1800 == 0)
            put_table(path, rows, 0, now.full_mah, "Waiting for the charger to be unplugged.");
        if (at >= 0) { /* plugged in again: what is measured stays */
            put_table(path, rows, at, now.full_mah, "Stopped: the charger was plugged in.");
            exit(0);
        }
        return;
    }
    if (at < 0 || (measuring && t - since >= minutes * 60.0)) {
        if (at >= 0) {
            Row *r = &rows[at];
            r->mode = order[at];
            r->minutes = (t - since) / 60.0;
            r->mah = start.remaining_mah - now.remaining_mah;
            r->millivolts = samples ? millivolts / samples : now.millivolts;
            r->pictures = (pictures - pictures0) / (t - since);
        }
        at++;
        put_table(path, rows, at, now.full_mah, at == MODES ? "Done." : "Running...");
        if (at == MODES || now.percent < 8) {
            fprintf(stderr, "khrevita: battery test over\n");
            exit(0);
        }
        khr_power_use_mode(order[at]);
        since = t;
        measuring = 0;
        return;
    }
    if (!measuring) {
        if (t - since < SETTLE_SECONDS)
            return;
        measuring = 1;
        since = t;
        start = now;
        pictures0 = pictures;
        samples = 0;
        millivolts = 0;
        return;
    }
    samples++;
    millivolts += now.millivolts;
}
