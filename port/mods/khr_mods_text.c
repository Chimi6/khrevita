/* The game's text as lines a person can edit (docs/mods.md "Text"): text/<file>[#<entry>].txt, `key = text`
 * lines for the texts to change, the others stay. Reads the four ways Re:coded keeps text and puts the
 * edited lines in:
 *   - lists (ui/.../ *.s.z, ttl, wxc, cnt, ui/btl/str_*.p2): a count, then each text's size and UTF-16;
 *   - the names of things (db/<language>.p2): UTF-16 texts one after the other, or an offset table;
 *   - event scripts (ev/EV_W*.p2, ev/2D/EV_W*.p2): UTF-8 in the script's pool, found through tables of one
 *     offset a language (ja en fr de it es -) that a command's operand (kind 0x40) names;
 *   - subtitles (mv/MV.p2, mi/mi/ *): the text command (0x0103) of a script, one block of commands a language.
 * What shows a text copies it into buffers of 32, 64 or 256 characters, unchecked, some a line at a time: Limits below
 * keep a new text within what the file's own texts show to fit. tools/modkit/text.py
 * is the same in Python and makes the .txt files. Our own code. */
#include "mods_int.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- the .txt files --- */

static int hex(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* One UTF-8 character; 0xfffd when it is none. */
static uint32_t character(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    int more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : -1;
    if (more < 0) {
        *s = (const char *)p;
        return 0xfffd;
    }
    if (more)
        c &= 0x3fu >> more;
    while (more--) {
        if ((*p & 0xc0) != 0x80) {
            *s = (const char *)p;
            return 0xfffd;
        }
        c = c << 6 | (*p++ & 0x3fu);
    }
    *s = (const char *)p;
    return c;
}

void mods_text_read(TextEdits *edits, const ModFile *f)
{
    uint32_t size;
    char *all, *line, *next;
    int n = 0;
    if (f->size > 4u * 1024 * 1024) {
        mods_log(f, "is larger than 4 MiB: not used");
        return;
    }
    if (!(all = (char *)mods_load(f, &size)))
        return;
    for (line = all; line && *line; line = next) {
        char *eq, *key, *end;
        const char *p;
        TextEdit *e;
        uint32_t *text, count = 0;
        const char *wrong = NULL;
        n++;
        if ((next = strchr(line, '\n')) != NULL)
            *next++ = 0;
        if (n == 1 && !strncmp(line, "\xef\xbb\xbf", 3))
            line += 3;
        end = line + strlen(line);
        if (end > line && end[-1] == '\r')
            *--end = 0;
        key = line + strspn(line, " \t");
        if (!*key || *key == '#')
            continue;
        if (!(eq = strchr(key, '='))) {
            mods_log(f, "line %d has no '=': passed over", n);
            continue;
        }
        p = eq + 1;
        if (*p == ' ')
            p++;
        while (eq > key && (eq[-1] == ' ' || eq[-1] == '\t'))
            eq--;
        *eq = 0;
        if (!(text = malloc((strlen(p) + 1) * sizeof *text)))
            break;
        while (*p && !wrong) {
            if (*p == '\\' && p[1]) {
                p++;
                if (*p != 'n' && *p != '\\' && *p != '{')
                    wrong = "after '\\' there may be n, \\ or {";
                text[count++] = *p == 'n' ? '\n' : (uint32_t)(unsigned char)*p;
                p++;
            } else if (*p == '{') {
                uint32_t v = 0;
                int d = 0;
                for (p++; hex(*p) >= 0 && d < 5; d++)
                    v = v << 4 | (uint32_t)hex(*p++);
                if (*p != '}' || d < 1 || d > 4 || v == 0)
                    wrong = "{...} holds a code of the game: one to four hexadecimal digits, not 0 (write \\{ for a brace)";
                else
                    p++;
                text[count++] = v | TEXT_RAW;
            } else {
                text[count] = character(&p);
                if (text[count] == 0xfffd)
                    wrong = "is not UTF-8 (save the file as UTF-8)";
                else if (text[count] > 0xffff || text[count] < 0x20)
                    wrong = "has a character the game has no picture for";
                count++;
            }
        }
        if (wrong) {
            mods_log(f, "line %d %s: the original text is used", n, wrong);
            free(text);
            continue;
        }
        if (edits->count == edits->room) {
            const int room = edits->room ? edits->room * 2 : 32;
            TextEdit *grown = realloc(edits->e, (size_t)room * sizeof *grown);
            if (!grown) {
                free(text);
                break;
            }
            edits->e = grown;
            edits->room = room;
        }
        e = &edits->e[edits->count];
        memset(e, 0, sizeof *e);
        e->key = strdup(key);
        e->text = text;
        e->size = count;
        e->file = f;
        e->line = n;
        if (e->key)
            edits->count++;
        else
            free(text);
    }
    free(all);
}

void mods_text_free(TextEdits *edits)
{
    int i;
    for (i = 0; i < edits->count; i++) {
        free(edits->e[i].key);
        free(edits->e[i].text);
    }
    free(edits->e);
    memset(edits, 0, sizeof *edits);
}

/* The last edit of a text (a later mod's), marked used; NULL: none. */
static TextEdit *edit_for(TextEdits *edits, const char *key)
{
    TextEdit *found = NULL;
    int i;
    for (i = 0; i < edits->count; i++)
        if (!strcasecmp(edits->e[i].key, key)) {
            if (found && found->file->mod != edits->e[i].file->mod)
                mods_log(edits->e[i].file, "\"%s\" is used instead of [%s]'s", key, mods_list[found->file->mod].folder);
            found = &edits->e[i];
            found->used = 1;
        }
    return found;
}

/* --- making the bytes --- */

typedef struct Out {
    uint8_t *p;
    uint32_t size, room;
    int failed;
} Out;

static void put(Out *o, const void *data, uint32_t n)
{
    if (o->size + n > o->room) {
        const uint32_t room = (o->size + n) * 2 + 256;
        uint8_t *grown = realloc(o->p, room);
        if (!grown) {
            o->failed = 1;
            return;
        }
        o->p = grown;
        o->room = room;
    }
    if (data)
        memcpy(o->p + o->size, data, n);
    else
        memset(o->p + o->size, 0, n);
    o->size += n;
}

/* A text's size in characters, and the most a file's texts have. */
typedef struct Limits {
    uint32_t length, line, lines; /* the whole, its longest line, how many lines */
} Limits;

static void more(Limits *all, Limits one)
{
    all->length = one.length > all->length ? one.length : all->length;
    all->line = one.line > all->line ? one.line : all->line;
    all->lines = one.lines > all->lines ? one.lines : all->lines;
}

static Limits size_of(const uint8_t *text, uint32_t units, int wide) /* wide: UTF-16, else UTF-8 */
{
    Limits m = {0, 0, 1};
    uint32_t i, line = 0;
    for (i = 0; i < units; i++) {
        const uint32_t c = wide ? mods_u16(text + i * 2) : text[i];
        if (!wide && (c & 0xc0) == 0x80)
            continue; /* within a character */
        m.length++;
        if (c == '\n') {
            m.lines++;
            line = 0;
        } else if (++line > m.line) {
            m.line = line;
        }
    }
    return m;
}

enum { SHORT = 31 }; /* a text up to this long may be a name or a title, shown from a buffer of 32 */

/* Whether the edit can stand for a text of `was`' size among a file's of `most`. */
static int fits(const TextEdit *e, Limits was, Limits most, int wide)
{
    Limits now = {e->size, 0, 1};
    uint32_t i, line = 0;
    const int is_short = was.length <= SHORT;
    const uint32_t length = is_short || most.length < SHORT ? SHORT : most.length;
    const uint32_t width = most.line < SHORT ? SHORT : most.line > 63 ? 63 : most.line;
    const uint32_t lines = is_short && wide ? was.lines : most.lines;
    for (i = 0; i < e->size; i++) {
        if (e->text[i] == '\n') {
            now.lines++;
            line = 0;
        } else if (++line > now.line) {
            now.line = line;
        }
    }
    if (now.length > length || now.lines > lines || now.line > (was.line > width ? was.line : width)) {
        mods_log(e->file, "line %d is too long (%u characters, %u in a line, %u lines; at most %u, %u, %u): the original text is used",
                 e->line, (unsigned)now.length, (unsigned)now.line, (unsigned)now.lines, (unsigned)length, (unsigned)width,
                 (unsigned)lines);
        return 0;
    }
    return 1;
}

/* The edit's text in UTF-16 with its end; 0 when it does not fit. */
static int put16(Out *o, const TextEdit *e, Limits was, Limits most)
{
    uint32_t i;
    if (!fits(e, was, most, 1))
        return 0;
    for (i = 0; i < e->size; i++) {
        uint8_t u[2];
        mods_put16(u, e->text[i] & 0xffff);
        put(o, u, 2);
    }
    put(o, NULL, 2);
    return 1;
}

/* The same in UTF-8. */
static uint32_t script_end; /* a script's largest size (KHR_MODS_SCRIPT_MORE) */
static int put8(Out *o, const TextEdit *e, Limits was, Limits most)
{
    uint32_t i, bytes = 0;
    uint8_t *b = malloc(e->size * 3 + 1);
    int ok;
    if (!b)
        return 0;
    for (i = 0; i < e->size; i++) {
        const uint32_t c = e->text[i] & 0xffff;
        if ((e->text[i] & TEXT_RAW ? c < 0x100 : c < 0x80)) {
            b[bytes++] = (uint8_t)c;
        } else if (c < 0x800) {
            b[bytes++] = (uint8_t)(0xc0 | c >> 6);
            b[bytes++] = (uint8_t)(0x80 | (c & 63));
        } else {
            b[bytes++] = (uint8_t)(0xe0 | c >> 12);
            b[bytes++] = (uint8_t)(0x80 | (c >> 6 & 63));
            b[bytes++] = (uint8_t)(0x80 | (c & 63));
        }
    }
    b[bytes] = 0;
    ok = fits(e, was, most, 0);
    if (ok && o->size + bytes + 40 > script_end) {
        mods_log(e->file, "line %d: too much new text for one script (16 KiB more than the original): the original text is used", e->line);
        ok = 0;
    }
    if (ok)
        put(o, b, bytes + 1);
    free(b);
    return ok;
}

/* The end of a UTF-16 text (past its 0), 0 when it runs out of the data. */
static uint32_t end16(const uint8_t *in, uint32_t size, uint32_t at)
{
    for (; at + 2 <= size; at += 2)
        if (!in[at] && !in[at + 1])
            return at + 2;
    return 0;
}

/* --- lists --- */

static int is_list(const uint8_t *in, uint32_t size)
{
    uint32_t n, i, at = 8;
    if (size < 12 || mods_u32(in) != 8 || (n = mods_u32(in + 4)) == 0 || n > 20000)
        return 0;
    for (i = 0; i < n; i++) {
        uint32_t s;
        if (at + 4 > size || (s = mods_u32(in + at)) < 6 || s > size - at || (s & 1) || in[at + s - 1] || in[at + s - 2])
            return 0;
        at += s;
    }
    return at == size;
}

static void list(Out *o, const uint8_t *in, TextEdits *edits)
{
    const uint32_t n = mods_u32(in + 4);
    uint32_t i, at;
    Limits most = {0, 0, 1};
    for (i = 0, at = 8; i < n; i++, at += mods_u32(in + at))
        more(&most, size_of(in + at + 4, (mods_u32(in + at) - 6) / 2, 1));
    put(o, in, 8);
    for (i = 0, at = 8; i < n; i++, at += mods_u32(in + at)) {
        char key[16];
        const TextEdit *e;
        const uint32_t start = o->size;
        snprintf(key, sizeof key, "%u", (unsigned)i);
        if ((e = edit_for(edits, key)) != NULL) {
            put(o, NULL, 4);
            if (put16(o, e, size_of(in + at + 4, (mods_u32(in + at) - 6) / 2, 1), most) && !o->failed) {
                mods_put32(o->p + start, o->size - start);
                continue;
            }
            o->size = start;
        }
        put(o, in + at, mods_u32(in + at));
    }
}

/* --- the names of things --- */

/* Texts one after the other from `at` to `end`. */
static int row(Out *o, const uint8_t *in, uint32_t at, uint32_t end, const char *prefix, TextEdits *edits)
{
    uint32_t p, next, i;
    Limits most = {0, 0, 1};
    for (p = at; p < end; p = next) {
        if (!(next = end16(in, end, p)))
            break; /* bytes after the last text */
        more(&most, size_of(in + p, (next - p) / 2 - 1, 1));
    }
    for (p = at, i = 0; p < end; p = next, i++) {
        char key[32];
        const TextEdit *e;
        const uint32_t start = o->size;
        if (!(next = end16(in, end, p)))
            next = end;
        snprintf(key, sizeof key, "%s%u", prefix, (unsigned)i);
        if ((e = edit_for(edits, key)) != NULL && put16(o, e, size_of(in + p, (next - p) / 2 - 1, 1), most))
            continue;
        o->size = start;
        put(o, in + p, next - p);
    }
    return 1;
}

/* An offset table, then the texts: a changed one goes to the end. */
static int offsets(Out *o, const uint8_t *in, uint32_t size, TextEdits *edits)
{
    const uint32_t n = size >= 4 ? mods_u32(in) / 4 : 0;
    uint32_t i;
    Limits most = {0, 0, 1};
    if (!n || n * 4 > size)
        return 0;
    for (i = 0; i < n; i++) {
        const uint32_t at = mods_u32(in + i * 4), end = at < size && !(at & 1) ? end16(in, size, at) : 0;
        if (!end)
            return 0;
        more(&most, size_of(in + at, (end - at) / 2 - 1, 1));
    }
    put(o, in, size);
    if (o->size & 1)
        put(o, NULL, 1);
    for (i = 0; i < n; i++) {
        char key[16];
        const TextEdit *e;
        const uint32_t start = o->size;
        snprintf(key, sizeof key, "%u", (unsigned)i);
        if ((e = edit_for(edits, key)) != NULL && put16(o, e, size_of(in + mods_u32(in + i * 4), (end16(in, size, mods_u32(in + i * 4)) - mods_u32(in + i * 4)) / 2 - 1, 1), most) && !o->failed)
            mods_put32(o->p + i * 4, start);
        else
            o->size = start;
    }
    return 1;
}

static int is_names(const char *name)
{
    /* db/en.p2 ... (db/db.p2 holds the numbers) */
    return !strncasecmp(name, "db/", 3) && strlen(name) == 8 && !strcasecmp(name + 5, ".p2") && strncasecmp(name, "db/db", 5);
}

static int name_tables(Out *o, int entry, const uint8_t *in, uint32_t size, TextEdits *edits)
{
    if (entry == 0 || entry == 1) { /* the names, then the descriptions, whose start is the first word */
        const uint32_t second = size >= 4 ? mods_u32(in) : 0;
        if (second < 4 || second > size || (second & 1))
            return 0;
        put(o, in, 4);
        row(o, in, 4, second, "name.", edits);
        if (o->failed)
            return 0;
        mods_put32(o->p, o->size);
        return row(o, in, second, size, "about.", edits);
    }
    if (entry == 2 || entry == 7) {
        if (size < 0x28)
            return 0;
        put(o, in, 0x28);
        return row(o, in, 0x28, size, "", edits);
    }
    return offsets(o, in, size, edits);
}

/* --- scripts --- */

static const char *const languages[7] = {"ja", "en", "fr", "de", "it", "es", "xx"};

static uint32_t length8(const uint8_t *pool, uint32_t size, uint32_t at)
{
    const uint8_t *end = at < size ? memchr(pool + at, 0, size - at) : NULL;
    return end ? (uint32_t)(end - (pool + at)) : 0xffffffff;
}

/* Goes through a script's commands, once to look (o NULL: the count of its texts, their sizes in *most), once
 * to change. `at` is where the script starts in o. */
static int script(Out *o, uint32_t at, const uint8_t *in, uint32_t size, TextEdits *edits, Limits *most)
{
    const uint32_t code = size >= 8 ? mods_u32(in) : 0;
    const uint8_t *pool = in + code;
    const uint32_t pool_size = size - code;
    uint32_t p, i, block_end = 0, *seen = NULL;
    int texts = 0, tables = 0, language = -1, said[7] = {0}, room = 0;
    if (code < 8 || code > size || (code & 3))
        return 0;
    for (p = 4; p < code;) { /* every command within the code? */
        const uint32_t n = mods_u16(in + p + 2);
        if (n == 0 || n * 4 > code - p)
            return 0;
        p += n * 4;
    }
    for (p = 4; p < code; p += mods_u16(in + p + 2) * 4) {
        const uint32_t op = mods_u16(in + p), n = mods_u16(in + p + 2);
        if (p >= block_end)
            language = -1;
        if (op == 0x0500 && n == 3) { /* a condition's place, the end of what it holds: is it "the language is N"? */
            const uint32_t c = mods_u32(in + p + 4);
            if (pool_size >= 24 && c <= pool_size - 24 && mods_u32(pool + c) == 0x00040000 && mods_u32(pool + c + 4) == 0x1a020000 &&
                mods_u32(pool + c + 8) == 3 && mods_u32(pool + c + 12) == 1 && mods_u32(pool + c + 16) - 1u < 5u) {
                language = (int)mods_u32(pool + c + 16);
                block_end = mods_u32(in + p + 8);
            }
            continue;
        }
        if (op == 0x0103 && n == 3 && mods_u32(in + p + 4) == 2) { /* a subtitle */
            const uint32_t text = mods_u32(in + p + 8), len = length8(pool, pool_size, text);
            const int l = language < 0 ? 6 : language;
            char key[24];
            if (len == 0xffffffff)
                continue;
            snprintf(key, sizeof key, "s%d.%s", said[l]++, languages[l]);
            texts++;
            more(most, size_of(pool + text, len, 0));
            if (o) {
                const TextEdit *e = edit_for(edits, key);
                const uint32_t start = o->size;
                if (e && put8(o, e, size_of(pool + text, len, 0), *most) && !o->failed) {
                    mods_put32(o->p + at + p + 8, start - at - code);
                    put(o, NULL, (4 - (o->size - at) % 4) % 4);
                } else {
                    o->size = start;
                }
            }
            continue;
        }
        for (i = 4; i + 8 <= n * 4; i += 8) { /* operands: a kind and a value */
            uint32_t t, c, any = 0;
            int k;
            if (mods_u32(in + p + i) != 0x40)
                continue;
            t = mods_u32(in + p + i + 4);
            if ((t & 3) || pool_size < 28 || t > pool_size - 28)
                continue;
            for (c = 0; c < 7; c++) {
                const uint32_t text = mods_u32(pool + t + c * 4);
                if (text == 0xffffffff)
                    continue;
                if (text >= pool_size || (text && pool[text - 1]) || length8(pool, pool_size, text) == 0xffffffff)
                    break;
                any = 1;
            }
            if (c < 7 || !any)
                continue;
            for (k = 0; k < tables && seen[k] != t; k++)
                ;
            if (k < tables)
                continue;
            if (tables == room) {
                uint32_t *grown = realloc(seen, (size_t)(room = room ? room * 2 : 64) * sizeof *grown);
                if (!grown)
                    break;
                seen = grown;
            }
            seen[tables] = t;
            for (c = 0; c < 7; c++) {
                const uint32_t text = mods_u32(pool + t + c * 4);
                char key[24];
                if (text == 0xffffffff)
                    continue;
                texts++;
                more(most, size_of(pool + text, length8(pool, pool_size, text), 0));
                if (o) {
                    const TextEdit *e;
                    const uint32_t start = o->size;
                    snprintf(key, sizeof key, "%d.%s", tables, languages[c]);
                    e = edit_for(edits, key);
                    if (e && put8(o, e, size_of(pool + text, length8(pool, pool_size, text), 0), *most) && !o->failed) {
                        mods_put32(o->p + at + code + t + c * 4, start - at - code);
                        put(o, NULL, (4 - (o->size - at) % 4) % 4);
                    } else {
                        o->size = start;
                    }
                }
            }
            tables++;
        }
    }
    free(seen);
    return texts;
}

/* The script in a file: the file itself, or a member of a "CAKP" container (a table of places and sizes). Returns the
 * places of the member's own offset and size words, 0 for the file itself. */
static int find_script(const uint8_t *in, uint32_t size, uint32_t *at, uint32_t *length, uint32_t *words)
{
    uint32_t table, n, i;
    Limits most = {0, 0, 1};
    *words = 0;
    if (size >= 0x40 && !memcmp(in, "CAKP", 4)) {
        table = mods_u32(in + 12);
        if (table > size - 4 || (n = mods_u32(in + table)) > 512 || n * 8 + 4 > size - table)
            return 0;
        for (i = 0; i < n; i++) {
            const uint32_t a = mods_u32(in + table + 4 + i * 4), s = mods_u32(in + table + 4 + (n + i) * 4);
            if (a < size && s <= size - a && !(a & 3) && script(NULL, 0, in + a, s, NULL, &most) > 0) {
                *at = a;
                *length = s;
                words[0] = table + 4 + i * 4;
                words[1] = table + 4 + (n + i) * 4;
                return 1;
            }
        }
        return 0;
    }
    *at = 0;
    *length = size;
    return script(NULL, 0, in, size, NULL, &most) > 0;
}

int mods_has_scripts(const char *name)
{
    return !strncasecmp(name, "ev/EV_", 6) || !strncasecmp(name, "ev/2D/EV_", 9) || !strncasecmp(name, "mv/MV.", 6) ||
           !strncasecmp(name, "mi/mi/", 6);
}

uint8_t *mods_text_apply(const char *name, int entry, const uint8_t *in, uint32_t size, TextEdits *edits, uint32_t *out_size)
{
    Out o = {0};
    uint32_t at, length, words[2];
    Limits most = {0, 0, 1};
    int i, ok = 1;
    script_end = size + KHR_MODS_SCRIPT_MORE;
    if (is_names(name) && entry >= 0) {
        ok = name_tables(&o, entry, in, size, edits);
    } else if (is_list(in, size)) {
        list(&o, in, edits);
    } else if (mods_has_scripts(name) && find_script(in, size, &at, &length, words)) {
        script(NULL, 0, in + at, length, NULL, &most);
        put(&o, in, size);
        if (words[0]) { /* a member: the last grows where it is, of another a copy goes to the end */
            uint32_t to = at;
            if (at + length + 32 > size) {
                o.size = at + length;
            } else {
                put(&o, NULL, (32 - o.size % 32) % 32);
                to = o.size;
                put(&o, in + at, length);
            }
            put(&o, NULL, (4 - o.size % 4) % 4);
            if (!o.failed)
                script(&o, to, in + at, length, edits, &most);
            if (!o.failed) {
                mods_put32(o.p + words[0], to);
                mods_put32(o.p + words[1], o.size - to);
                put(&o, NULL, (32 - o.size % 32) % 32);
            }
        } else {
            put(&o, NULL, (4 - o.size % 4) % 4);
            script(&o, 0, in, size, edits, &most);
        }
    } else {
        ok = 0;
    }
    for (i = 0; i < edits->count; i++)
        if (!ok) {
            mods_log(edits->e[i].file, "%s holds no text that can be edited: not used", name);
            break;
        } else if (!edits->e[i].used) {
            mods_log(edits->e[i].file, "line %d: there is no text \"%s\": not used", edits->e[i].line, edits->e[i].key);
        }
    if (!ok || o.failed) {
        free(o.p);
        return NULL;
    }
    *out_size = o.size;
    return o.p;
}
