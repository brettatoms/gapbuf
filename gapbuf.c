/* gapbuf.c - see gapbuf.h for the interface.
 *
 * The text is an array of bytes with one or more gaps in it. An edit uses the
 * nearest gap. When a gap moves far, it leaves a small gap behind, so that the
 * next edit at the old place moves almost nothing. Editing code and markup
 * often alternates between places, for example an opening and a closing tag.
 *
 *   data  The text and the gaps.
 *   nl    One entry for each '\n' in the text, in order, and as many gaps as
 *         data. Gap i in nl is between the entries for the text before gap i
 *         in data and the entries for the text after it.
 *
 * An entry is the offset of the newline in data, not its position in the text.
 * It changes only when the newline moves in memory, so an edit doesn't change
 * the entries for the text after it.
 *
 * Invariants:
 *   1 <= gaps <= max_gaps, and last < gaps
 *   pos ascends strictly, and line ascends
 *   cap <= GAPBUF_MAX and nl_cap <= NL_MAX
 *   data is NULL if and only if cap is 0, and the same for nl
 * A gap can be empty.
 */
#include "gapbuf.h"

#include <stdlib.h>
#include <string.h>

/* AddressSanitizer builds mark the gaps as unreadable, so that a caller that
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
#endif

/* SIMD for find_newlines. All 64-bit ARM and x86 processors support these
 * instructions, so there's no need to check at run time. */
#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(__ARM_BIG_ENDIAN)
#include <arm_neon.h>
#define GAPBUF_NEON 1
#elif defined(__SSE2__)
#include <emmintrin.h>
#define GAPBUF_SSE2 1
#endif

/* The largest allocation, in bytes. Pointer differences stay representable. */
#define GAPBUF_MAX ((size_t)PTRDIFF_MAX)
#define NL_MAX (GAPBUF_MAX / sizeof(size_t))

/* The room that a gap leaves behind, in bytes and in newline entries. */
#ifndef CRUMB
#define CRUMB 64
#endif
#ifndef NL_CRUMB
#define NL_CRUMB 8
#endif
/* A gap that moves less than this many bytes leaves nothing behind. */
#ifndef FAR
#define FAR 4096
#endif
#define GAPS_LIMIT 4096
/* An edit this close to a gap looks for its line starting from the gap. */
#define NEAR 4096

/* The gap covers data[start] to data[end - 1] and nl[nl_start] to
 * nl[nl_end - 1]. */
typedef struct {
    size_t start, end;
    size_t nl_start, nl_end;
} hole;

struct gapbuf {
    uint8_t *data;
    size_t *nl;
    size_t cap, nl_cap;
    size_t len, nl_len; /* The numbers of bytes and newlines in the text. */

    size_t gaps, max_gaps;
    size_t last; /* The gap that the last edit used. */
    /* These arrays have max_gaps items and follow the struct in memory. Gap i
     * is at position pos[i] and has line[i] newlines before it. */
    size_t *pos;
    size_t *line;
    hole *holes;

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

static void move_bytes(void *dst, const void *src, size_t n) {
    if (n > 0) memmove(dst, src, n);
}

static void unpoison(const gapbuf *gb) {
#ifdef GAPBUF_ASAN
    ASAN_UNPOISON_MEMORY_REGION(gb->data, gb->cap);
#else
    (void)gb;
#endif
}

static void poison_gaps(const gapbuf *gb) {
#ifdef GAPBUF_ASAN
    for (size_t i = 0; i < gb->gaps; i++)
        ASAN_POISON_MEMORY_REGION(gb->data + gb->holes[i].start,
                                  gb->holes[i].end - gb->holes[i].start);
#else
    (void)gb;
#endif
}

static size_t struct_size(size_t max_gaps) {
    return sizeof(gapbuf) + max_gaps * (sizeof(hole) + 2 * sizeof(size_t));
}

gapbuf *gapbuf_new_with_gaps(const gapbuf_allocator *allocator,
                             size_t max_gaps) {
    gapbuf_allocator a = {default_alloc, default_free, NULL};
    if (allocator != NULL) a = *allocator;
    if (max_gaps < 1) max_gaps = 1;
    if (max_gaps > GAPS_LIMIT) max_gaps = GAPS_LIMIT;
    gapbuf *gb = a.alloc(a.ctx, struct_size(max_gaps));
    if (gb == NULL) return NULL;
    memset(gb, 0, struct_size(max_gaps));
    gb->data = NULL;
    gb->nl = NULL;
    gb->gaps = 1;
    gb->max_gaps = max_gaps;
    gb->holes = (hole *)(gb + 1);
    gb->pos = (size_t *)(gb->holes + max_gaps);
    gb->line = gb->pos + max_gaps;
    gb->allocator = a;
    return gb;
}

gapbuf *gapbuf_new(const gapbuf_allocator *allocator) {
    return gapbuf_new_with_gaps(allocator, GAPBUF_DEFAULT_GAPS);
}

void gapbuf_free(gapbuf *gb) {
    if (gb == NULL) return;
    gapbuf_allocator a = gb->allocator;
    unpoison(gb);
    mem_free(gb, gb->data, gb->cap);
    mem_free(gb, gb->nl, gb->nl_cap * sizeof *gb->nl);
    a.free(a.ctx, gb, struct_size(gb->max_gaps));
}

/* The number of items in a[0] to a[n - 1] that are less than key. The items
 * ascend. This is a binary search without unpredictable branches. */
static size_t count_less(const size_t *a, size_t n, size_t key) {
    if (n == 0) return 0;
    size_t lo = 0;
    while (n > 1) {
        size_t half = n / 2;
        lo += a[lo + half - 1] < key ? half : 0;
        n -= half;
    }
    return lo + (a[lo] < key);
}

/* --- Reading --- */

size_t gapbuf_length(const gapbuf *gb) {
    return gb->len;
}

uint64_t gapbuf_version(const gapbuf *gb) {
    return gb->version;
}

/* The offset in data of the byte at pos, which has i gaps at or before it. */
static size_t offset_of(const gapbuf *gb, size_t pos, size_t i) {
    return i == 0 ? pos : gb->holes[i - 1].end + (pos - gb->pos[i - 1]);
}

/* The number of gaps at or before pos. */
static size_t gaps_up_to(const gapbuf *gb, size_t pos) {
    return count_less(gb->pos, gb->gaps, pos + 1);
}

const uint8_t *gapbuf_chunk(const gapbuf *gb, size_t pos, size_t *n) {
    if (pos >= gb->len) {
        *n = 0;
        return NULL;
    }
    size_t i = gaps_up_to(gb, pos);
    *n = (i < gb->gaps ? gb->pos[i] : gb->len) - pos;
    return gb->data + offset_of(gb, pos, i);
}

int gapbuf_byte_at(const gapbuf *gb, size_t pos) {
    size_t n;
    const uint8_t *p = gapbuf_chunk(gb, pos, &n);
    return p != NULL ? *p : -1;
}

gapbuf_status gapbuf_copy(const gapbuf *gb, size_t start, size_t n, void *out) {
    if (start > gb->len || n > gb->len - start) return GAPBUF_EINVAL;
    if (n > 0 && out == NULL) return GAPBUF_EINVAL;
    uint8_t *to = out;
    while (n > 0) {
        size_t size;
        const uint8_t *p = gapbuf_chunk(gb, start, &size);
        if (size > n) size = n;
        memcpy(to, p, size);
        to += size;
        start += size;
        n -= size;
    }
    return GAPBUF_OK;
}

/* --- Lines --- */

/* The position of newline n. Requires n < nl_len. */
static size_t newline_pos(const gapbuf *gb, size_t n) {
    size_t i = count_less(gb->line, gb->gaps, n + 1);
    if (i == 0) return gb->nl[n];
    const hole *h = &gb->holes[i - 1];
    size_t offset = gb->nl[h->nl_end + (n - gb->line[i - 1])];
    return offset - h->end + gb->pos[i - 1];
}

/* The number of newlines at positions less than pos, which has i gaps at or
 * before it. Requires pos <= len. */
static size_t newlines_before(const gapbuf *gb, size_t pos, size_t i) {
    size_t before = i == 0 ? 0 : gb->line[i - 1];
    if (i > 0 && gb->pos[i - 1] == pos) return before;
    size_t n = (i < gb->gaps ? gb->line[i] : gb->nl_len) - before;
    if (n == 0) return before;
    const size_t *part = gb->nl + (i == 0 ? 0 : gb->holes[i - 1].nl_end);
    size_t key = offset_of(gb, pos, i);
    /* Most edits are close to a gap. Then the answer is close to an end of
     * part, so double the distance from that end until it's in range. */
    if (i < gb->gaps && gb->pos[i] - pos < NEAR) {
        size_t step = 1;
        while (step < n && part[n - step] >= key) step *= 2;
        if (step >= n) return before + count_less(part, n, key);
        return before + n - step + count_less(part + n - step, step, key);
    }
    if (i > 0 && pos - gb->pos[i - 1] < NEAR) {
        size_t step = 1;
        while (step < n && part[step - 1] < key) step *= 2;
        return before + count_less(part, step < n ? step : n, key);
    }
    return before + count_less(part, n, key);
}

size_t gapbuf_line_count(const gapbuf *gb) {
    return gb->nl_len + 1;
}

size_t gapbuf_line_at(const gapbuf *gb, size_t pos) {
    if (pos > gb->len) return GAPBUF_NPOS;
    return newlines_before(gb, pos, gaps_up_to(gb, pos));
}

size_t gapbuf_line_start(const gapbuf *gb, size_t line) {
    if (line == 0) return 0;
    return line <= gb->nl_len ? newline_pos(gb, line - 1) + 1 : GAPBUF_NPOS;
}

size_t gapbuf_line_end(const gapbuf *gb, size_t line) {
    if (line < gb->nl_len) return newline_pos(gb, line);
    return line == gb->nl_len ? gb->len : GAPBUF_NPOS;
}

/* --- Gaps ---
 *
 * These functions change where the gaps are and how large they are, but never
 * the text.
 */

static size_t room(const gapbuf *gb, size_t i) {
    return gb->holes[i].end - gb->holes[i].start;
}

static size_t nl_room(const gapbuf *gb, size_t i) {
    return gb->holes[i].nl_end - gb->holes[i].nl_start;
}

/* Add delta to n entries. Unsigned overflow makes this work for a negative
 * delta too. */
static void shift_entries(size_t *entries, size_t n, size_t delta) {
    for (size_t i = 0; i < n; i++) entries[i] += delta;
}

/* Do that for the text between gap i and the next gap. */
static void shift_entries_after(gapbuf *gb, size_t i, size_t delta) {
    size_t from = gb->holes[i].nl_end;
    size_t to = i + 1 < gb->gaps ? gb->holes[i + 1].nl_start : gb->nl_cap;
    if (to > from) shift_entries(gb->nl + from, to - from, delta);
}

static void insert_gap(gapbuf *gb, size_t i, size_t pos, size_t line, hole h) {
    size_t n = gb->gaps - i;
    memmove(gb->pos + i + 1, gb->pos + i, n * sizeof *gb->pos);
    memmove(gb->line + i + 1, gb->line + i, n * sizeof *gb->line);
    memmove(gb->holes + i + 1, gb->holes + i, n * sizeof *gb->holes);
    gb->pos[i] = pos;
    gb->line[i] = line;
    gb->holes[i] = h;
    gb->gaps++;
}

static void remove_gaps(gapbuf *gb, size_t i, size_t count) {
    size_t n = gb->gaps - i - count;
    memmove(gb->pos + i, gb->pos + i + count, n * sizeof *gb->pos);
    memmove(gb->line + i, gb->line + i + count, n * sizeof *gb->line);
    memmove(gb->holes + i, gb->holes + i + count, n * sizeof *gb->holes);
    gb->gaps -= count;
}

/* Move gap i to pos, which has line newlines before it. No other gap can be in
 * between. Leaves a gap with room for keep bytes and nl_keep entries at the old
 * place, unless keep is 0. Returns the new index of the gap that moved. */
static size_t move_gap(gapbuf *gb, size_t i, size_t pos, size_t line,
                       size_t keep, size_t nl_keep) {
    hole h = gb->holes[i], left_behind;
    size_t old_pos = gb->pos[i], old_line = gb->line[i];
    size_t size = room(gb, i) - keep, nl_size = nl_room(gb, i) - nl_keep;
    int back = pos < old_pos;
    if (back) {
        size_t n = old_pos - pos, lines = old_line - line;
        left_behind = (hole){h.end - keep, h.end, h.nl_end - nl_keep, h.nl_end};
        h.start -= n;
        h.end = h.start + size;
        h.nl_start -= lines;
        h.nl_end = h.nl_start + nl_size;
        move_bytes(gb->data + h.end, gb->data + h.start, n);
        if (lines > 0) {
            memmove(gb->nl + h.nl_end, gb->nl + h.nl_start,
                    lines * sizeof *gb->nl);
            shift_entries(gb->nl + h.nl_end, lines, size);
        }
    } else {
        size_t n = pos - old_pos, lines = line - old_line;
        left_behind =
            (hole){h.start, h.start + keep, h.nl_start, h.nl_start + nl_keep};
        move_bytes(gb->data + h.end - size, gb->data + h.end, n);
        if (lines > 0) {
            memmove(gb->nl + h.nl_end - nl_size, gb->nl + h.nl_end,
                    lines * sizeof *gb->nl);
            shift_entries(gb->nl + h.nl_end - nl_size, lines, 0 - size);
        }
        h.end += n;
        h.start = h.end - size;
        h.nl_end += lines;
        h.nl_start = h.nl_end - nl_size;
    }
    gb->holes[i] = h;
    gb->pos[i] = pos;
    gb->line[i] = line;
    if (keep == 0) return i;
    insert_gap(gb, back ? i + 1 : i, old_pos, old_line, left_behind);
    return back ? i : i + 1;
}

/* Move gap i to the place of gap i + 1 and make one gap out of them. */
static void join_gaps(gapbuf *gb, size_t i) {
    move_gap(gb, i, gb->pos[i + 1], gb->line[i + 1], 0, 0);
    gb->holes[i].end = gb->holes[i + 1].end;
    gb->holes[i].nl_end = gb->holes[i + 1].nl_end;
    remove_gaps(gb, i + 1, 1);
}

/* Give amount bytes of the room in gap from to gap to. */
static void lend_room(gapbuf *gb, size_t from, size_t to, size_t amount) {
    hole *h = gb->holes;
    size_t first = from < to ? from : to, last = from < to ? to : from;
    size_t delta = from < to ? 0 - amount : amount;
    size_t begin = h[first].end, n = h[last].start - begin;
    move_bytes(gb->data + (begin + delta), gb->data + begin, n);
    h[first].end += delta;
    h[last].start += delta;
    for (size_t i = first + 1; i < last; i++) {
        h[i].start += delta;
        h[i].end += delta;
    }
    for (size_t i = first; i < last; i++) shift_entries_after(gb, i, delta);
}

/* Give amount entries of the room in gap from to gap to. */
static void lend_nl_room(gapbuf *gb, size_t from, size_t to, size_t amount) {
    hole *h = gb->holes;
    size_t first = from < to ? from : to, last = from < to ? to : from;
    size_t delta = from < to ? 0 - amount : amount;
    size_t begin = h[first].nl_end, n = h[last].nl_start - begin;
    move_bytes(gb->nl + (begin + delta), gb->nl + begin, n * sizeof *gb->nl);
    h[first].nl_end += delta;
    h[last].nl_start += delta;
    for (size_t i = first + 1; i < last; i++) {
        h[i].nl_start += delta;
        h[i].nl_end += delta;
    }
}

/* The capacity to add to an array of cap items, so that a gap that needs
 * missing more items gets them. used is the number of items in use after the
 * edit. Growing in proportion to the size keeps the average cost of an insert
 * constant. A larger step than 1/8 saves about 1 ns for each edit and wastes
 * memory. The first allocation is often a whole file that gets few edits, so it
 * has less spare room. Returns 0 if the array would be larger than max. */
static size_t growth(size_t cap, size_t used, size_t missing, size_t max) {
    if (used > max || missing > max - cap) return 0;
    size_t target = used + used / (cap == 0 ? 16 : 8) + 16;
    size_t extra = target > cap ? target - cap : 0;
    size_t least = missing + used / 64 + 16;
    if (extra < least) extra = least;
    return extra < max - cap ? extra : max - cap;
}

/* Reallocate data with extra more bytes of room in gap i. */
static int grow_data(gapbuf *gb, size_t i, size_t extra) {
    if (extra == 0) return 0;
    uint8_t *data = mem_alloc(gb, gb->cap + extra);
    if (data == NULL) return 0;
    size_t end = gb->holes[i].end;
    copy_bytes(data, gb->data, end);
    copy_bytes(data + end + extra, gb->data + end, gb->cap - end);
    mem_free(gb, gb->data, gb->cap);
    gb->data = data;
    gb->cap += extra;
    gb->holes[i].end += extra;
    for (size_t j = i + 1; j < gb->gaps; j++) {
        gb->holes[j].start += extra;
        gb->holes[j].end += extra;
    }
    for (size_t j = i; j < gb->gaps; j++) shift_entries_after(gb, j, extra);
    return 1;
}

static int grow_nl(gapbuf *gb, size_t i, size_t extra) {
    if (extra == 0) return 0;
    size_t *nl = mem_alloc(gb, (gb->nl_cap + extra) * sizeof *nl);
    if (nl == NULL) return 0;
    size_t end = gb->holes[i].nl_end;
    copy_bytes(nl, gb->nl, end * sizeof *nl);
    copy_bytes(nl + end + extra, gb->nl + end, (gb->nl_cap - end) * sizeof *nl);
    mem_free(gb, gb->nl, gb->nl_cap * sizeof *nl);
    gb->nl = nl;
    gb->nl_cap += extra;
    gb->holes[i].nl_end += extra;
    for (size_t j = i + 1; j < gb->gaps; j++) {
        gb->holes[j].nl_start += extra;
        gb->holes[j].nl_end += extra;
    }
    return 1;
}

/* Add room for at least missing bytes to gap i. Takes half of the largest gap
 * if that's enough to last for a while, and allocates otherwise. Gaps i to
 * end - 1 are about to become one gap, so they can't lend room. used is the
 * length of the text after the edit. Returns 0 if the allocation fails. */
static int add_room(gapbuf *gb, size_t i, size_t end, size_t missing,
                    size_t used) {
    size_t best = i, half = 0;
    for (size_t j = 0; j < gb->gaps; j++) {
        if ((j < i || j >= end) && room(gb, j) / 2 > half) {
            best = j;
            half = room(gb, j) / 2;
        }
    }
    if (half < missing || half < used / 64 + CRUMB)
        return grow_data(gb, i, growth(gb->cap, used, missing, GAPBUF_MAX));
    lend_room(gb, best, i, half);
    return 1;
}

static int add_nl_room(gapbuf *gb, size_t i, size_t end, size_t missing,
                       size_t used) {
    size_t best = i, half = 0;
    for (size_t j = 0; j < gb->gaps; j++) {
        if ((j < i || j >= end) && nl_room(gb, j) / 2 > half) {
            best = j;
            half = nl_room(gb, j) / 2;
        }
    }
    if (half < missing || half < used / 64 + NL_CRUMB)
        return grow_nl(gb, i, growth(gb->nl_cap, used, missing, NL_MAX));
    lend_nl_room(gb, best, i, half);
    return 1;
}

/* At the limit, join the 2 closest gaps if that's cheap compared to a move of
 * distance bytes. Leaves gap i alone and returns its new index. */
static size_t free_a_gap(gapbuf *gb, size_t i, size_t distance) {
    size_t best = 0, shortest = SIZE_MAX;
    for (size_t j = 0; j + 1 < gb->gaps; j++) {
        size_t d = gb->pos[j + 1] - gb->pos[j];
        if (j != i && j + 1 != i && d < shortest) {
            best = j;
            shortest = d;
        }
    }
    if (shortest >= distance / 4) return i;
    join_gaps(gb, best);
    return best < i ? i - 1 : i;
}

/* Bring the nearest gap to start or end. No gap can be there already. next is
 * the first gap after end. The edit needs n bytes and added entries. Returns
 * the index of the gap. */
static size_t fetch_gap(gapbuf *gb, size_t next, size_t start, size_t end,
                        size_t first, size_t last, size_t n, size_t added) {
    size_t before = next > 0 ? start - gb->pos[next - 1] : SIZE_MAX;
    size_t after = next < gb->gaps ? gb->pos[next] - end : SIZE_MAX;
    int back = after < before;
    size_t i = back ? next : next - 1, distance = back ? after : before;
    size_t keep = 0, nl_keep = 0;
    if (distance >= FAR && gb->max_gaps > 1) {
        if (gb->gaps == gb->max_gaps) i = free_a_gap(gb, i, distance);
        if (gb->gaps < gb->max_gaps && room(gb, i) >= 2 * CRUMB &&
            room(gb, i) - 2 * CRUMB >= n && nl_room(gb, i) >= 2 * NL_CRUMB &&
            nl_room(gb, i) - 2 * NL_CRUMB >= added) {
            keep = CRUMB;
            nl_keep = NL_CRUMB;
        }
    }
    return back ? move_gap(gb, i, end, last, keep, nl_keep)
                : move_gap(gb, i, start, first, keep, nl_keep);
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

#if defined(GAPBUF_NEON) || defined(GAPBUF_SSE2)
/* Bit i of the result is set if p[i] is a newline. Reads 64 bytes. */
static uint64_t newline_bits(const uint8_t *p) {
#ifdef GAPBUF_NEON
    static const uint8_t bits[16] = {1, 2, 4, 8, 16, 32, 64, 128,
                                     1, 2, 4, 8, 16, 32, 64, 128};
    const uint8x16_t bit = vld1q_u8(bits), newline = vdupq_n_u8('\n');
    uint8x16_t a = vandq_u8(vceqq_u8(vld1q_u8(p), newline), bit);
    uint8x16_t b = vandq_u8(vceqq_u8(vld1q_u8(p + 16), newline), bit);
    uint8x16_t c = vandq_u8(vceqq_u8(vld1q_u8(p + 32), newline), bit);
    uint8x16_t d = vandq_u8(vceqq_u8(vld1q_u8(p + 48), newline), bit);
    uint8x16_t sum = vpaddq_u8(vpaddq_u8(a, b), vpaddq_u8(c, d));
    sum = vpaddq_u8(sum, sum);
    return vgetq_lane_u64(vreinterpretq_u64_u8(sum), 0);
#else
    const __m128i newline = _mm_set1_epi8('\n');
    uint64_t result = 0;
    for (unsigned i = 0; i < 4; i++) {
        __m128i block = _mm_loadu_si128((const __m128i *)(const void *)p + i);
        int mask = _mm_movemask_epi8(_mm_cmpeq_epi8(block, newline));
        result |= (uint64_t)(unsigned)mask << (16 * i);
    }
    return result;
#endif
}
#endif

/* Store base + i in entries for each newline text[i]. Requires room in entries
 * for all of them. */
static void find_newlines(const uint8_t *text, size_t n, size_t base,
                          size_t *entries) {
    size_t i = 0;
#if defined(GAPBUF_NEON) || defined(GAPBUF_SSE2)
    for (; n - i >= 64; i += 64) {
        uint64_t bits = newline_bits(text + i);
        for (; bits != 0; bits &= bits - 1)
            *entries++ = base + i + (size_t)__builtin_ctzll(bits);
    }
#endif
    const uint8_t *hit;
    while (i < n && (hit = memchr(text + i, '\n', n - i)) != NULL) {
        i = (size_t)(hit - text);
        *entries++ = base + i++;
    }
}

/* The index of the first gap that isn't before pos. Tries the places next to
 * the last edit first. */
static size_t first_gap_from(const gapbuf *gb, size_t pos) {
    size_t i = gb->last;
    if (gb->pos[i] < pos) {
        if (i + 1 == gb->gaps || gb->pos[i + 1] >= pos) return i + 1;
    } else if (i == 0 || gb->pos[i - 1] < pos) {
        return i;
    }
    return count_less(gb->pos, gb->gaps, pos);
}

/* Whether [text, text + n) overlaps the storage of gb. */
static int overlaps_storage(const gapbuf *gb, const uint8_t *text, size_t n) {
    if (gb->data == NULL) return 0;
    uintptr_t t = (uintptr_t)text, d = (uintptr_t)gb->data;
    return t < d ? n > d - t : t - d < gb->cap;
}

/* The gap that results from joining gaps i to end - 1 and deleting the text
 * from start to stop. first and last are the numbers of newlines before start
 * and stop. */
static hole joined(const gapbuf *gb, size_t i, size_t end, size_t start,
                   size_t stop, size_t first, size_t last) {
    const hole *a = &gb->holes[i], *b = &gb->holes[end - 1];
    return (hole){a->start - (gb->pos[i] - start),
                  b->end + (stop - gb->pos[end - 1]),
                  a->nl_start - (gb->line[i] - first),
                  b->nl_end + (last - gb->line[end - 1])};
}

gapbuf_status gapbuf_replace(gapbuf *gb, size_t start, size_t old_n,
                             const void *text, size_t n) {
    if (start > gb->len || old_n > gb->len - start || (n > 0 && text == NULL))
        return GAPBUF_EINVAL;
    if (old_n == 0 && n == 0) return GAPBUF_OK;
    if (n > GAPBUF_MAX - (gb->len - old_n)) return GAPBUF_ENOMEM;

    const uint8_t *src = text;
    uint8_t *own = NULL;
    if (n > 0 && overlaps_storage(gb, src, n)) {
        own = mem_alloc(gb, n);
        if (own == NULL) return GAPBUF_ENOMEM;
        memcpy(own, src, n);
        src = own;
    }
    size_t added = n == 1 ? *src == '\n' : count_newlines(src, n);
    unpoison(gb);

    /* Find the gaps from start to stop, which are gaps i to end - 1, and the
     * numbers of newlines before start and stop. */
    size_t stop = start + old_n, i = gb->last, end = i + 1, first, last;
    if (stop == gb->pos[i] && old_n <= 16 &&
        (i == 0 || gb->pos[i - 1] < start)) {
        /* Typing or backspace, right at the last edit. */
        last = gb->line[i];
        first = last;
        if (old_n > 0)
            first -= count_newlines(gb->data + gb->holes[i].start - old_n,
                                    old_n);
    } else {
        i = first_gap_from(gb, start);
        end = i;
        while (end < gb->gaps && gb->pos[end] <= stop) end++;
        first = i < end && gb->pos[i] == start ? gb->line[i]
                                               : newlines_before(gb, start, i);
        last = first;
        if (old_n > 64 || i < end)
            last = newlines_before(gb, stop, end);
        else if (old_n > 0)
            last += count_newlines(gb->data + offset_of(gb, start, i), old_n);
        if (i == end) {
            i = fetch_gap(gb, i, start, stop, first, last, n, added);
            end = i + 1;
        }
    }

    /* Make room. Nothing after this step can fail. */
    hole h = joined(gb, i, end, start, stop, first, last);
    size_t have = h.end - h.start, nl_have = h.nl_end - h.nl_start;
    if (have < n || nl_have < added) {
        size_t used = gb->len - old_n + n;
        size_t nl_used = gb->nl_len - (last - first) + added;
        if ((have < n && !add_room(gb, i, end, n - have, used)) ||
            (nl_have < added &&
             !add_nl_room(gb, i, end, added - nl_have, nl_used))) {
            poison_gaps(gb);
            gb->last = i;
            mem_free(gb, own, n);
            return GAPBUF_ENOMEM;
        }
        h = joined(gb, i, end, start, stop, first, last);
    }
    if (end - i > 1) remove_gaps(gb, i + 1, end - i - 1);

    if (n == 1) {
        gb->data[h.start] = *src;
        if (added > 0) gb->nl[h.nl_start] = h.start;
    } else if (n > 0) {
        memcpy(gb->data + h.start, src, n);
        if (added > 0) find_newlines(src, n, h.start, gb->nl + h.nl_start);
    }
    h.start += n;
    h.nl_start += added;
    gb->holes[i] = h;
    gb->pos[i] = start + n;
    gb->line[i] = first + added;
    gb->last = i;
    for (size_t j = i + 1; j < gb->gaps; j++) {
        gb->pos[j] = gb->pos[j] - old_n + n;
        gb->line[j] = gb->line[j] - (last - first) + added;
    }
    gb->len = gb->len - old_n + n;
    gb->nl_len = gb->nl_len - (last - first) + added;
    gb->version++;
    poison_gaps(gb);
    mem_free(gb, own, n);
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
    if (start > gb->len || n > gb->len - start) return NULL;
    if (n == 0) return (const uint8_t *)"";
    size_t stop = start + n;
    /* The gaps inside the range are gaps i to end - 1. */
    size_t i = count_less(gb->pos, gb->gaps, start + 1);
    size_t end = count_less(gb->pos, gb->gaps, stop);
    if (i < end) {
        unpoison(gb);
        for (; end - i > 1; end--) join_gaps(gb, i);
        if (gb->pos[i] - start < stop - gb->pos[i]) {
            if (i > 0 && gb->pos[i - 1] == start) {
                /* Join with the gap at the start of the range. */
                move_gap(gb, i, start, gb->line[i - 1], 0, 0);
                gb->holes[i - 1].end = gb->holes[i].end;
                gb->holes[i - 1].nl_end = gb->holes[i].nl_end;
                remove_gaps(gb, i--, 1);
            } else {
                size_t line = newlines_before(gb, start, i);
                move_gap(gb, i, start, line, 0, 0);
            }
        } else if (i + 1 < gb->gaps && gb->pos[i + 1] == stop) {
            join_gaps(gb, i);
        } else {
            move_gap(gb, i, stop, newlines_before(gb, stop, i + 1), 0, 0);
        }
        gb->last = i;
        poison_gaps(gb);
    }
    size_t size;
    return gapbuf_chunk(gb, start, &size);
}
