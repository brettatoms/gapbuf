/* gapbuf.c - see gapbuf.h for the interface.
 *
 * Two arrays have the same shape: a front part, a gap, and a back part.
 *
 *   data  The text. The front holds positions 0 to gap_start - 1.
 *   nl    One entry for each '\n' in the text, in order. The front describes
 *         the newlines in the front of data and the back describes the newlines
 *         in the back of data, so both gaps are always at the same place in
 *         the text.
 *
 * An entry in the front of nl is the newline's position. An entry in the back
 * is its distance from the end of the text. An edit happens at the gap, so it
 * changes neither the positions before it nor the distances after it. That
 * makes the cost of an edit independent of the number of lines, apart from
 * the cost of moving the gap.
 *
 * Invariants:
 *   gap_start <= gap_end <= cap <= GAPBUF_MAX, and the same for nl
 *   data is NULL if and only if cap is 0, and the same for nl
 */
#include "gapbuf.h"

#include <stdlib.h>
#include <string.h>

/* AddressSanitizer builds mark the gap as unreadable, so that a caller that
 * runs past the end of a chunk gets a report. */
#if defined(__SANITIZE_ADDRESS__)
#define GAPBUF_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GAPBUF_ASAN 1
#endif
#endif
#ifdef GAPBUF_ASAN
#include <sanitizer/asan_interface.h>
#else
#define ASAN_POISON_MEMORY_REGION(p, n) ((void)(p), (void)(n))
#define ASAN_UNPOISON_MEMORY_REGION(p, n) ((void)(p), (void)(n))
#endif

/* The largest allocation, in bytes. Pointer differences stay representable. */
#define GAPBUF_MAX ((size_t)PTRDIFF_MAX)
#define NL_MAX (GAPBUF_MAX / sizeof(size_t))

struct gapbuf {
    uint8_t *data;
    size_t cap;
    size_t gap_start;
    size_t gap_end;

    size_t *nl;
    size_t nl_cap;
    size_t nl_gap_start;
    size_t nl_gap_end;

    uint64_t version;
    gapbuf_allocator allocator;
};

static void *default_alloc(void *ctx, size_t size) {
    (void)ctx;
    return malloc(size);
}

static void default_free(void *ctx, void *ptr, size_t size) {
    (void)ctx;
    (void)size;
    free(ptr);
}

static void *mem_alloc(const gapbuf *gb, size_t size) {
    return gb->allocator.alloc(gb->allocator.ctx, size);
}

static void mem_free(const gapbuf *gb, void *ptr, size_t size) {
    if (ptr != NULL) gb->allocator.free(gb->allocator.ctx, ptr, size);
}

/* memcpy and memmove don't accept NULL, even for 0 bytes. */
static void copy_bytes(void *dst, const void *src, size_t n) {
    if (n > 0) memcpy(dst, src, n);
}

gapbuf *gapbuf_new(const gapbuf_allocator *allocator) {
    gapbuf_allocator a = {default_alloc, default_free, NULL};
    if (allocator != NULL) a = *allocator;
    gapbuf *gb = a.alloc(a.ctx, sizeof *gb);
    if (gb == NULL) return NULL;
    memset(gb, 0, sizeof *gb);
    gb->data = NULL;
    gb->nl = NULL;
    gb->allocator = a;
    return gb;
}

void gapbuf_free(gapbuf *gb) {
    if (gb == NULL) return;
    gapbuf_allocator a = gb->allocator;
    ASAN_UNPOISON_MEMORY_REGION(gb->data, gb->cap);
    mem_free(gb, gb->data, gb->cap);
    mem_free(gb, gb->nl, gb->nl_cap * sizeof *gb->nl);
    a.free(a.ctx, gb, sizeof *gb);
}

/* --- Reading --- */

size_t gapbuf_length(const gapbuf *gb) {
    return gb->cap - (gb->gap_end - gb->gap_start);
}

uint64_t gapbuf_version(const gapbuf *gb) {
    return gb->version;
}

const uint8_t *gapbuf_chunk(const gapbuf *gb, size_t pos, size_t *n) {
    size_t len = gapbuf_length(gb);
    if (pos < gb->gap_start) {
        *n = gb->gap_start - pos;
        return gb->data + pos;
    }
    if (pos < len) {
        *n = len - pos;
        return gb->data + gb->gap_end + (pos - gb->gap_start);
    }
    *n = 0;
    return NULL;
}

int gapbuf_byte_at(const gapbuf *gb, size_t pos) {
    size_t n;
    const uint8_t *p = gapbuf_chunk(gb, pos, &n);
    return p != NULL ? *p : -1;
}

gapbuf_status gapbuf_copy(const gapbuf *gb, size_t start, size_t n, void *out) {
    size_t len = gapbuf_length(gb);
    if (start > len || n > len - start) return GAPBUF_EINVAL;
    if (n == 0) return GAPBUF_OK;
    if (out == NULL) return GAPBUF_EINVAL;
    size_t avail;
    const uint8_t *p = gapbuf_chunk(gb, start, &avail);
    size_t first = n < avail ? n : avail;
    memcpy(out, p, first);
    copy_bytes((uint8_t *)out + first, gb->data + gb->gap_end, n - first);
    return GAPBUF_OK;
}

/* --- Lines --- */

static size_t newline_count(const gapbuf *gb) {
    return gb->nl_cap - (gb->nl_gap_end - gb->nl_gap_start);
}

/* The position of newline i. Requires i < newline_count(gb). */
static size_t newline_pos(const gapbuf *gb, size_t i) {
    if (i < gb->nl_gap_start) return gb->nl[i];
    size_t from_end = gb->nl[gb->nl_gap_end + (i - gb->nl_gap_start)];
    return gapbuf_length(gb) - from_end;
}

/* The number of newlines at positions less than pos. Requires pos <= length. */
static size_t newlines_before(const gapbuf *gb, size_t pos) {
    if (pos == gb->gap_start) return gb->nl_gap_start;

    /* Positions ascend in the front and distances descend in the back.
     * Flipping the bits of a distance reverses its order, so the same search
     * works for both. */
    int front = pos < gb->gap_start;
    size_t base = front ? 0 : gb->nl_gap_start;
    size_t n = front ? gb->nl_gap_start : gb->nl_cap - gb->nl_gap_end;
    size_t flip = front ? 0 : SIZE_MAX;
    size_t key = (front ? pos : gapbuf_length(gb) - pos) ^ flip;
    if (n == 0) return base;

    /* A binary search without unpredictable branches. The answer is always in
     * [lo, lo + n]. */
    const size_t *part = front ? gb->nl : gb->nl + gb->nl_gap_end;
    size_t lo = 0;
    while (n > 1) {
        size_t half = n / 2;
        lo += (part[lo + half - 1] ^ flip) < key ? half : 0;
        n -= half;
    }
    return base + lo + ((part[lo] ^ flip) < key);
}

size_t gapbuf_line_count(const gapbuf *gb) {
    return newline_count(gb) + 1;
}

size_t gapbuf_line_at(const gapbuf *gb, size_t pos) {
    return pos <= gapbuf_length(gb) ? newlines_before(gb, pos) : GAPBUF_NPOS;
}

size_t gapbuf_line_start(const gapbuf *gb, size_t line) {
    if (line == 0) return 0;
    return line <= newline_count(gb) ? newline_pos(gb, line - 1) + 1
                                     : GAPBUF_NPOS;
}

size_t gapbuf_line_end(const gapbuf *gb, size_t line) {
    size_t count = newline_count(gb);
    if (line < count) return newline_pos(gb, line);
    return line == count ? gapbuf_length(gb) : GAPBUF_NPOS;
}

/* --- Edits --- */

static size_t count_newlines(const uint8_t *text, size_t n) {
    /* A count for each short block fits in a byte. Compilers can then handle
     * many bytes at once, which makes loading a file faster. */
    enum { BLOCK = 192 };
    size_t count = 0;
    while (n > 0) {
        size_t size = n < BLOCK ? n : BLOCK;
        uint8_t in_block = 0;
        for (size_t i = 0; i < size; i++)
            in_block = (uint8_t)(in_block + (text[i] == '\n'));
        count += in_block;
        text += size;
        n -= size;
    }
    return count;
}

/* Whether [text, text + n) overlaps the storage of gb. */
static int overlaps_storage(const gapbuf *gb, const uint8_t *text, size_t n) {
    if (gb->data == NULL) return 0;
    uintptr_t t = (uintptr_t)text, d = (uintptr_t)gb->data;
    return t < d ? n > d - t : t - d < gb->cap;
}

/* A new capacity for an array that has room for cap items and needs room for
 * need. Growing by half each time keeps the average cost of an insert constant.
 * The first allocation is often a whole file that gets few edits, so it has
 * less spare room. Requires need <= max. */
static size_t grown(size_t cap, size_t need, size_t max) {
    size_t extra = need / (cap == 0 ? 16 : 2) + 16;
    return extra < max - need ? need + extra : max;
}

/* Newline entries to move at a time. A block fits in the L1 cache. */
#define NL_BLOCK 512

/* Move n entries from src to dst and convert each one between a position and a
 * distance from the end, which is the same calculation in both directions. */
static void convert_block(size_t *dst, const size_t *src, size_t n,
                          size_t len) {
    memmove(dst, src, n * sizeof *dst);
    for (size_t i = 0; i < n; i++) dst[i] = len - dst[i];
}

/* Move the gap in nl so that nl_index entries are before it. The blocks are
 * moved in the order that never overwrites an entry that's still needed. */
static void move_nl_gap(gapbuf *gb, size_t nl_index, size_t len) {
    while (gb->nl_gap_start > nl_index) {
        size_t n = gb->nl_gap_start - nl_index;
        if (n > NL_BLOCK) n = NL_BLOCK;
        gb->nl_gap_start -= n;
        gb->nl_gap_end -= n;
        convert_block(gb->nl + gb->nl_gap_end, gb->nl + gb->nl_gap_start, n,
                      len);
    }
    while (gb->nl_gap_start < nl_index) {
        size_t n = nl_index - gb->nl_gap_start;
        if (n > NL_BLOCK) n = NL_BLOCK;
        convert_block(gb->nl + gb->nl_gap_start, gb->nl + gb->nl_gap_end, n,
                      len);
        gb->nl_gap_start += n;
        gb->nl_gap_end += n;
    }
}

static void unpoison(const gapbuf *gb) {
    ASAN_UNPOISON_MEMORY_REGION(gb->data, gb->cap);
}

static void poison_gap(const gapbuf *gb) {
    ASAN_POISON_MEMORY_REGION(gb->data + gb->gap_start,
                              gb->gap_end - gb->gap_start);
}

/* Move both gaps to pos, which has nl_index newlines before it. */
static void move_gap(gapbuf *gb, size_t pos, size_t nl_index) {
    size_t len = gapbuf_length(gb);
    if (pos < gb->gap_start) {
        size_t n = gb->gap_start - pos;
        memmove(gb->data + gb->gap_end - n, gb->data + pos, n);
        gb->gap_start -= n;
        gb->gap_end -= n;
    } else if (pos > gb->gap_start) {
        size_t n = pos - gb->gap_start;
        memmove(gb->data + gb->gap_start, gb->data + gb->gap_end, n);
        gb->gap_start += n;
        gb->gap_end += n;
    }
    move_nl_gap(gb, nl_index, len);
}

/* Move the text into new storage, which has a larger gap. */
static void adopt_data(gapbuf *gb, uint8_t *data, size_t cap) {
    size_t back = gb->cap - gb->gap_end;
    copy_bytes(data, gb->data, gb->gap_start);
    copy_bytes(data + cap - back, gb->data + gb->gap_end, back);
    mem_free(gb, gb->data, gb->cap);
    gb->data = data;
    gb->cap = cap;
    gb->gap_end = cap - back;
}

static void adopt_nl(gapbuf *gb, size_t *nl, size_t cap) {
    size_t back = gb->nl_cap - gb->nl_gap_end;
    copy_bytes(nl, gb->nl, gb->nl_gap_start * sizeof *nl);
    copy_bytes(nl + cap - back, gb->nl + gb->nl_gap_end, back * sizeof *nl);
    mem_free(gb, gb->nl, gb->nl_cap * sizeof *nl);
    gb->nl = nl;
    gb->nl_cap = cap;
    gb->nl_gap_end = cap - back;
}

gapbuf_status gapbuf_replace(gapbuf *gb, size_t start, size_t old_n,
                             const void *text, size_t n) {
    size_t len = gapbuf_length(gb);
    if (start > len || old_n > len - start || (n > 0 && text == NULL))
        return GAPBUF_EINVAL;
    if (old_n == 0 && n == 0) return GAPBUF_OK;
    if (n > GAPBUF_MAX - (len - old_n)) return GAPBUF_ENOMEM;

    size_t end = start + old_n;
    size_t nl_first = newlines_before(gb, start);
    size_t nl_last = old_n > 0 ? newlines_before(gb, end) : nl_first;
    size_t nl_added = count_newlines(text, n);
    size_t need = len - old_n + n;
    size_t nl_need = newline_count(gb) - (nl_last - nl_first) + nl_added;
    if (nl_need > NL_MAX) return GAPBUF_ENOMEM;

    /* Allocate everything first. Nothing after this step can fail. */
    const uint8_t *src = text;
    uint8_t *data = NULL, *own = NULL;
    size_t *nl = NULL;
    size_t cap = need > gb->cap ? grown(gb->cap, need, GAPBUF_MAX) : 0;
    size_t nl_cap =
        nl_need > gb->nl_cap ? grown(gb->nl_cap, nl_need, NL_MAX) : 0;
    size_t own_n = n > 0 && overlaps_storage(gb, src, n) ? n : 0;
    if ((cap > 0 && (data = mem_alloc(gb, cap)) == NULL) ||
        (nl_cap > 0 && (nl = mem_alloc(gb, nl_cap * sizeof *nl)) == NULL) ||
        (own_n > 0 && (own = mem_alloc(gb, own_n)) == NULL)) {
        mem_free(gb, data, cap);
        mem_free(gb, nl, nl_cap * sizeof *nl);
        return GAPBUF_ENOMEM;
    }
    if (own != NULL) {
        memcpy(own, src, n);
        src = own;
    }

    /* Move the gap the shortest distance that makes it touch [start, end), and
     * then widen it over that range. */
    unpoison(gb);
    if (end < gb->gap_start)
        move_gap(gb, end, nl_last);
    else if (start > gb->gap_start)
        move_gap(gb, start, nl_first);
    gb->gap_end += end - gb->gap_start;
    gb->gap_start = start;
    gb->nl_gap_end += nl_last - gb->nl_gap_start;
    gb->nl_gap_start = nl_first;

    if (data != NULL) adopt_data(gb, data, cap);
    if (nl != NULL) adopt_nl(gb, nl, nl_cap);

    copy_bytes(gb->data + gb->gap_start, src, n);
    gb->gap_start += n;
    for (size_t from = 0; nl_added > 0; nl_added--) {
        const uint8_t *hit = memchr(src + from, '\n', n - from);
        size_t at = (size_t)(hit - src);
        gb->nl[gb->nl_gap_start++] = start + at;
        from = at + 1;
    }
    poison_gap(gb);
    gb->version++;
    mem_free(gb, own, own_n);
    return GAPBUF_OK;
}

gapbuf_status gapbuf_insert(gapbuf *gb, size_t pos, const void *text,
                            size_t n) {
    return gapbuf_replace(gb, pos, 0, text, n);
}

gapbuf_status gapbuf_delete(gapbuf *gb, size_t start, size_t n) {
    return gapbuf_replace(gb, start, n, NULL, 0);
}

const uint8_t *gapbuf_contiguous(gapbuf *gb, size_t start, size_t n) {
    size_t len = gapbuf_length(gb);
    if (start > len || n > len - start) return NULL;
    if (n == 0) return (const uint8_t *)"";
    size_t end = start + n, gap = gb->gap_start;
    if (start < gap && gap < end) {
        size_t to = gap - start < end - gap ? start : end;
        size_t nl_index = newlines_before(gb, to);
        unpoison(gb);
        move_gap(gb, to, nl_index);
        poison_gap(gb);
    }
    size_t avail;
    return gapbuf_chunk(gb, start, &avail);
}
