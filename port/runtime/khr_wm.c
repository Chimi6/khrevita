/* The wireless manager (PXI tag 10), as the ARM7 of a DS with nobody near answers it (docs/port/avatar_sector.md
 * "Tag Mode"). The Avatar Menu's Tag Mode is its one user (ov015's WH_* helpers): it looks for other DS systems by
 * turns as a parent and by scanning, and rolls for an avatar of its own meanwhile; leaving it waits for the wireless
 * to end, so without answers the screen stays black.
 *
 * A request is a pointer to a buffer: the command in its first halfword, then the arguments; the ARM7 marks the buffer
 * taken (bit 15). The answer goes into the buffer INITIALIZE names, as command, error code and the command's own fields,
 * and a pointer to it over the same tag. Every request succeeds here: a scan finds no parent, a channel is free, a
 * parent gets no child. Answers wait for the next VBlank, one each (a scan takes that long at least; an answer at
 * once would have the scan's callback scan for ever inside the interrupt). Our own code; the numbers are the SDK's
 * (nitro/wm.h). */
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TAG_WM 10
#define TAKEN 0x8000

enum { /* commands */
    INITIALIZE, RESET, END, ENABLE, DISABLE, POWER_ON, POWER_OFF, SET_PARENT_PARAM, START_PARENT, END_PARENT,
    START_SCAN, END_SCAN, START_CONNECT, DISCONNECT, START_MP, SET_MP_DATA, END_MP,
    MEASURE_CHANNEL = 30, START_SCAN_EX = 38
};
enum { READY = 0, STOP = 1, IDLE = 2, SCAN = 5, PARENT = 7, MP_PARENT = 9 }; /* WMStatus.state */
enum { PARENT_STARTED = 0, PARENT_NOT_FOUND = 4, MP_STARTED = 10 };          /* an answer's state */
enum { FAILED = 1 };

#define PENDING 16
static struct {
    uint16_t command, channel;
} pending[PENDING];
static unsigned int head, tail;
static uint16_t *status, *answer; /* WMStatus, the 256-byte answer buffer */

void khr_wm_request(void *request)
{
    uint16_t *r = request;
    const uint16_t command = r[0];
    if (command == INITIALIZE) {
        void *const *arg = (void *const *)request;
        status = arg[2];
        answer = arg[3];
        head = tail = 0;
    }
    pending[tail].command = command;
    pending[tail].channel = r[3]; /* MEASURE_CHANNEL's */
    tail = (tail + 1) % PENDING;
    r[0] |= TAKEN;
}

void khr_wm_vblank(void)
{
    uint16_t command;
    if (head == tail || !answer)
        return;
    command = pending[head].command;
    memset(answer, 0, 256);
    answer[0] = command;
    switch (command) {
    case INITIALIZE:
    case RESET:
    case ENABLE:
    case POWER_ON:
    case END_SCAN:
    case END_PARENT:
        status[0] = IDLE;
        break;
    case END:
    case DISABLE:
        status[0] = READY;
        break;
    case POWER_OFF:
        status[0] = STOP;
        break;
    case START_PARENT:
        status[0] = PARENT;
        answer[4] = PARENT_STARTED;
        break;
    case START_MP:
        status[0] = MP_PARENT;
        answer[2] = MP_STARTED;
        break;
    case END_MP:
        status[0] = PARENT;
        break;
    case START_SCAN:
    case START_SCAN_EX:
        status[0] = SCAN;
        answer[4] = PARENT_NOT_FOUND;
        break;
    case MEASURE_CHANNEL:
        answer[4] = pending[head].channel; /* and [5], how busy it is: 0 */
        break;
    case START_CONNECT:
    case SET_MP_DATA:
        answer[1] = FAILED; /* there is nobody */
        break;
    default:
        break; /* parameters, beacon notices, lifetimes: taken */
    }
    head = (head + 1) % PENDING;
    khr_pxi_reply(TAG_WM, (uint32_t)(uintptr_t)answer, 0);
}
