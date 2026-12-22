/* The real-time clock, as the ARM7 serves it over PXI tag 5 for the ARM9's RTC library
 * (RTCi_RunAsyncCommandExAndWait, docs/port/avatar_sector.md "The clock").
 *
 * A request is one word, the command in bits 8-14; the answer goes back with the same word and the result in its low
 * byte, after the raw registers (BCD, 24-hour) are left at 0x027ffde8: the date word (year from bit 0, month from
 * bit 8, day from bit 16, day of the week from bit 24), then the time word (hour, minute, second in its bytes).
 * The game only reads: the day and hour for some floor challenges, the hours that pass for the avatar's happiness.
 *
 * The time is the host's local time; KHR_RTC=YYYY-MM-DDTHH:MM:SS starts it at that one instead and lets it run on the
 * game's clock. On the fast clock (headless runs) there is none without KHR_RTC: nothing answers, as before this file,
 * so the older play tests' saves stay the same byte for byte (the game stamps the date into them, payload +0x277f). */
#include "khr_runtime.h"
#include "khr_hw.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TAG_RTC 5
#define BUS_HZ 33513982ull
enum { READ_DATETIME = 0x10, READ_DATE = 0x11, READ_TIME = 0x12, RESULT_INVALID_COMMAND = 1 };

static uint32_t bcd(int v)
{
    return (uint32_t)(v / 10 % 10 << 4 | v % 10);
}

static void now(struct tm *t)
{
    static int set = -1;
    static struct tm start;
    if (set < 0) {
        const char *env = getenv("KHR_RTC");
        memset(&start, 0, sizeof start);
        set = 0;
        if (env && *env) {
            if (sscanf(env, "%d-%d-%dT%d:%d:%d", &start.tm_year, &start.tm_mon, &start.tm_mday, &start.tm_hour,
                       &start.tm_min, &start.tm_sec) != 6 || start.tm_year < 2000 || start.tm_year > 2099) {
                fprintf(stderr, "khrevita: KHR_RTC: '%s' is not YYYY-MM-DDTHH:MM:SS (2000-2099)\n", env);
                exit(2);
            }
            set = 1;
        }
        start.tm_year -= 1900;
        start.tm_mon -= 1;
    }
    if (set) {
        *t = start;
        t->tm_sec += (int)(khr_bus_cycles() / BUS_HZ);
        t->tm_isdst = -1;
        mktime(t); /* carries the seconds */
    } else {
        time_t host = time(NULL);
        *t = *localtime(&host);
    }
}

void khr_rtc_request(uint32_t data)
{
    const uint32_t command = data >> 8 & 0x7f;
    uint32_t *raw = (uint32_t *)(khr_hw_shared + 0xde8), result = 0;
    struct tm t;
    if (khr_fast_clock() && !getenv("KHR_RTC"))
        return;
    if (command >= READ_DATETIME && command <= READ_TIME) {
        now(&t);
        if (command != READ_TIME)
            raw[0] = bcd(t.tm_year % 100) | bcd(t.tm_mon + 1) << 8 | bcd(t.tm_mday) << 16 | (uint32_t)t.tm_wday << 24;
        if (command != READ_DATE)
            raw[1] = bcd(t.tm_hour) | (uint32_t)(t.tm_hour >= 12) << 6 | bcd(t.tm_min) << 8 | bcd(t.tm_sec) << 16;
    } else {
        fprintf(stderr, "khrevita: RTC command 0x%x not modelled\n", command);
        result = RESULT_INVALID_COMMAND;
    }
    khr_pxi_reply(TAG_RTC, (data & 0x7f00) | 0x8000 | result, 0);
}
