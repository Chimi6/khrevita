/* The ARM7 side of PXI: the runtime stands in for the ARM7's services. The
 * ARM9's PXI_SendWordByFifo hands each message here (patched), and replies go
 * to a queue that the IPC-receive interrupt (IF bit 18) drains through the
 * patched PXIi_HandlerRecvFifoNotEmpty. Data words are whole 32-bit values
 * (host pointers do not fit the DS packet's 26 bits).
 *
 * Services so far:
 * - SOUND (tag 7): a command list arrives and goes to the ARM7 sound driver
 *   (khr_sound.c, docs/port/sound.md), which runs it and marks its tag finished;
 *   the list is also walked here for the ARM9's alarms (SETUP_ALARM, START_TIMER,
 *   STOP_TIMER), which fire on the bus clock. With the driver off (KHR_SOUND=0)
 *   the tag is marked finished here and no sound is made.
 * - The SPI devices (NVRAM 4, touch panel 6, power manager 8, microphone 9):
 *   a request of one or more words (start bit 25, end bit 24, the command in
 *   bits 8-14 of the first word) is answered on its last word with "done,
 *   success": end bit, bit 15, the command, result 0. The touch panel's state
 *   reads as "not touched" from the shared area; nothing else is modelled.
 * - FS (tag 11): the backup memory (khr_backup.c).
 * - RTC (tag 5): the real-time clock (khr_rtc.c).
 * - WM (tag 10): the wireless of a DS with nobody near (khr_wm.c).
 * Other tags are logged once and get no reply. */
#include "khr_runtime.h"
#include "khr_hw.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define TAG_NVRAM 4
#define TAG_RTC 5
#define TAG_TOUCHPANEL 6
#define TAG_SOUND 7
#define TAG_PM 8
#define TAG_MIC 9
#define TAG_WM 10
#define TAG_FS 11
#define SPI_START 0x02000000u
#define SPI_END 0x01000000u
#define IRQ_IPC_RECV (1u << 18)

typedef struct SndCommand {
    struct SndCommand *next;
    uint32_t id;
    uint32_t arg[4];
} SndCommand;

#define SND_COMMAND_SHARED_WORK 0x1d

static volatile uint32_t *snd_shared_work; /* SNDSharedWork: finishCommandTag first */

#define QUEUE 64
static struct { uint32_t tag, data, err; } queue[QUEUE];
static unsigned int head, tail;

void khr_pxi_reply(uint32_t tag, uint32_t data, uint32_t err)
{
    unsigned int next = (tail + 1) % QUEUE;
    if (next == head) {
        fprintf(stderr, "khrevita: PXI reply queue full (tag %u)\n", tag);
        return;
    }
    queue[tail].tag = tag;
    queue[tail].data = data;
    queue[tail].err = err;
    tail = next;
    khr_irq_raise(IRQ_IPC_RECV);
    if (getenv("KHR_TRACE_PXI"))
        fprintf(stderr, "khrevita: PXI reply tag %u data 0x%08x err %u (IME %u IE 0x%08x IF 0x%08x)\n", tag, data,
                err, *(volatile uint32_t *)(khr_hw_io + 0x208), *(volatile uint32_t *)(khr_hw_io + 0x210),
                *(volatile uint32_t *)(khr_hw_io + 0x214));
}

int khr_pxi_recv(uint32_t *tag, uint32_t *data, uint32_t *err)
{
    if (head == tail)
        return -4; /* PXI_FIFO_FAIL_RECV_EMPTY */
    *tag = queue[head].tag;
    *data = queue[head].data;
    *err = queue[head].err;
    head = (head + 1) % QUEUE;
    return 0;
}

/* The sound driver's alarms (SND_SetupAlarm, started and stopped with the
 * timer commands): when one falls due the ARM7 sends the ARM9 its number and
 * id on the sound tag, which calls the callback the ARM9 registered (the
 * stream players run on these). Ticks are the ARM7 timer's 33.513982 MHz / 64. */
#define SND_COMMAND_START_TIMER 0x0c
#define SND_COMMAND_STOP_TIMER 0x0d
#define SND_COMMAND_SETUP_ALARM 0x12
#define SND_ALARMS 8
#define ALARM_ROUND 240u /* a multiple of any count of parts a ring has (4 for the streams) */
#define SND_TICK_CYCLES 64ull /* the sound alarms' tick: 33.513982 MHz / 64 */

static struct {
    uint32_t tick, period, id;
    int active;
    unsigned long long due; /* bus cycles on the VBlank clock */
} alarms[SND_ALARMS];

static unsigned long long now_cycles(void)
{
    return khr_bus_cycles();
}

static void sound(uint32_t data)
{
    const SndCommand *c;
    unsigned int i;
    /* the ARM7's sound driver (khr_sound.c) runs the list; the alarms below stay here, timed as before */
    const int driver = khr_sound_word(data);
    for (c = (const SndCommand *)(uintptr_t)data; c; c = c->next) {
        switch (c->id) {
        case SND_COMMAND_SHARED_WORK:
            snd_shared_work = (volatile uint32_t *)(uintptr_t)c->arg[0];
            break;
        case SND_COMMAND_SETUP_ALARM:
            if (c->arg[0] < SND_ALARMS) {
                alarms[c->arg[0]].tick = c->arg[1];
                alarms[c->arg[0]].period = c->arg[2];
                alarms[c->arg[0]].id = c->arg[3] & 0xff;
            }
            break;
        case SND_COMMAND_START_TIMER:
            for (i = 0; i < SND_ALARMS; i++) {
                if (c->arg[2] & (1u << i)) {
                    alarms[i].active = 1;
                    alarms[i].due = now_cycles() + alarms[i].tick * SND_TICK_CYCLES;
                }
            }
            break;
        case SND_COMMAND_STOP_TIMER:
            for (i = 0; i < SND_ALARMS; i++)
                if (c->arg[2] & (1u << i))
                    alarms[i].active = 0;
            break;
        }
    }
    if (snd_shared_work && !driver)
        snd_shared_work[0]++; /* finishCommandTag (the driver moves it itself) */
}

long long khr_sound_cycles_left(void)
{
    unsigned long long now = now_cycles();
    long long best = -1;
    unsigned int i;
    for (i = 0; i < SND_ALARMS; i++)
        if (alarms[i].active) {
            long long left = alarms[i].due > now ? (long long)(alarms[i].due - now) : 0;
            if (best < 0 || left < best)
                best = left;
        }
    return best;
}

void khr_sound_alarms(void)
{
    unsigned long long now = now_cycles();
    unsigned int i;
    int fired;
    for (i = 0; i < SND_ALARMS; i++)
        if (alarms[i].active && alarms[i].due <= now) {
            khr_sound_sync(); /* the channels have played the ring's quarter the game will refill */
            break;
        }
    for (i = 0; i < SND_ALARMS; i++) {
        for (fired = 0; alarms[i].active && alarms[i].due <= now && fired < 4; fired++) {
            khr_pxi_reply(TAG_SOUND, i | alarms[i].id << 8, 0);
            if (alarms[i].period == 0) {
                alarms[i].active = 0;
            } else {
                alarms[i].due += alarms[i].period * SND_TICK_CYCLES;
            }
        }
        /* Still behind: the rest at the next delivery points. None is left out, or only in rounds of a stream's ring: the game
         * counts them to know which part of the ring to refill (StrmCallback_0201e3b8), and with one missing it wrote where the
         * channel was playing, for the rest of the piece. */
        if (alarms[i].active && alarms[i].due <= now) {
            const unsigned long long round = alarms[i].period * SND_TICK_CYCLES * ALARM_ROUND;
            alarms[i].due += (now - alarms[i].due) / round * round;
        }
    }
}

/* The touch panel's auto sampling (TP_RequestAutoSamplingStartAsync: command 1, the samples a frame in
 * the first word's low byte; command 2 stops it). While it runs the ARM7 samples the panel that many
 * times a frame into the shared area (HW_TOUCHPANEL_BUF, 0x027fffaa) and tells the ARM9 each time
 * (command 0x10, TPi_TpCallback copies the sample into the game's ring). */
static int tp_auto, tp_samples = 1;

static void spi(uint32_t tag, uint32_t data)
{
    static uint32_t command[32];
    if (data & SPI_START) {
        command[tag] = (data >> 8) & 0x7f;
        if (tag == TAG_TOUCHPANEL && command[tag] == 1)
            tp_samples = (int)(data & 0xff) < 1 ? 1 : (int)(data & 0xff) > 4 ? 4 : (int)(data & 0xff);
    }
    if (data & SPI_END) {
        if (tag == TAG_TOUCHPANEL && command[tag] == 1)
            tp_auto = 1;
        if (tag == TAG_TOUCHPANEL && command[tag] == 2)
            tp_auto = 0;
        khr_pxi_reply(tag, SPI_END | 0x8000u | (command[tag] << 8), 0);
    }
}

/* The game's calibration of one axis from the user settings' two points (TP_CalcCalibrateParam, then
 * TP_GetCalibratedPoint): the dot a raw reading gives. */
static int tp_dot(int raw, int raw1, int raw2, int d1, int d2)
{
    const int32_t size = (int32_t)(((uint32_t)(raw1 - raw2)) << 8) / (d1 - d2);
    const int16_t origin = (int16_t)((((raw1 + raw2) << 8) - (d1 + d2) * size) >> 7);
    const int32_t inv = size ? (int32_t)(0x10000000 / size) : 0;
    return (int)(int16_t)(uint16_t)(int32_t)(((int64_t)inv * ((int64_t)(raw << 2) - origin)) >> 22);
}

/* The raw reading at the middle of the readings that give dot `d`. */
static int tp_raw(int d, int raw1, int raw2, int d1, int d2)
{
    int lo = -1, hi = -1, r;
    for (r = 0; r < 4096; r++)
        if (tp_dot(r, raw1, raw2, d1, d2) == d) {
            if (lo < 0)
                lo = r;
            hi = r;
        }
    return lo < 0 ? raw1 + (d - d1) * (raw2 - raw1) / (d2 - d1) : (lo + hi) / 2;
}

void khr_pxi_touch_vblank(int down, int x, int y)
{
    static int last_x = -1, last_y = -1, raw_x, raw_y;
    const uint8_t *nv = khr_hw_shared + 0xc80 + 0x58; /* the user settings' touch calibration */
    uint32_t word = 0;
    int i;
    if (!tp_auto)
        return;
    if (down) {
        x = x < 0 ? 0 : x > 255 ? 255 : x;
        y = y < 0 ? 0 : y > 191 ? 191 : y;
        if (x != last_x || y != last_y) {
            raw_x = tp_raw(x, nv[0] | nv[1] << 8, nv[6] | nv[7] << 8, nv[4], nv[10]);
            raw_y = tp_raw(y, nv[2] | nv[3] << 8, nv[8] | nv[9] << 8, nv[5], nv[11]);
            last_x = x;
            last_y = y;
        }
        word = (uint32_t)raw_x | (uint32_t)raw_y << 12 | 1u << 24; /* touched, valid */
    }
    *(uint16_t *)(khr_hw_shared + 0xfaa) = (uint16_t)word;
    *(uint16_t *)(khr_hw_shared + 0xfac) = (uint16_t)(word >> 16);
    for (i = 0; i < tp_samples; i++)
        khr_pxi_reply(TAG_TOUCHPANEL, 0x10u << 8, 0);
}

int khr_pxi_send(uint32_t tag, uint32_t data, uint32_t err)
{
    static uint32_t logged;
    static int trace = -1;
    if (trace < 0)
        trace = getenv("KHR_TRACE_PXI") != NULL;
    if (trace && tag != TAG_SOUND)
        fprintf(stderr, "khrevita: PXI tag %u data 0x%08x err %u\n", tag, data, err);
    switch (tag) {
    case TAG_SOUND:
        sound(data);
        return 0;
    case TAG_NVRAM:
    case TAG_TOUCHPANEL:
    case TAG_PM:
    case TAG_MIC:
        spi(tag, data);
        return 0;
    case TAG_FS:
        khr_backup_request(data, err);
        return 0;
    case TAG_WM:
        khr_wm_request((void *)(uintptr_t)data);
        return 0;
    case TAG_RTC:
        khr_rtc_request(data);
        return 0;
    default:
        if (tag < 32 && !(logged & (1u << tag))) {
            logged |= 1u << tag;
            fprintf(stderr, "khrevita: PXI message to an ARM7 service not modelled yet: "
                            "tag %u data 0x%08x\n", tag, data);
        }
        return 0;
    }
}

/* A message to the ARM9 with no callback for its tag goes back with the error
 * bit, as PXIi_HandlerRecvFifoNotEmpty does; nothing on our side waits for it. */
int khr_pxi_send_back(uint32_t tag, uint32_t data)
{
    (void)tag;
    (void)data;
    return 0;
}
