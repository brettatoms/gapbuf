/* model.h - checks gapbuf against a plain byte array.
 *
 * model_run reads a byte string as a list of edits, applies each one to a
 * gapbuf and to the array, and compares every query. The unit tests feed it
 * random bytes and the fuzzer feeds it generated ones. It aborts on the first
 * difference.
 */
#ifndef GAPBUF_TEST_MODEL_H
#define GAPBUF_TEST_MODEL_H

#include "../gapbuf.h"
#include "../gapbuf_grapheme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
            abort();                                                           \
        }                                                                      \
    } while (0)

/* An allocator that can fail on request and that checks sizes and leaks. */
typedef struct {
    size_t live_blocks;
    size_t live_bytes;
    size_t calls;
    size_t fail_in; /* Fail the Nth call from now. 0 means never. */
} test_heap;

static void *heap_alloc(void *ctx, size_t size) {
    test_heap *h = ctx;
    h->calls++;
    if (h->fail_in > 0 && --h->fail_in == 0) return NULL;
    void *p = malloc(size);
    REQUIRE(p != NULL);
    memset(p, 0xAA, size);
    h->live_blocks++;
    h->live_bytes += size;
    return p;
}

static void heap_free(void *ctx, void *p, size_t size) {
    test_heap *h = ctx;
    REQUIRE(p != NULL);
    REQUIRE(h->live_blocks > 0 && h->live_bytes >= size);
    h->live_blocks--;
    h->live_bytes -= size;
    free(p);
}

static gapbuf_allocator heap_allocator(test_heap *h) {
    gapbuf_allocator a = {heap_alloc, heap_free, h};
    return a;
}

#define MODEL_MAX 2048

typedef struct {
    uint8_t text[MODEL_MAX];
    size_t len;
    uint64_t version;
} model;

static void model_replace(model *m, size_t start, size_t old_n,
                          const uint8_t *text, size_t n) {
    memmove(m->text + start + n, m->text + start + old_n,
            m->len - start - old_n);
    if (n > 0) memcpy(m->text + start, text, n);
    m->len = m->len - old_n + n;
    if (old_n > 0 || n > 0) m->version++;
}

/* Copy src to a block of exactly n bytes, so that AddressSanitizer reports a
 * read past the end. */
static uint8_t *exact_copy(const uint8_t *src, size_t n) {
    uint8_t *p = malloc(n > 0 ? n : 1);
    REQUIRE(p != NULL);
    if (n > 0) memcpy(p, src, n);
    return p;
}

static void check_text(const gapbuf *gb, const model *m, size_t max_gaps) {
    size_t len = m->len;
    REQUIRE(gapbuf_length(gb) == len);
    REQUIRE(gapbuf_version(gb) == m->version);

    uint8_t *out = malloc(len > 0 ? len : 1);
    REQUIRE(out != NULL);
    REQUIRE(gapbuf_copy(gb, 0, len, out) == GAPBUF_OK);
    REQUIRE(memcmp(out, m->text, len) == 0);
    size_t third = len / 3;
    REQUIRE(gapbuf_copy(gb, third, len - 2 * third, out) == GAPBUF_OK);
    REQUIRE(memcmp(out, m->text + third, len - 2 * third) == 0);
    free(out);

    size_t n, pos, chunks = 0;
    const uint8_t *p;
    for (pos = 0; (p = gapbuf_chunk(gb, pos, &n)) != NULL; pos += n) {
        REQUIRE(n > 0 && n <= len - pos);
        REQUIRE(memcmp(p, m->text + pos, n) == 0);
        chunks++;
    }
    REQUIRE(n == 0 && pos == len && chunks <= max_gaps + 1);

    for (pos = 0; pos < len; pos++)
        REQUIRE(gapbuf_byte_at(gb, pos) == m->text[pos]);
    REQUIRE(gapbuf_byte_at(gb, len) == -1);
}

static void check_lines(const gapbuf *gb, const model *m) {
    size_t line = 0, start = 0;
    for (size_t pos = 0; pos <= m->len; pos++) {
        REQUIRE(gapbuf_line_at(gb, pos) == line);
        if (pos == m->len || m->text[pos] == '\n') {
            REQUIRE(gapbuf_line_start(gb, line) == start);
            REQUIRE(gapbuf_line_end(gb, line) == pos);
            line++;
            start = pos + 1;
        }
    }
    REQUIRE(gapbuf_line_count(gb) == line);
    REQUIRE(gapbuf_line_start(gb, line) == GAPBUF_NPOS);
    REQUIRE(gapbuf_line_end(gb, line) == GAPBUF_NPOS);
    REQUIRE(gapbuf_line_at(gb, m->len + 1) == GAPBUF_NPOS);
}

/* Find every cluster boundary with a single forward pass over the text. */
static void check_graphemes(const gapbuf *gb, const model *m) {
    static uint8_t boundary[MODEL_MAX + 1];
    memset(boundary, 0, sizeof boundary);
    utf8proc_int32_t prev = -1, state = 0;
    for (size_t i = 0; i < m->len;) {
        utf8proc_int32_t cp;
        utf8proc_ssize_t n =
            utf8proc_iterate(m->text + i, (utf8proc_ssize_t)(m->len - i), &cp);
        if (n <= 0) {
            n = 1;
            cp = -1;
        }
        if (prev < 0 || cp < 0) {
            boundary[i] = 1;
            state = 0;
        } else if (utf8proc_grapheme_break_stateful(prev, cp, &state)) {
            boundary[i] = 1;
        }
        prev = cp;
        i += (size_t)n;
    }
    boundary[0] = 1;
    boundary[m->len] = 1;

    size_t last = 0;
    for (size_t pos = 1; pos <= m->len; pos++) {
        REQUIRE(gapbuf_prev_grapheme(gb, pos) == last);
        if (boundary[pos]) {
            REQUIRE(gapbuf_next_grapheme(gb, last) == pos);
            last = pos;
        }
        size_t next = gapbuf_next_grapheme(gb, pos);
        REQUIRE(pos == m->len ? next == pos : next > pos && next <= m->len);
    }
    REQUIRE(gapbuf_prev_grapheme(gb, 0) == 0);
    REQUIRE(gapbuf_next_grapheme(gb, m->len + 1) == m->len);
    REQUIRE(gapbuf_prev_grapheme(gb, GAPBUF_NPOS) ==
            gapbuf_prev_grapheme(gb, m->len));
}

typedef struct {
    const uint8_t *p;
    size_t n;
} input;

static size_t take(input *in, size_t bytes) {
    size_t v = 0;
    while (bytes-- > 0 && in->n > 0) {
        v = v << 8 | *in->p++;
        in->n--;
    }
    return v;
}

/* Fragments that exercise line and grapheme rules when they're combined. */
static const char *const fragments[] = {
    "a", " ", "xyz", "\n", "\n\n", "\r", "\r\n", "line\n",
    "\xC3\xA9",                 /* e with acute accent */
    "\xE4\xB8\xAD",             /* CJK */
    "\xCC\x81",                 /* combining acute accent */
    "\xF0\x9F\x87\xBA",         /* regional indicator */
    "\xF0\x9F\x91\xA9",         /* emoji */
    "\xF0\x9F\x8F\xBD",         /* skin tone modifier */
    "\xE2\x80\x8D",             /* zero width joiner */
    "\xE1\x84\x80", "\xE1\x85\xA1", "\xE1\x86\xA8", /* Hangul L, V, T */
    "\xE0\xA4\x95", "\xE0\xA5\x8D", "\xE0\xA4\xBE", /* Devanagari */
    "\xE1\xB3\xB5",             /* linking character that isn't a mark */
    "\xD8\x80",                 /* prepended mark */
    "\xFF", "\x80", "\xE2\x82", "\xF0\x9F", "\xC0\xAF", "\xED\xA0\x80",
};
#define FRAGMENT_COUNT (sizeof fragments / sizeof fragments[0])

static size_t take_text(input *in, uint8_t *out, size_t max) {
    size_t kind = take(in, 1), n = 0;
    if (kind < 16) { /* A long run of one fragment. */
        const char *f = fragments[take(in, 1) % FRAGMENT_COUNT];
        size_t size = strlen(f), count = take(in, 1);
        while (count-- > 0 && n + size <= max) {
            memcpy(out + n, f, size);
            n += size;
        }
    } else if (kind < 48) { /* Raw bytes, including NUL. */
        size_t count = take(in, 1) % 16;
        while (count-- > 0 && n < max) out[n++] = (uint8_t)take(in, 1);
    } else {
        for (size_t count = kind % 6; count > 0; count--) {
            const char *f = fragments[take(in, 1) % FRAGMENT_COUNT];
            size_t size = strlen(f);
            if (n + size > max) break;
            memcpy(out + n, f, size);
            n += size;
        }
    }
    return n;
}

static void model_run(const uint8_t *data, size_t size) {
    test_heap heap = {0, 0, 0, 0};
    gapbuf_allocator a = heap_allocator(&heap);
    input in = {data, size};
    /* Few gaps reach the limit often. */
    static const size_t limits[] = {1, 2, 3, 4, 6, 8, 16, GAPBUF_DEFAULT_GAPS};
    size_t max_gaps = limits[take(&in, 1) % 8];
    gapbuf *gb = gapbuf_new_with_gaps(&a, max_gaps);
    REQUIRE(gb != NULL);
    static model m;
    m.len = 0;
    m.version = 0;
    size_t cursor = 0;

    while (in.n > 0) {
        size_t op = take(&in, 1);
        /* Edit near the last edit most of the time, as a person does. */
        size_t start = op & 0x80 ? take(&in, 2) % (m.len + 1)
                                 : (cursor <= m.len ? cursor : m.len);
        size_t old_n = 0, n = 0;
        uint8_t text[600];
        const uint8_t *src = text;
        uint8_t *owned = NULL;

        switch (op & 7) {
        case 0: /* Delete a little before the cursor. */
            old_n = take(&in, 1) % 8;
            if (old_n > start) old_n = start;
            start -= old_n;
            break;
        case 1: /* Delete any range. */
            old_n = take(&in, 2) % (m.len - start + 1);
            break;
        case 2: /* Replace. */
            old_n = take(&in, 1) % (m.len - start + 1);
            n = take_text(&in, text, sizeof text);
            break;
        case 3: { /* Insert text that points into the buffer. */
            src = gapbuf_chunk(gb, take(&in, 2) % (m.len + 1), &n);
            old_n = take(&in, 1) % 4 % (m.len - start + 1);
            if (n > 200) n = 200;
            break;
        }
        case 4: { /* Invalid ranges. */
            size_t far = m.len + 1 + take(&in, 1);
            REQUIRE(gapbuf_insert(gb, far, "x", 1) == GAPBUF_EINVAL);
            REQUIRE(gapbuf_delete(gb, start, SIZE_MAX) == GAPBUF_EINVAL);
            REQUIRE(gapbuf_delete(gb, SIZE_MAX, 1) == GAPBUF_EINVAL);
            REQUIRE(gapbuf_copy(gb, start, SIZE_MAX, text) == GAPBUF_EINVAL);
            break;
        }
        case 5: { /* Read a range in one piece. */
            size_t count = take(&in, 2) % (m.len - start + 1);
            const uint8_t *p = gapbuf_contiguous(gb, start, count);
            REQUIRE(p != NULL && memcmp(p, m.text + start, count) == 0);
            break;
        }
        default:
            n = take_text(&in, text, sizeof text);
        }
        if (m.len - old_n + n > MODEL_MAX) {
            start = 0;
            old_n = m.len;
        }
        if (src == text) src = owned = exact_copy(text, n);
        uint8_t *expected = exact_copy(src, n);

        if (op & 0x40) { /* Fail an allocation, then try again. */
            heap.fail_in = 1 + (op >> 3 & 3);
            size_t blocks = heap.live_blocks;
            gapbuf_status s = gapbuf_replace(gb, start, old_n, src, n);
            heap.fail_in = 0;
            if (s == GAPBUF_OK) goto applied;
            REQUIRE(s == GAPBUF_ENOMEM);
            /* The edit might have added storage before it failed. */
            REQUIRE(heap.live_blocks <= blocks + 1);
            check_text(gb, &m, max_gaps);
            check_lines(gb, &m);
            if (owned == NULL) src = expected; /* The chunk is stale now. */
        }
        REQUIRE(gapbuf_replace(gb, start, old_n, src, n) == GAPBUF_OK);
    applied:
        model_replace(&m, start, old_n, expected, n);
        cursor = start + n;
        free(expected);
        free(owned);
        check_text(gb, &m, max_gaps);
        check_lines(gb, &m);
        if ((op & 0x30) == 0) check_graphemes(gb, &m);
    }
    check_graphemes(gb, &m);
    gapbuf_free(gb);
    REQUIRE(heap.live_blocks == 0 && heap.live_bytes == 0);
}

#endif
