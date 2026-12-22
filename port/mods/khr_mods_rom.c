/* The game's files as the mods have them. The game reads everything by its place on the card: the file table
 * gives a file's place, a packed container's header ("P2") its entries' places after that. So a replaced file
 * gets a place past the card's end (VIRT and up), the file table is answered with that place, and a read there
 * is made up from pieces: a mod's file, a buffer in memory, or a part of the card. A container with replaced
 * entries keeps the card's data and gets a header of its own with the new entries after the old data. The game's
 * code is not changed, files may grow or shrink, and a read of the card itself costs nothing more
 * (docs/port/mods.md). Our own code. */
#include "mods_int.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define VIRT 0x20000000u /* past the largest card (256 MiB is 0x10000000) */
#define VIRT_END 0x7ff00000u
#define GROW (1024u * 1024u) /* how much larger than the original a file the game loads whole may be */
#define SECTOR 0x200u

int khr_mods_rom;

static KhrRomRead card;
static uint32_t card_size, fat_at, fat_size;
static uint8_t *fat; /* the file table as the game is to see it */
static uint32_t *fat_card; /* start, end: as the card has it */
static int file_count;
static char **names; /* by file id; NULL: an overlay */
static int *sorted, sorted_count;

/* --- the DS's LZ -------------------------------------------------------------------------------------- */

long mods_lz(const uint8_t *in, uint32_t size, uint8_t *out, uint32_t limit)
{
    uint32_t p = 4, n, o = 0;
    uint8_t window[0x1000]; /* what was made last, for a check without a buffer */
    int type;
    if (size < 5 || (in[0] != 0x10 && in[0] != 0x11))
        return -1;
    type = in[0];
    n = mods_u32(in) >> 8;
    if (n == 0) {
        if (size < 8)
            return -1;
        n = mods_u32(in + 4);
        p = 8;
    }
    if (n == 0 || n > 0x4000000)
        return -1;
    while (o < n) {
        int bit, flags;
        if (o >= limit)
            return (long)n;
        if (p >= size)
            return -1;
        flags = in[p++];
        for (bit = 0x80; bit && o < n; bit >>= 1) {
            uint32_t len, back;
            if (!(flags & bit)) {
                if (p >= size)
                    return -1;
                window[o & 0xfff] = in[p];
                if (out && o < limit)
                    out[o] = in[p];
                p++;
                o++;
                continue;
            }
            if (p + 2 > size)
                return -1;
            if (type == 0x10 || in[p] >> 4 > 1) {
                len = (uint32_t)(in[p] >> 4) + (type == 0x10 ? 3u : 1u);
            } else if (in[p] >> 4 == 0) {
                if (p + 3 > size)
                    return -1;
                len = ((in[p] & 15u) << 4 | in[p + 1] >> 4) + 0x11;
                p++;
            } else {
                if (p + 4 > size)
                    return -1;
                len = ((in[p] & 15u) << 12 | (uint32_t)in[p + 1] << 4 | in[p + 2] >> 4) + 0x111;
                p += 2;
            }
            back = ((in[p] & 15u) << 8 | in[p + 1]) + 1;
            p += 2;
            if (back > o || len > n - o)
                return -1;
            while (len--) {
                const uint8_t b = window[(o - back) & 0xfff];
                window[o & 0xfff] = b;
                if (out && o < limit)
                    out[o] = b;
                o++;
            }
        }
    }
    return (long)n;
}

/* --- where bytes come from ---------------------------------------------------------------------------- */

typedef struct Src {
    enum { CARD, FILE_, MEMORY } from;
    uint32_t at, size; /* CARD: the place; the bytes there are */
    const ModFile *file;
    const uint8_t *memory;
    int wrap; /* given to the game as an LZ stream of plain bytes only: the entry is marked compressed */
} Src;

/* The mod files read last stay open: the game reads compressed files 512 bytes at a time. */
#define OPEN 4
static struct {
    const ModFile *file;
    FILE *f;
    unsigned long used;
    uint32_t at;
} open_files[OPEN];

static void file_read(const ModFile *file, uint32_t at, uint8_t *dst, uint32_t size)
{
    static unsigned long turn;
    static int told;
    int i, slot = 0;
    size_t got = 0;
    for (i = 0; i < OPEN && open_files[i].file != file; i++)
        if (open_files[i].used < open_files[slot].used)
            slot = i;
    if (i == OPEN) {
        if (open_files[slot].f)
            fclose(open_files[slot].f);
        i = slot;
        open_files[i].file = file;
        open_files[i].f = mods_open(file);
        open_files[i].at = 0;
        if (open_files[i].f)
            setvbuf(open_files[i].f, NULL, _IOFBF, 32 * 1024);
    }
    open_files[i].used = ++turn;
    if (open_files[i].f && (open_files[i].at == at || fseek(open_files[i].f, (long)at, SEEK_SET) == 0))
        got = fread(dst, 1, size, open_files[i].f);
    open_files[i].at = at + (uint32_t)got;
    if (got < size) {
        memset(dst + got, 0, size - got);
        if (!told++)
            mods_log(file, "could not be read while the game runs (was it changed or deleted?)");
        if (open_files[i].f)
            fclose(open_files[i].f);
        open_files[i].f = NULL;
        open_files[i].file = NULL;
    }
}

static void plain_read(const Src *s, uint32_t at, uint8_t *dst, uint32_t size)
{
    if (s->from == CARD)
        card(dst, s->at + at, size);
    else if (s->from == MEMORY)
        memcpy(dst, s->memory + at, size);
    else
        file_read(s->file, at, dst, size);
}

static uint32_t src_size(const Src *s)
{
    return s->wrap ? 4 + (s->size >= 0x1000000 ? 4u : 0u) + s->size + (s->size + 7) / 8 : s->size;
}

static void src_read(const Src *s, uint32_t at, uint8_t *dst, uint32_t size)
{
    const uint32_t head = s->size >= 0x1000000 ? 8 : 4;
    if (!s->wrap) {
        plain_read(s, at, dst, size);
        return;
    }
    while (size && at < head) { /* 0x11, the size */
        const uint32_t w = at < 4 ? 0x11u | (head == 4 ? s->size << 8 : 0) : s->size;
        *dst++ = (uint8_t)(w >> 8 * (at & 3));
        at++;
        size--;
    }
    while (size) { /* groups of a zero flag byte and eight plain ones */
        const uint32_t group = (at - head) / 9, in = (at - head) % 9;
        if (in == 0) {
            *dst++ = 0;
            at++;
            size--;
        } else {
            const uint32_t n = 9 - in < size ? 9 - in : size;
            plain_read(s, group * 8 + in - 1, dst, n);
            dst += n;
            at += n;
            size -= n;
        }
    }
}

/* --- the made-up part of the card ---------------------------------------------------------------------- */

typedef struct Piece {
    uint32_t at, size, from; /* `size` bytes at `at` are the source's from `from` on */
    Src src;
} Piece;
static Piece *pieces;
static int piece_count, piece_room;
static uint32_t virt_end = VIRT;

static int piece(uint32_t at, uint32_t from, uint32_t size, const Src *src)
{
    if (piece_count == piece_room) {
        const int room = piece_room ? piece_room * 2 : 128;
        Piece *grown = realloc(pieces, (size_t)room * sizeof *grown);
        if (!grown)
            return 0;
        pieces = grown;
        piece_room = room;
    }
    pieces[piece_count].at = at;
    pieces[piece_count].from = from;
    pieces[piece_count].size = size;
    pieces[piece_count++].src = *src;
    return 1;
}

int khr_mods_rom_read(void *dst, unsigned int offset, unsigned int length)
{
    uint8_t *out = dst;
    if (offset >= VIRT) {
        int lo = 0, hi = piece_count;
        memset(out, 0xff, length);
        while (lo < hi) { /* the first piece that ends after `offset` */
            const int mid = (lo + hi) / 2;
            if (pieces[mid].at + pieces[mid].size <= offset)
                lo = mid + 1;
            else
                hi = mid;
        }
        for (; lo < piece_count && pieces[lo].at < offset + length; lo++) {
            const Piece *p = &pieces[lo];
            const uint32_t a = p->at > offset ? p->at : offset;
            const uint32_t b = p->at + p->size < offset + length ? p->at + p->size : offset + length;
            src_read(&p->src, p->from + (a - p->at), out + (a - offset), b - a);
        }
        return 1;
    }
    if (offset < fat_at + fat_size && offset + length > fat_at) { /* the file table */
        const uint32_t a = offset > fat_at ? offset : fat_at;
        const uint32_t b = offset + length < fat_at + fat_size ? offset + length : fat_at + fat_size;
        card(dst, offset, length);
        memcpy(out + (a - offset), fat + (a - fat_at), b - a);
        return 1;
    }
    return 0;
}

/* --- the card's files ---------------------------------------------------------------------------------- */

static int by_name(const void *a, const void *b)
{
    return strcasecmp(names[*(const int *)a], names[*(const int *)b]);
}

static void folder(const uint8_t *fnt, uint32_t size, uint32_t id, const char *before, int depth)
{
    const uint32_t e = (id & 0xfff) * 8;
    uint32_t p, file;
    if (depth > 16 || e + 8 > size)
        return;
    p = mods_u32(fnt + e);
    file = mods_u16(fnt + e + 4);
    while (p < size && fnt[p]) {
        const uint32_t n = fnt[p] & 0x7f;
        char path[256];
        if (p + 1 + n + (fnt[p] & 0x80 ? 2u : 0u) > size)
            return;
        snprintf(path, sizeof path, "%s%.*s", before, (int)n, (const char *)fnt + p + 1);
        if (fnt[p] & 0x80) {
            strncat(path, "/", sizeof path - strlen(path) - 1);
            folder(fnt, size, mods_u16(fnt + p + 1 + n), path, depth + 1);
            p += n + 3;
        } else {
            if ((int)file < file_count && !names[file])
                names[file] = strdup(path);
            file++;
            p += n + 1;
        }
    }
}

static int read_tables(void)
{
    static int done;
    uint8_t head[16], *fnt;
    uint32_t fnt_at, fnt_size;
    int i;
    if (done)
        return sorted_count > 0;
    done = 1;
    card(head, 0x40, sizeof head);
    fnt_at = mods_u32(head);
    fnt_size = mods_u32(head + 4);
    fat_at = mods_u32(head + 8);
    fat_size = mods_u32(head + 12);
    if (!card_size || fnt_size > 0x100000 || fat_size > 0x80000 || fnt_at > card_size - fnt_size || fat_at > card_size - fat_size)
        return 0;
    file_count = (int)(fat_size / 8);
    fnt = malloc(fnt_size + 1);
    fat = malloc(fat_size + 1);
    fat_card = malloc(fat_size + 1);
    names = calloc((size_t)file_count + 1, sizeof *names);
    sorted = calloc((size_t)file_count + 1, sizeof *sorted);
    if (!fnt || !fat || !fat_card || !names || !sorted)
        return 0;
    card(fnt, fnt_at, fnt_size);
    card(fat, fat_at, fat_size);
    for (i = 0; i < file_count * 2; i++)
        fat_card[i] = mods_u32(fat + i * 4);
    folder(fnt, fnt_size, 0xf000, "", 0);
    free(fnt);
    for (i = 0; i < file_count; i++)
        if (names[i])
            sorted[sorted_count++] = i;
    qsort(sorted, (size_t)sorted_count, sizeof *sorted, by_name);
    return sorted_count > 0;
}

static int find(const char *name)
{
    int lo = 0, hi = sorted_count;
    while (lo < hi) {
        const int mid = (lo + hi) / 2, c = strcasecmp(names[sorted[mid]], name);
        if (c == 0)
            return sorted[mid];
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return -1;
}

int mods_card_file(KhrRomRead read, unsigned int size, const char *name, uint32_t *at, uint32_t *length)
{
    int i;
    card = read;
    card_size = size;
    if (!read_tables() || (i = find(name)) < 0)
        return 0;
    *at = fat_card[i * 2];
    *length = fat_card[i * 2 + 1] - *at;
    return 1;
}

static int ends(const char *name, const char *end)
{
    const size_t n = strlen(name), e = strlen(end);
    return n > e && strcasecmp(name + n - e, end) == 0;
}

/* --- what mods replace --------------------------------------------------------------------------------- */

/* One entry of a container, or a whole file (entry -1). */
typedef struct Target {
    int file, entry;
    const ModFile *by; /* the mod's file that replaces it whole; NULL: only text or pictures in it change */
    int next; /* while they are gathered: the next in its hash slot */
} Target;
#define SLOTS 4096
static Target *targets;
static int target_count, target_room;

/* "<name>[#<entry>[.<anything>]]" of the card; 0 and a line when there is no such file. */
static int target_name(const ModFile *f, const char *name, int *file, int *entry)
{
    char path[400], *hash;
    snprintf(path, sizeof path, "%s", name);
    *entry = -1;
    if ((hash = strrchr(path, '#')) != NULL) {
        char *end;
        const long n = strtol(hash + 1, &end, 10);
        if (end == hash + 1 || (*end && *end != '.') || n < 0 || n > 511) {
            mods_log(f, "after '#' there must be an entry's number: not used");
            return 0;
        }
        *hash = 0;
        *entry = (int)n;
    }
    if ((*file = find(path)) < 0) {
        mods_log(f, "the game has no file \"%s\": not used", path);
        return 0;
    }
    return 1;
}

static int by_target(const void *a, const void *b)
{
    const Target *x = a, *y = b;
    return x->file != y->file ? x->file - y->file : x->entry - y->entry;
}

static Target *target(int file, int entry, int make)
{
    static int in_order, slots[SLOTS]; /* by a hash, + 1; only while they are gathered */
    Target key;
    unsigned slot;
    int i;
    key.file = file;
    key.entry = entry;
    if (!make) {
        if (!in_order)
            qsort(targets, (size_t)target_count, sizeof *targets, by_target);
        in_order = 1;
        return target_count ? bsearch(&key, targets, (size_t)target_count, sizeof *targets, by_target) : NULL;
    }
    slot = (unsigned)(file * 521 + entry + 1) % SLOTS;
    for (i = slots[slot] - 1; i >= 0; i = targets[i].next)
        if (targets[i].file == file && targets[i].entry == entry)
            return &targets[i];
    if (target_count == target_room) {
        const int room = target_room ? target_room * 2 : 64;
        Target *grown = realloc(targets, (size_t)room * sizeof *grown);
        if (!grown)
            return NULL;
        targets = grown;
        target_room = room;
    }
    memset(&targets[target_count], 0, sizeof *targets);
    targets[target_count].file = file;
    targets[target_count].entry = entry;
    targets[target_count].next = slots[slot] - 1;
    slots[slot] = target_count + 1;
    return &targets[target_count++];
}

/* A container's header, from whatever the file is now. */
typedef struct Pack {
    int count, flags;
    uint32_t data; /* its data's start in the file */
    uint32_t head; /* its header's and tables' size */
    uint8_t *tables; /* the whole header (malloc) */
} Pack;

static uint32_t pack_sector(const Pack *p, int i) { return mods_u16(p->tables + 0x10 + i * 2); }
static uint8_t *pack_size(const Pack *p, int i) { return p->tables + 0x10 + (p->count + 1) / 2 * 4 + i * 4; }

static int pack_open(const Src *s, Pack *p)
{
    uint8_t head[16];
    int i;
    p->tables = NULL;
    if (s->size < 16 || s->wrap)
        return 0;
    plain_read(s, 0, head, 16);
    if (head[0] != 'P' || head[1] != '2')
        return 0;
    p->flags = (int)mods_u16(head + 2);
    p->count = p->flags & 0x1ff;
    p->data = mods_u32(head + 12);
    p->head = 0x10 + (uint32_t)((p->count + 1) / 2 * 4 + p->count * 4 + (p->flags & 0x8000 ? p->count * 8 : 0));
    if (p->head > s->size || p->data < p->head || p->data > s->size || !(p->tables = malloc(p->head)))
        return 0;
    plain_read(s, 0, p->tables, p->head);
    for (i = 0; i < p->count; i++) {
        const uint32_t at = p->data + pack_sector(p, i) * SECTOR, size = mods_u32(pack_size(p, i)) & 0x7fffffff;
        if (size && (at > s->size || size > s->size - at)) {
            free(p->tables);
            p->tables = NULL;
            return 0;
        }
    }
    return 1;
}

static Src card_file(int file)
{
    Src s;
    memset(&s, 0, sizeof s);
    s.from = CARD;
    s.at = fat_card[file * 2];
    s.size = fat_card[file * 2 + 1] - s.at;
    return s;
}

/* The first bytes of a source as the game sees them (decoded when `lz`); how many there are in all, -1: no valid stream. */
static long peek(const Src *s, int lz, uint8_t *out, uint32_t want)
{
    uint8_t raw[128];
    const uint32_t n = s->size < sizeof raw ? s->size : (uint32_t)sizeof raw;
    memset(out, 0, want);
    plain_read(s, 0, raw, n);
    if (!lz) {
        memcpy(out, raw, n < want ? n : want);
        return (long)s->size;
    }
    return mods_lz(raw, n, out, want);
}

static int known_magic(const uint8_t *m)
{
    static const char *const all[] = {"BTX0", "BMD0", "BCA0", "BTP0", "BTA0", "BMA0", "BVA0", "RGCN", "RLCN", "RCSN",
                                      "RECN", "RNAN", "RTFN", "KAPH", "CAKP", "D2KP", "SDAT", "MODS"};
    size_t i;
    for (i = 0; i < sizeof all / sizeof *all; i++)
        if (!memcmp(m, all[i], 4))
            return i < 13 ? 2 : 1; /* 2: with NITRO's header (its size and blocks) */
    return m[0] == 'P' && m[1] == '2' ? 3 : 0;
}

/* Whether a mod's file can stand in for the original: `was` its first bytes and size decoded, `is` the new one's.
 * What is inside a known format is not looked at further than its header. */
static int fits(const ModFile *f, const char *name, const uint8_t *was, long was_size, const uint8_t *is, long is_size)
{
    const int k = known_magic(was);
    const int streamed = k == 3 || ends(name, ".mods") || ends(name, ".sdat");
    if (is_size <= 0) {
        mods_log(f, "is empty: the original is used");
        return 0;
    }
    if (k && memcmp(was, is, k == 3 ? 2 : 4)) {
        mods_log(f, "is not the kind of file it replaces (that begins with \"%.*s\"): the original is used", k == 3 ? 2 : 4, was);
        return 0;
    }
    if (k == 2 && ((long)mods_u32(is + 8) > is_size || mods_u16(is + 12) != 16 || mods_u16(is + 14) == 0)) {
        mods_log(f, "is cut short or damaged (its header says %u bytes, it has %ld): the original is used", mods_u32(is + 8), is_size);
        return 0;
    }
    if (!k && is_size < was_size) {
        mods_log(f, "is %ld bytes, shorter than the original's %ld, which the game may read whole: the original is used", is_size, was_size);
        return 0;
    }
    if (mods_has_scripts(name) && (k == 0 || !memcmp(was, "CAKP", 4)) && is_size > was_size + (long)KHR_MODS_SCRIPT_MORE) {
        mods_log(f, "is %ld bytes, more than 16 KiB larger than the original's %ld, too much for a script: the original is used", is_size, was_size);
        return 0;
    }
    if (!streamed && is_size > was_size + (long)GROW) {
        mods_log(f, "is %ld bytes, more than 1 MiB larger than the original's %ld: the original is used", is_size, was_size);
        return 0;
    }
    return 1;
}

/* A mod's file in place of `was` (compressed when `lz`): makes its source, or says why not. */
static int take(const ModFile *f, const char *name, const Src *was, int lz, Src *out)
{
    uint8_t old[16], new[16];
    long old_size, new_size;
    memset(out, 0, sizeof *out);
    out->from = FILE_;
    out->file = f;
    out->size = f->size;
    old_size = was->size ? peek(was, lz, old, 16) : 0;
    if (old_size < 0)
        old_size = 0;
    if (!was->size)
        memset(old, 0, sizeof old);
    new_size = peek(out, 0, new, 16);
    if (lz) {
        /* the file as it is inside, or compressed already (a tool made for the DS writes that) */
        const int packed = (new[0] == 0x10 || new[0] == 0x11) && !(old[0] == 0x10 || old[0] == 0x11);
        uint8_t *all;
        uint32_t n;
        long size;
        out->wrap = 1;
        if (packed && (all = mods_load(f, &n)) != NULL) {
            if ((size = mods_lz(all, n, NULL, 0xffffffff)) > 0) {
                mods_lz(all, n, new, 16);
                new_size = size;
                out->wrap = 0;
            }
            free(all);
        }
    }
    return fits(f, name, old, old_size, new, new_size);
}

/* Text and pictures: what is in the entry now, decoded; the changed bytes become its source. */
static uint8_t *decoded(const Src *s, int lz, uint32_t *size)
{
    uint8_t *raw = malloc(s->size + 1u), *out = NULL;
    long n;
    if (!raw)
        return NULL;
    plain_read(s, 0, raw, s->size);
    if (!lz || s->wrap) {
        *size = s->size;
        return raw;
    }
    if ((n = mods_lz(raw, s->size, NULL, 0xffffffff)) > 0 && (out = malloc((size_t)n + 1)) != NULL) {
        mods_lz(raw, s->size, out, (uint32_t)n);
        *size = (uint32_t)n;
    }
    free(raw);
    return out;
}

typedef struct Change { /* a text or picture file, and what it is for */
    const ModFile *f;
    int file, entry, sheet; /* sheet -1: text */
} Change;
static Change *changes;
static int change_count;

/* The source with the mods' text and pictures in it; 0 when nothing changed. */
static int apply_changes(int file, int entry, const Src *now, int lz, Src *out)
{
    TextEdits edits = {0};
    uint8_t *data;
    uint32_t size = 0;
    int i, any = 0, changed = 0;
    for (i = 0; i < change_count; i++)
        any |= changes[i].file == file && changes[i].entry == entry;
    if (!any || !now->size || !(data = decoded(now, lz, &size)))
        return 0;
    for (i = 0; i < change_count; i++)
        if (changes[i].file == file && changes[i].entry == entry) {
            if (changes[i].sheet < 0)
                mods_text_read(&edits, changes[i].f);
            else
                changed |= mods_sheet_apply(data, size, changes[i].sheet, changes[i].f);
        }
    if (edits.count) {
        uint32_t n = 0;
        uint8_t *made = mods_text_apply(names[file], entry, data, size, &edits, &n);
        if (made) {
            free(data);
            data = made;
            size = n;
            changed = 1;
        }
    }
    mods_text_free(&edits);
    if (!changed) {
        free(data);
        return 0;
    }
    memset(out, 0, sizeof *out);
    out->from = MEMORY;
    out->memory = data;
    out->size = size;
    out->wrap = lz;
    return 1;
}

static uint32_t up(uint32_t v, uint32_t to)
{
    return (v + to - 1) / to * to;
}

static void place(int file, uint32_t size)
{
    mods_put32(fat + file * 8, virt_end);
    mods_put32(fat + file * 8 + 4, virt_end + size);
    virt_end += up(size, SECTOR) + SECTOR;
}

/* The files that a container's entries, or the file itself, are replaced in. */
static void make_file(int file, int first_target, int end_target)
{
    const int lz = ends(names[file], ".z");
    Src base = card_file(file), s;
    Target *t = target(file, -1, 0);
    int whole = 0, i, repacked = 0;
    Pack pack, was;
    uint32_t end;
    if (t && t->by && take(t->by, names[file], &base, lz, &s)) {
        int ok = 1;
        if (pack_open(&base, &was)) {
            if (!pack_open(&s, &pack)) {
                mods_log(t->by, "its table of entries is damaged: the original is used");
                ok = 0;
            } else if (pack.count < was.count || ((pack.flags ^ was.flags) & 0x8000)) {
                mods_log(t->by, "has %d entries, the original %d: the original is used", pack.count, was.count);
                ok = 0;
            }
            free(pack.tables);
            free(was.tables);
        }
        if (ok) {
            base = s;
            whole = 1;
        }
    }
    if (!pack_open(&base, &pack)) {
        if (apply_changes(file, -1, &base, lz, &s)) {
            base = s;
            whole = 1;
        }
        for (i = first_target; i < end_target; i++)
            if (targets[i].entry >= 0 && targets[i].by)
                mods_log(targets[i].by, "%s is no container, it has no entries: not used", names[file]);
        if (whole && src_size(&base) < VIRT_END - virt_end && piece(virt_end, 0, src_size(&base), &base))
            place(file, src_size(&base));
        return;
    }
    end = up(base.size, SECTOR);
    {
        const int first = piece_count;
        Src head;
        if (!piece(virt_end, 0, pack.head, &base) || !piece(virt_end + pack.head, pack.head, base.size - pack.head, &base))
            return;
        for (i = first_target; i < end_target; i++) {
            Src now, out;
            uint32_t size;
            int entry, packed, changed = 0;
            if (targets[i].entry < 0)
                continue;
            entry = targets[i].entry;
            if (entry >= pack.count) {
                if (targets[i].by)
                    mods_log(targets[i].by, "%s has entries 0 to %d: not used", names[file], pack.count - 1);
                continue;
            }
            size = mods_u32(pack_size(&pack, entry));
            packed = size >> 31 != 0;
            now = base;
            size &= 0x7fffffff;
            if (base.from == MEMORY)
                continue; /* (a container is never made in memory) */
            /* the entry as it is: a part of the card, or of the mod's whole container */
            if (base.from == CARD) {
                now.at = base.at + pack.data + pack_sector(&pack, entry) * SECTOR;
                now.size = size;
            } else if (size) { /* read into memory: a part of a mod's file has no source of its own */
                uint8_t *part = malloc(size);
                if (!part)
                    continue;
                plain_read(&base, pack.data + pack_sector(&pack, entry) * SECTOR, part, size);
                memset(&now, 0, sizeof now);
                now.from = MEMORY;
                now.memory = part;
                now.size = size;
            }
            if (targets[i].by && take(targets[i].by, names[file], &now, packed, &out)) {
                now = out;
                changed = 1;
            }
            if (apply_changes(file, entry, &now, packed, &out)) {
                now = out;
                changed = 1;
            }
            if (!changed)
                continue;
            if ((end - pack.data) / SECTOR > 0xffff || src_size(&now) > VIRT_END - virt_end - end) {
                fprintf(stderr, "khrevita: mods: %s has grown past 32 MiB: entry %d is the original\n", names[file], entry);
                continue;
            }
            if (!piece(virt_end + end, 0, src_size(&now), &now))
                continue;
            mods_put16(pack.tables + 0x10 + entry * 2, (end - pack.data) / SECTOR);
            mods_put32(pack_size(&pack, entry), src_size(&now) | (uint32_t)packed << 31);
            end += up(src_size(&now), SECTOR);
            repacked = 1;
        }
        if (!repacked) {
            piece_count = first;
            free(pack.tables);
            if (whole && src_size(&base) < VIRT_END - virt_end && piece(virt_end, 0, src_size(&base), &base))
                place(file, src_size(&base));
            return;
        }
        memset(&head, 0, sizeof head);
        head.from = MEMORY;
        head.memory = pack.tables;
        head.size = pack.head;
        pieces[first].src = head;
        place(file, end);
    }
}

/* "<file>[#<entry>]/chr/<n>.png" (khdays-port's names) */
static int sheet_name(const ModFile *f, const char *in, char *name, size_t size, int *n)
{
    const char *last = strrchr(in, '/'), *chr;
    char *end;
    if (!last || last - in < 5 || strncasecmp(last - 4, "/chr", 4) || !ends(in, ".png") ||
        (*n = (int)strtol(last + 1, &end, 10), end == last + 1 || strcasecmp(end, ".png") || *n < 0)) {
        mods_log(f, "a 2D picture goes in graphics/<file>#<entry>/chr/<number>.png: not used");
        return 0;
    }
    chr = last - 4;
    snprintf(name, size, "%.*s", (int)(chr - in), in);
    return 1;
}

void mods_rom_start(KhrRomRead read, unsigned int size)
{
    int i, k, files = 0, want = 0;
    card = read;
    card_size = size;
    for (i = 0; i < mods_file_count; i++)
        want += mods_in(&mods_files[i], "files") || mods_in(&mods_files[i], "text") || mods_in(&mods_files[i], "graphics");
    if (!want)
        return;
    if (!read_tables()) {
        fprintf(stderr, "khrevita: mods: the ROM's file table cannot be read: no files are replaced\n");
        return;
    }
    changes = calloc((size_t)want, sizeof *changes);
    for (i = 0; changes && i < mods_file_count; i++) {
        const ModFile *f = &mods_files[i];
        const char *in;
        char name[400];
        int file, entry, sheet = -1;
        Target *t;
        if ((in = mods_in(f, "files")) != NULL) {
            if (!target_name(f, in, &file, &entry) || !(t = target(file, entry, 1)))
                continue;
            if (t->by)
                mods_log(f, "is used instead of [%s]'s", mods_list[t->by->mod].folder);
            t->by = f;
            continue;
        }
        if ((in = mods_in(f, "text")) != NULL) {
            if (!ends(in, ".txt")) {
                mods_log(f, "a text file's name ends in .txt: not used");
                continue;
            }
            snprintf(name, sizeof name, "%.*s", (int)strlen(in) - 4, in);
        } else if ((in = mods_in(f, "graphics")) != NULL) {
            if (!sheet_name(f, in, name, sizeof name, &sheet))
                continue;
        } else {
            continue;
        }
        if (!target_name(f, name, &file, &entry) || !target(file, entry, 1))
            continue;
        changes[change_count].f = f;
        changes[change_count].file = file;
        changes[change_count].entry = entry;
        changes[change_count++].sheet = sheet;
    }
    if (target_count)
        target(0, 0, 0); /* sorted: a file's targets are together */
    for (i = 0; i < target_count; i = k) {
        const int before = piece_count;
        for (k = i; k < target_count && targets[k].file == targets[i].file; k++)
            ;
        make_file(targets[i].file, i, k);
        files += piece_count > before;
    }
    khr_mods_rom = files > 0;
    if (files)
        fprintf(stderr, "khrevita: mods: %d of the game's files are changed\n", files);
}
