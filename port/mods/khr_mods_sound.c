/* Sounds from mods: sounds/seq/<sequence>, sounds/seqarc/<archive>/<entry>, sounds/strm/<stream>, .wav or .ogg
 * (khdays-port's names; the dump lists them). The original goes on unheard, so the game waits for it, pauses, fades
 * and stops it as ever, and the file plays in its place at the volume the game gives that player.
 *
 * A short sound (an effect) is kept decoded; a longer one is read and decoded as it plays, by a thread of its own,
 * into a ring of about two thirds of a second. Files are looked at by that thread after the start; until then, and
 * when a file cannot be used, the original is heard. On the fast clock (headless) everything is done at once
 * instead. When mods are switched the mixing side takes a new index at its next look-up; a sound stays where it is in
 * memory, for the thread and the voices. Our own code; Ogg Vorbis is read by stb_vorbis. */
#include "mods_int.h"

#include "khr_runtime.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#include <semaphore.h>
#endif

#define STB_VORBIS_NO_PUSHDATA_API
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#include "../third_party/stb_vorbis.c"
#pragma GCC diagnostic pop
#undef L
#undef C
#undef R

#define SHORT_FRAMES 96000u /* two seconds at 48 kHz: kept decoded */
#ifdef __vita__
#define KEPT_BYTES (8u << 20) /* all of them together */
#else
#define KEPT_BYTES (64u << 20)
#endif
#define RING 32768u /* frames */
#define VOICES 20

/* What the threads share (the game's switches mods, the audio side finds and mixes, a third reads the files) is put after
 * what it stands for and got before it. The audio side takes no lock and frees nothing. */
#define GET(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define PUT(x, v) __atomic_store_n(&(x), v, __ATOMIC_RELEASE)

int khr_mods_sound;

typedef struct Sound {
    int kind, number, entry;
    const ModFile *file;
    int wanted; /* its mod is on (PUT by the game's thread) */
    int state; /* 0 not looked at, 1 good, -1 not usable (PUT by the thread, after all that follows) */
    int ogg, channels, bits;
    uint32_t rate, frames, data; /* data: where a WAV's samples start */
    uint32_t loop_start, loop_end; /* loop_end 0: no loop points */
    int16_t *kept; /* decoded whole, `channels` a frame */
} Sound;
static Sound **sounds; /* every one there ever was, by number; a longer list takes the place of a full one */
static int sound_count; /* PUT after the sound is there */
static int sound_room, threaded;
typedef struct Index {
    struct Index *under; /* in the pile of those done with */
    int count;
    int n[]; /* in order of kind, number and entry */
} Index;
static Index *index_now;           /* the mixing side's, under the driver's lock */
static Index *index_next;          /* put there by the game's thread */
static Index *index_done;          /* a pile of those the mixing side has done with, for the game's thread to free */

/* What reads a file as it plays (the thread's). */
typedef struct Reader {
    const Sound *s;
    FILE *f;
    stb_vorbis *v;
    uint32_t at; /* the next frame */
    int again;   /* times it started over */
    int failed;  /* the last read failed and the file was opened anew */
} Reader;

typedef struct Voice {
    /* the audio side's */
    int sound; /* -1: silent */
    unsigned int serial;
    int over, paused, playing;
    int past; /* heard to the file's end at least once */
    float gain, now; /* `now` follows `gain`, so that a change does not click */
    uint32_t frame, fraction; /* a kept sound's place */
    /* between the two, all with GET and PUT but by the side that alone writes it: the audio side asks (want), the thread
     * answers (have); `read` is the audio side's while they are equal, else the thread's */
    unsigned int want, have;
    int want_sound;
    uint32_t read, written; /* frames */
    int at_end, passes;
    uint32_t end; /* where in the ring it first began again, once `passes` is not 0 */
    int16_t (*ring)[2];
    /* the thread's */
    Reader reader;
} Voice;
static Voice voices[VOICES];

/* --- names --- */

static int by_number(const void *a, const void *b)
{
    const Sound *x = sounds[*(const int *)a], *y = sounds[*(const int *)b];
    if (x->kind != y->kind)
        return x->kind - y->kind;
    if (x->number != y->number)
        return x->number - y->number;
    return x->entry != y->entry ? x->entry - y->entry : mods_by_load(x->file, y->file);
}

int khr_mods_sound_find(int kind, int number, int entry)
{
    int lo = 0, hi;
    if (GET(index_next)) {
        Index *before = index_now;
        index_now = __atomic_exchange_n(&index_next, NULL, __ATOMIC_ACQ_REL); /* (only this side empties it) */
        if (before) { /* freed by the game's thread: the heap has a lock */
            before->under = GET(index_done);
            while (!__atomic_compare_exchange_n(&index_done, &before->under, before, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                ;
        }
    }
    hi = index_now ? index_now->count : 0;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        const Sound *s = sounds[index_now->n[mid]];
        if (s->kind < kind || (s->kind == kind && (s->number < number || (s->number == number && s->entry < entry))))
            lo = mid + 1;
        else
            hi = mid;
    }
    if (index_now && lo < index_now->count) {
        const Sound *s = sounds[index_now->n[lo]];
        if (s->kind == kind && s->number == number && s->entry == entry && GET(s->state) > 0)
            return index_now->n[lo];
    }
    return -1;
}

/* The archive's names (its SYMB block): the number of `name` in the list at `list`, -1. `step`: 4, or 8 in the list
 * of sequence archives (*sub gets the place of the entries' list). */
static uint8_t *symbols;
static uint32_t symbols_size;

static int name_number(uint32_t list, int step, const char *name, size_t length, uint32_t *sub)
{
    uint32_t n, i;
    if (list == 0 || list > symbols_size - 4 || (n = mods_u32(symbols + list)) > (symbols_size - list - 4) / (uint32_t)step)
        return -1;
    for (i = 0; i < n; i++) {
        const uint32_t at = mods_u32(symbols + list + 4 + i * (uint32_t)step);
        if (at && at < symbols_size && strlen((const char *)symbols + at) == length &&
            !strncasecmp((const char *)symbols + at, name, length)) {
            if (sub)
                *sub = mods_u32(symbols + list + 8 + i * 8);
            return (int)i;
        }
    }
    return -1;
}

static int read_symbols(KhrRomRead read, unsigned int size)
{
    uint32_t at, length;
    uint8_t head[0x40];
    if (!mods_card_file(read, size, "sd/sound_data.sdat", &at, &length) || length < sizeof head)
        return 0;
    read(head, at, sizeof head);
    symbols_size = mods_u32(head + 0x14);
    if (memcmp(head, "SDAT", 4) || symbols_size < 0x40 || symbols_size > 0x400000 || mods_u32(head + 0x10) > length - symbols_size ||
        !(symbols = malloc(symbols_size + 1)))
        return 0;
    read(symbols, at + mods_u32(head + 0x10), symbols_size);
    symbols[symbols_size] = 0;
    return 1;
}

/* --- reading files --- */

static int comment_number(const char *c, const char *key, uint32_t *v)
{
    const size_t n = strlen(key);
    if (strncasecmp(c, key, n) || c[n] != '=' || !isdigit((unsigned char)c[n + 1]))
        return 0;
    *v = (uint32_t)strtoul(c + n + 1, NULL, 10);
    return 1;
}

static stb_vorbis *open_ogg(const ModFile *f)
{
    FILE *in = mods_open(f);
    int error;
    stb_vorbis *v = in ? stb_vorbis_open_file(in, 1, &error, NULL) : NULL; /* (closes the file itself, also when it fails) */
    return v;
}

/* Looks at a file: its format, length and loop. */
static const char *look(Sound *s)
{
    if (s->ogg) {
        stb_vorbis *v = open_ogg(s->file);
        stb_vorbis_comment c;
        stb_vorbis_info info;
        uint32_t start = 0, length = 0;
        int i, has = 0;
        if (!v)
            return "is no Ogg Vorbis file that can be read";
        info = stb_vorbis_get_info(v);
        c = stb_vorbis_get_comment(v);
        for (i = 0; i < c.comment_list_length; i++) {
            has |= comment_number(c.comment_list[i], "LOOPSTART", &start);
            comment_number(c.comment_list[i], "LOOPLENGTH", &length);
        }
        s->rate = info.sample_rate;
        s->channels = info.channels;
        s->frames = stb_vorbis_stream_length_in_samples(v);
        stb_vorbis_close(v);
        if (has && start < s->frames) {
            s->loop_start = start;
            s->loop_end = length && length < s->frames - start ? start + length : s->frames;
        }
    } else {
        FILE *f = mods_open(s->file);
        uint8_t b[64];
        uint32_t at = 12, bytes = 0;
        int format = 0;
        if (!f)
            return "cannot be read";
        if (fread(b, 1, 12, f) != 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) {
            fclose(f);
            return "is no WAV file";
        }
        while (fseek(f, (long)at, SEEK_SET) == 0 && fread(b, 1, 8, f) == 8) {
            const uint32_t n = mods_u32(b + 4);
            if (!memcmp(b, "fmt ", 4) && n >= 16 && fread(b, 1, n < 40 ? 16 : 40, f) >= 16) {
                format = (int)mods_u16(b);
                if (format == 0xfffe && n >= 40)
                    format = (int)mods_u16(b + 24);
                s->channels = (int)mods_u16(b + 2);
                s->rate = mods_u32(b + 4);
                s->bits = (int)mods_u16(b + 14);
            } else if (!memcmp(b, "data", 4)) {
                s->data = at + 8;
                bytes = n < s->file->size - s->data ? n : s->file->size - s->data;
            } else if (!memcmp(b, "smpl", 4) && n >= 60 && fread(b, 1, 60, f) == 60 && mods_u32(b + 28) >= 1) {
                s->loop_start = mods_u32(b + 44);
                s->loop_end = mods_u32(b + 48) + 1;
            }
            if (n > s->file->size || at + 8 + n + (n & 1) >= s->file->size)
                break;
            at += 8 + n + (n & 1);
        }
        fclose(f);
        if (format != 1 || (s->bits != 8 && s->bits != 16 && s->bits != 24) || !s->data)
            return "is no WAV of plain 8, 16 or 24 bit samples";
        if (s->channels >= 1 && s->channels <= 2)
            s->frames = bytes / (uint32_t)(s->channels * s->bits / 8);
        if (s->loop_end > s->frames)
            s->loop_end = s->frames;
        if (s->loop_start >= s->loop_end)
            s->loop_start = s->loop_end = 0;
    }
    if (s->channels < 1 || s->channels > 2)
        return "has more than two channels";
    if (s->rate < 4000 || s->rate > 96000 || s->frames < 16)
        return "has no sound in it, or a rate outside 4000 to 96000 Hz";
    return NULL;
}

static void reader_close(Reader *r)
{
    if (r->f)
        fclose(r->f);
    if (r->v)
        stb_vorbis_close(r->v);
    memset(r, 0, sizeof *r);
}

static int reader_open(Reader *r, const Sound *s)
{
    reader_close(r);
    r->s = s;
    if (s->ogg) {
        r->v = open_ogg(s->file);
        return r->v != NULL;
    }
    r->f = mods_open(s->file);
    return r->f && fseek(r->f, (long)s->data, SEEK_SET) == 0;
}

/* Up to `frames` frames as the file has them, `channels` samples each; 0 at the end or on an error. */
static uint32_t reader_take(Reader *r, int16_t *out, uint32_t frames)
{
    const Sound *s = r->s;
    const uint32_t end = s->loop_end ? s->loop_end : s->frames;
    uint32_t got;
    if (r->at >= end)
        return 0;
    if (frames > end - r->at)
        frames = end - r->at;
    if (s->ogg) {
        const int n = stb_vorbis_get_samples_short_interleaved(r->v, s->channels, out, (int)frames * s->channels);
        got = n > 0 ? (uint32_t)n : 0;
    } else {
        const int size = s->bits / 8, count = s->channels;
        uint8_t raw[1536];
        uint32_t i;
        got = 0;
        while (got < frames) {
            uint32_t n = (uint32_t)sizeof raw / (uint32_t)(size * count);
            n = n < frames - got ? n : frames - got;
            n = (uint32_t)fread(raw, (size_t)(size * count), n, r->f);
            if (!n)
                break;
            for (i = 0; i < n * (uint32_t)count; i++)
                out[got * (uint32_t)count + i] = size == 1   ? (int16_t)((raw[i] - 128) * 256)
                                                 : size == 2 ? (int16_t)mods_u16(raw + i * 2)
                                                             : (int16_t)mods_u16(raw + i * 3 + 1);
            got += n;
        }
    }
    r->at += got;
    return got;
}

static int reader_seek(Reader *r, uint32_t frame)
{
    r->at = frame;
    if (r->s->ogg)
        return stb_vorbis_seek(r->v, frame);
    return fseek(r->f, (long)(r->s->data + frame * (uint32_t)(r->s->channels * r->s->bits / 8)), SEEK_SET) == 0;
}

/* A read that gave nothing before the sound's end: the file opened anew where it was. */
static int reader_again(Reader *r)
{
    const Sound *s = r->s;
    const uint32_t at = r->at;
    const int again = r->again;
    if (!reader_open(r, s))
        return 0;
    r->again = again;
    r->failed = 1;
    return reader_seek(r, at);
}

/* --- the thread's work --- */

static uint32_t kept_bytes;

static void look_at(Sound *s)
{
    const char *wrong = look(s);
    if (wrong) {
        mods_log(s->file, "%s: the original is heard", wrong);
        PUT(s->state, -1);
        return;
    }
    if (s->frames <= SHORT_FRAMES && kept_bytes + s->frames * 2u * (uint32_t)s->channels <= KEPT_BYTES) {
        Reader r;
        const uint32_t end = s->loop_end ? s->loop_end : s->frames;
        uint32_t at = 0, n;
        int16_t *kept = malloc(end * 2u * (uint32_t)s->channels);
        memset(&r, 0, sizeof r);
        if (kept && reader_open(&r, s)) {
            while (at < end && (n = reader_take(&r, kept + at * (uint32_t)s->channels, end - at)) > 0)
                at += n;
            memset(kept + at * (uint32_t)s->channels, 0, (end - at) * 2u * (uint32_t)s->channels);
            kept_bytes += end * 2u * (uint32_t)s->channels;
            s->kept = kept;
        } else {
            free(kept);
        }
        reader_close(&r);
    }
    PUT(s->state, 1);
}

/* Fills a voice's ring; 1 when there was something to do. */
static int fill(Voice *v)
{
    static int16_t part[2048];
    const unsigned int want = GET(v->want);
    uint32_t room, i;
    int did = 0;
    if (want != v->have) { /* another sound, or the same from its start */
        const int n = GET(v->want_sound); /* (if it is of a later `want` already, that one comes next) */
        if (!v->ring)
            v->ring = malloc(RING * sizeof *v->ring);
        PUT(v->read, 0);
        PUT(v->written, 0);
        PUT(v->passes, 0);
        PUT(v->at_end, !v->ring || n < 0 || !reader_open(&v->reader, GET(sounds)[n]));
        if (v->at_end)
            reader_close(&v->reader);
        did = 1;
    }
    while (!v->at_end && (room = RING - (v->written - GET(v->read))) >= 1024 && want == GET(v->want)) {
        const Sound *s = v->reader.s;
        uint32_t got;
        got = reader_take(&v->reader, part, 1024);
        did = 1;
        if (got) {
            v->reader.failed = 0;
        } else if (v->reader.at < (s->loop_end ? s->loop_end : s->frames)) {
            /* the file cannot be read (its handle may be gone since the console slept): opened anew once */
            if (v->reader.failed || !reader_again(&v->reader)) {
                PUT(v->at_end, 1);
                reader_close(&v->reader);
            }
            continue;
        }
        for (i = 0; i < got; i++) {
            int16_t *to = v->ring[(v->written + i) & (RING - 1)];
            to[0] = part[i * (uint32_t)s->channels];
            to[1] = part[i * (uint32_t)s->channels + (uint32_t)s->channels - 1];
        }
        PUT(v->written, v->written + got);
        if (!got) { /* the loop, or music without one from the start again (while the game keeps it on) */
            if ((!s->loop_end && s->kind == KHR_MODS_SEQARC) || v->reader.again > 1000000 ||
                !reader_seek(&v->reader, s->loop_end ? s->loop_start : 0)) {
                PUT(v->at_end, 1);
                reader_close(&v->reader);
            } else {
                v->reader.again++;
                if (!v->passes)
                    PUT(v->end, v->written);
                PUT(v->passes, v->passes + 1);
            }
        }
        if (want != v->have && v->written >= RING / 4) { /* enough to begin with */
            PUT(v->have, want);
        }
    }
    PUT(v->have, want); /* after the ring's new places: the mixer goes by them once it sees it */
    return did;
}

static void work(void)
{
    int i, again = 1;
    while (again)
        for (i = again = 0; i < VOICES; i++)
            if (GET(voices[i].want) != voices[i].have || (!voices[i].at_end && voices[i].written - GET(voices[i].read) < RING / 2))
                again |= fill(&voices[i]);
}

/* What wakes the thread: a semaphore, since the audio side posts it and must not wait for a lock another thread has. */
#ifdef __vita__
static void *sound_wake;
static int sound_thread(SceSize size, void *arg)
#else
static sem_t sound_wake;
static void *sound_thread(void *arg)
#endif
{
    int i;
#ifdef __vita__
    (void)size;
#endif
    (void)arg;
    for (;;) {
        for (i = 0; i < GET(sound_count); i++) {
            Sound *s = GET(sounds)[i];
            if (s->state == 0 && GET(s->wanted)) {
                work(); /* what plays already comes first */
                look_at(s);
            }
        }
        work();
#ifdef __vita__
        khr_host_sem_wait(sound_wake, 0);
#else
        sem_wait(&sound_wake);
        while (sem_trywait(&sound_wake) == 0) /* asked several times: looked at once */
            ;
#endif
    }
    return 0;
}

static void ask(void)
{
    if (!threaded) {
        work();
        return;
    }
#ifdef __vita__
    khr_host_sem_post(sound_wake);
#else
    sem_post(&sound_wake);
#endif
}

static int begin_thread(void)
{
#ifdef __vita__
    SceUID t;
    /* above the textures' decoder, below the drawing's helper: a ring lasts two thirds of a second */
    if (!(sound_wake = khr_host_sem(0)))
        return 0;
    t = sceKernelCreateThread("khr mod sounds", sound_thread, 0x10000100 + 10, 128 * 1024, 0, 0, NULL);
    return t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0;
#else
    pthread_t t;
    return sem_init(&sound_wake, 0, 0) == 0 && pthread_create(&t, NULL, sound_thread, NULL) == 0;
#endif
}

/* --- the audio side --- */

int khr_mods_sound_drive(int voice, int sound, unsigned int serial, int playing, int stopped, int paused, float gain)
{
    Voice *v = &voices[voice];
    if (playing && sound >= 0 && (v->sound < 0 || v->serial != serial || v->sound != sound)) {
        v->sound = sound;
        v->serial = serial;
        v->over = v->past = 0;
        v->now = gain;
        v->frame = v->fraction = 0;
        if (!GET(sounds)[sound]->kept) {
            PUT(v->want_sound, sound);
            PUT(v->want, v->want + 1);
            ask();
        }
    }
    if (v->sound < 0)
        return 0;
    if (v->serial != serial || (playing && sound != v->sound)) { /* something else plays there now */
        if (!GET(GET(sounds)[v->sound]->wanted) && !GET(sounds)[v->sound]->kept) { /* its mod was switched off: its file is closed */
            PUT(v->want_sound, -1);
            PUT(v->want, v->want + 1);
            ask();
        }
        v->sound = -1;
        return 0;
    }
    v->playing = playing;
    v->paused = paused;
    v->gain = gain;
    if (!playing && (stopped || GET(sounds)[v->sound]->loop_end || v->past)) {
        v->sound = -1; /* stopped, or a loop whose original has ended; a longer file plays on to its end (khr_mods_sound_mix) */
        return 1;
    }
    return 1;
}

void khr_mods_sound_mix(float *l, float *r, int samples, unsigned int rate)
{
    int i, k, low = 0;
    for (i = 0; i < VOICES; i++) {
        Voice *v = &voices[i];
        const Sound *s;
        uint32_t step, whole, read = 0, written = 0;
        int at_end = 0;
        float slide;
        if (v->sound < 0 || v->over || v->paused)
            continue;
        s = GET(sounds)[v->sound];
        if (!s->kept && GET(v->have) != v->want)
            continue; /* not read yet */
        if (!s->kept) { /* as they are for these samples: the thread's end before its last frames, those before the ring */
            at_end = GET(v->at_end);
            written = GET(v->written);
            read = v->read;
            if (GET(v->passes)) {
                const uint32_t end = GET(v->end);
                if ((int32_t)(read - end) >= 0) {
                    v->past = 1;
                } else if (!v->playing && !s->loop_end && !v->past) { /* its original is over: not into the next round */
                    written = end;
                    at_end = 1;
                }
            }
        }
        whole = s->rate / rate;
        step = (uint32_t)(((uint64_t)(s->rate % rate) << 32) / rate);
        slide = (v->gain - v->now) / (float)samples;
        for (k = 0; k < samples; k++) {
            const float t = (float)(v->fraction >> 8) * (1.0f / 16777216.0f);
            const float g = v->now * (1.0f / 32768.0f);
            const int16_t *a, *b;
            const uint32_t before = v->fraction;
            uint32_t on;
            if (s->kept) {
                const uint32_t end = s->loop_end ? s->loop_end : s->frames;
                uint32_t next = v->frame + 1;
                if (v->frame >= end) {
                    v->over = 1;
                    break;
                }
                if (next >= end)
                    next = s->loop_end ? s->loop_start : v->frame;
                a = s->kept + v->frame * (uint32_t)s->channels;
                b = s->kept + next * (uint32_t)s->channels;
            } else {
                if (written - read < 2 + whole) {
                    if (at_end)
                        v->over = 1;
                    break; /* the thread is late: silence for a moment */
                }
                a = v->ring[read & (RING - 1)];
                b = v->ring[(read + 1) & (RING - 1)];
            }
            v->now += slide;
            l[k] += ((float)a[0] + (float)(b[0] - a[0]) * t) * g;
            if (s->kept && s->channels == 1)
                r[k] += ((float)a[0] + (float)(b[0] - a[0]) * t) * g;
            else
                r[k] += ((float)a[1] + (float)(b[1] - a[1]) * t) * g;
            v->fraction += step;
            on = whole + (v->fraction < before);
            if (s->kept) {
                v->frame += on;
                if (s->loop_end && v->frame >= s->loop_end)
                    v->frame = s->loop_start + (v->frame - s->loop_end) % (s->loop_end - s->loop_start);
            } else {
                read += on;
            }
        }
        if (!s->kept)
            PUT(v->read, read); /* the frames were read before: their places are given back */
        if (!s->kept && !at_end && written - read < RING / 2)
            low = 1;
    }
    if (low)
        ask();
}

/* --- which mods are on --- */

/* A mod's sounds join the list, the first time it is on. */
static void add_mod(Mod *m)
{
    int i;
    for (i = 0; i < m->file_count; i++) {
        const ModFile *f = &m->files[i];
        const char *in = mods_in(f, "sounds"), *dot, *slash;
        Sound *s;
        uint32_t sub = 0;
        if (!in)
            continue;
        dot = strrchr(in, '.');
        if (!dot || (strcasecmp(dot, ".wav") && strcasecmp(dot, ".ogg"))) {
            mods_log(f, "a sound is a .wav or an .ogg file: not used");
            continue;
        }
        if (!(s = calloc(1, sizeof *s)))
            return;
        s->file = f;
        s->ogg = !strcasecmp(dot, ".ogg");
        s->number = -1;
        if (!strncasecmp(in, "seq/", 4)) {
            s->kind = KHR_MODS_SEQ;
            s->number = name_number(mods_u32(symbols + 0x08), 4, in + 4, (size_t)(dot - in - 4), NULL);
        } else if (!strncasecmp(in, "strm/", 5)) {
            s->kind = KHR_MODS_STRM;
            s->number = name_number(mods_u32(symbols + 0x24), 4, in + 5, (size_t)(dot - in - 5), NULL);
        } else if (!strncasecmp(in, "seqarc/", 7) && (slash = strchr(in + 7, '/')) != NULL && slash < dot) {
            s->kind = KHR_MODS_SEQARC;
            s->number = name_number(mods_u32(symbols + 0x0c), 8, in + 7, (size_t)(slash - in - 7), &sub);
            if (s->number >= 0 && (s->entry = name_number(sub, 4, slash + 1, (size_t)(dot - slash - 1), NULL)) < 0)
                s->number = -1;
        }
        if (s->number < 0) {
            mods_log(f, "the game has no sound with that name (tools/mods.py dump lists them): not used");
            free(s);
            continue;
        }
        if (sound_count == sound_room) {
            const int room = sound_room ? sound_room * 2 : 64;
            Sound **grown = calloc((size_t)room, sizeof *grown);
            if (!grown) {
                free(s);
                return;
            }
            if (sound_count)
                memcpy(grown, sounds, (size_t)sound_count * sizeof *grown);
            PUT(sounds, grown); /* (the old list is not freed: a thread may be reading it) */
            sound_room = room;
        }
        s->wanted = 1;
        sounds[sound_count] = s;
        PUT(sound_count, sound_count + 1);
    }
}

void mods_sound_update(KhrRomRead read, unsigned int size)
{
    static int set_up;
    Index *next, *old;
    int i, k, n = 0;
    if (!set_up)
        for (i = 0; i < VOICES; i++) {
            voices[i].sound = -1;
            voices[i].at_end = 1;
        }
    set_up = 1;
    for (i = 0; i < mods_count; i++) {
        Mod *m = mods_list[i];
        if (!mods_used(m) || !(m->kinds & MODS_SOUNDS & ~m->listed))
            continue;
        if (!symbols && !read_symbols(read, size)) {
            fprintf(stderr, "khrevita: mods: the game's sound archive cannot be read: no sounds are replaced\n");
            return;
        }
        m->listed |= MODS_SOUNDS;
        add_mod(m);
    }
    free(symbols);
    symbols = NULL;
    if (!sound_count || !(next = malloc(sizeof *next + (size_t)sound_count * sizeof next->n[0])))
        return;
    for (i = 0; i < sound_count; i++) {
        PUT(sounds[i]->wanted, mods_used(sounds[i]->file->mod));
        if (sounds[i]->wanted)
            next->n[n++] = i;
    }
    qsort(next->n, (size_t)n, sizeof next->n[0], by_number);
    for (i = k = 0; i < n; i++) { /* of the same sound's the last stays */
        const Sound *a = k ? sounds[next->n[k - 1]] : NULL, *b = sounds[next->n[i]];
        if (a && a->kind == b->kind && a->number == b->number && a->entry == b->entry) {
            mods_log(b->file, "is used instead of [%s]'s", a->file->mod->folder);
            k--;
        }
        next->n[k++] = next->n[i];
    }
    next->count = k;
    if (!threaded)
        threaded = mods_threads() && begin_thread();
    if (!threaded)
        for (i = 0; i < sound_count; i++)
            if (sounds[i]->state == 0 && sounds[i]->wanted)
                look_at(sounds[i]);
    fprintf(stderr, "khrevita: mods: %d sounds\n", next->count);
    old = __atomic_exchange_n(&index_next, next, __ATOMIC_ACQ_REL);
    free(old); /* one the mixing side never took */
    for (next = __atomic_exchange_n(&index_done, NULL, __ATOMIC_ACQ_REL); next; next = old) {
        old = next->under;
        free(next);
    }
    PUT(khr_mods_sound, 1); /* from now on: what plays must end when its mod is switched off */
    if (threaded)
        ask(); /* the new files are looked at */
}
