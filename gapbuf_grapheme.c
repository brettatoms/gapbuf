/* gapbuf_grapheme.c - see gapbuf_grapheme.h for the interface. */
#include "gapbuf_grapheme.h"

#include <utf8proc.h>

/* Stands for a byte that isn't part of a valid UTF-8 sequence. */
#define INVALID (-1)

/* Decode the codepoint at pos and return its size. Requires pos < length. */
static size_t decode(const gapbuf *gb, size_t pos, utf8proc_int32_t *cp) {
    size_t n;
    const uint8_t *p = gapbuf_chunk(gb, pos, &n);
    if (*p < 0x80) {
        *cp = *p;
        return 1;
    }
    uint8_t joined[4];
    if (n < 4) { /* The gap might split the codepoint. */
        size_t rest = gapbuf_length(gb) - pos;
        n = rest < 4 ? rest : 4;
        gapbuf_copy(gb, pos, n, joined);
        p = joined;
    } else {
        n = 4;
    }
    utf8proc_ssize_t size = utf8proc_iterate(p, (utf8proc_ssize_t)n, cp);
    if (size > 0) return (size_t)size;
    *cp = INVALID;
    return 1;
}

static int is_continuation(const gapbuf *gb, size_t pos) {
    return (gapbuf_byte_at(gb, pos) & 0xC0) == 0x80;
}

/* Decode the codepoint that ends at end and return its start. Requires
 * 0 < end <= length. */
static size_t decode_before(const gapbuf *gb, size_t end, utf8proc_int32_t *cp) {
    for (size_t size = 1; size <= 4 && size <= end; size++) {
        if (is_continuation(gb, end - size)) continue;
        if (decode(gb, end - size, cp) == size) return end - size;
        break;
    }
    *cp = INVALID;
    return end - 1;
}

/* The start of the codepoint that contains pos. */
static size_t codepoint_start(const gapbuf *gb, size_t pos) {
    if (pos >= gapbuf_length(gb) || !is_continuation(gb, pos)) return pos;
    for (size_t back = 1; back <= 3 && back <= pos; back++) {
        utf8proc_int32_t cp;
        if (is_continuation(gb, pos - back)) continue;
        return decode(gb, pos - back, &cp) > back ? pos - back : pos;
    }
    return pos;
}

static int is_break(utf8proc_int32_t a, utf8proc_int32_t b,
                    utf8proc_int32_t *state) {
    if (a == INVALID || b == INVALID) {
        *state = 0;
        return 1;
    }
    return utf8proc_grapheme_break_stateful(a, b, state);
}

/* Whether there's a boundary between a and b no matter what comes before a.
 * Earlier text matters only in these cases:
 *
 *   - a is an Extend character or a zero width joiner, which can continue an
 *     emoji sequence (GB11) or an Indic conjunct (GB9c).
 *   - a and b are regional indicators, which pair up from the start of the run
 *     (GB12 and GB13). With new state, utf8proc reports no break here. */
static int is_certain_break(utf8proc_int32_t a, utf8proc_int32_t b) {
    if (a == INVALID || b == INVALID) return 1;
    unsigned bc = utf8proc_get_property(a)->boundclass;
    utf8proc_int32_t state = 0;
    return bc != UTF8PROC_BOUNDCLASS_EXTEND && bc != UTF8PROC_BOUNDCLASS_ZWJ &&
           utf8proc_grapheme_break_stateful(a, b, &state);
}

/* Two adjacent ASCII bytes always have a boundary between them, except for
 * "\r\n". */
static int is_ascii_break(int a, int b) {
    return a >= 0 && a < 0x80 && b >= 0 && b < 0x80 &&
           !(a == '\r' && b == '\n');
}

size_t gapbuf_next_grapheme(const gapbuf *gb, size_t pos) {
    size_t n, len = gapbuf_length(gb);
    const uint8_t *p = gapbuf_chunk(gb, pos, &n);
    if (p == NULL) return len;
    if (n > 1 && is_ascii_break(p[0], p[1])) return pos + 1;

    utf8proc_int32_t a, b, state = 0;
    size_t i = pos + decode(gb, pos, &a);
    while (i < len) {
        size_t size = decode(gb, i, &b);
        if (is_break(a, b, &state)) break;
        a = b;
        i += size;
    }
    return i;
}

size_t gapbuf_prev_grapheme(const gapbuf *gb, size_t pos) {
    size_t len = gapbuf_length(gb);
    if (pos > len) pos = len;
    if (pos <= 1) return 0;
    if (is_ascii_break(gapbuf_byte_at(gb, pos - 2), gapbuf_byte_at(gb, pos - 1)))
        return pos - 1;

    /* Walk back to a boundary that doesn't depend on earlier text. */
    utf8proc_int32_t a, b, state = 0;
    size_t i = codepoint_start(gb, pos);
    if (i == pos)
        i = decode_before(gb, pos, &b);
    else
        decode(gb, i, &b);
    while (i > 0) {
        size_t before = decode_before(gb, i, &a);
        if (is_certain_break(a, b)) break;
        i = before;
        b = a;
    }

    /* Walk forward again to find the last boundary before pos. */
    size_t last = i;
    i += decode(gb, i, &a);
    while (i < pos) {
        size_t size = decode(gb, i, &b);
        if (is_break(a, b, &state)) last = i;
        a = b;
        i += size;
    }
    return last;
}
