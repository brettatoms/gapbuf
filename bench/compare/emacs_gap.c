/* Runs the gap buffer from Emacs outside of Emacs, for the benchmarks.
 *
 * run.sh extracts these functions, unchanged, from src/insdel.c in Emacs 31.1:
 * gap_left, gap_right, move_gap_both, make_gap_larger, and make_gap. This file
 * supplies the small part of Emacs that they need. emacs_insert and
 * emacs_delete follow insert_1_both and del_range_2, but leave out undo,
 * markers, text properties, and change hooks. They treat the text as unibyte,
 * so that character and byte positions are the same.
 *
 * insdel.c is licensed under GPL-3.0-or-later, so a program that contains the
 * compiled result is too. It's not part of the gapbuf library.
 */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* From the benchmark, so that it can count memory. */
void *bench_realloc(void *p, size_t old_size, size_t new_size);

/* Emacs positions start at 1. */
typedef struct {
    unsigned char *beg;
    ptrdiff_t gpt, z, gpt_byte, z_byte, gap_size, size;
    ptrdiff_t beg_unchanged, end_unchanged;
} emacs_buffer;

static emacs_buffer *current_buffer;

typedef int Lisp_Object;
static volatile Lisp_Object Vquit_flag;
static Lisp_Object Vinhibit_quit;

#define Qt 1
#define QUITP (Vquit_flag && !Vinhibit_quit)
#define maybe_quit() ((void)QUITP)
#define eassert(x) ((void)0)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))

#define BEG 1
#define BEG_BYTE 1
#define GPT (current_buffer->gpt)
#define GPT_BYTE (current_buffer->gpt_byte)
#define Z (current_buffer->z)
#define Z_BYTE (current_buffer->z_byte)
#define GAP_SIZE (current_buffer->gap_size)
#define GPT_ADDR (current_buffer->beg + GPT_BYTE - BEG_BYTE)
#define GAP_END_ADDR (GPT_ADDR + GAP_SIZE)
#define Z_ADDR (current_buffer->beg + GAP_SIZE + Z_BYTE - BEG_BYTE)
#define BYTE_TO_CHAR(b) (b)
#define CHAR_TO_BYTE(c) (c)
#define BUF_BYTES_MAX (PTRDIFF_MAX / 4)
#define buffer_overflow() abort()

#define BUF_COMPUTE_UNCHANGED(buf, start, end)                              \
    do {                                                                    \
        if ((buf)->z - (end) < (buf)->end_unchanged)                        \
            (buf)->end_unchanged = (buf)->z - (end);                        \
        if ((start) - BEG < (buf)->beg_unchanged)                           \
            (buf)->beg_unchanged = (start) - BEG;                           \
    } while (0)

enum { GAP_BYTES_DFL = 2000 };

static void enlarge_buffer_text(emacs_buffer *b, ptrdiff_t delta) {
    ptrdiff_t size = b->size + delta;
    b->beg = bench_realloc(b->beg, (size_t)b->size, (size_t)size);
    if (b->beg == NULL) abort();
    b->size = size;
}

static void gap_left(ptrdiff_t, ptrdiff_t, bool);
static void gap_right(ptrdiff_t, ptrdiff_t);

#include "emacs_functions.inc"

emacs_buffer *emacs_new(void) {
    emacs_buffer *b = calloc(1, sizeof *b);
    if (b == NULL) abort();
    b->gpt = b->z = b->gpt_byte = b->z_byte = 1;
    /* New Emacs buffers have a gap of 20 bytes and room for an anchor. */
    b->gap_size = 20;
    b->size = 21;
    b->beg = bench_realloc(NULL, 0, 21);
    if (b->beg == NULL) abort();
    *b->beg = 0;
    return b;
}

void emacs_free(emacs_buffer *b) {
    bench_realloc(b->beg, (size_t)b->size, 0);
    free(b);
}

size_t emacs_length(const emacs_buffer *b) {
    return (size_t)(b->z_byte - 1);
}

void emacs_insert(emacs_buffer *b, size_t at, const char *text, size_t n) {
    if (n == 0) return;
    current_buffer = b;
    ptrdiff_t pos = (ptrdiff_t)at + 1, nbytes = (ptrdiff_t)n;
    if (pos != GPT) move_gap_both(pos, pos);
    if (GAP_SIZE < nbytes) make_gap(nbytes - GAP_SIZE);
    memcpy(GPT_ADDR, text, n);
    GAP_SIZE -= nbytes;
    GPT += nbytes;
    Z += nbytes;
    GPT_BYTE += nbytes;
    Z_BYTE += nbytes;
    if (GAP_SIZE > 0) *(GPT_ADDR) = 0;
    if (Z - GPT < b->end_unchanged) b->end_unchanged = Z - GPT;
}

void emacs_delete(emacs_buffer *b, size_t at, size_t n) {
    if (n == 0) return;
    current_buffer = b;
    ptrdiff_t from = (ptrdiff_t)at + 1, nbytes = (ptrdiff_t)n;
    ptrdiff_t to = from + nbytes;
    if (from > GPT) gap_right(from, from);
    if (to < GPT) gap_left(to, to, 0);
    GAP_SIZE += nbytes;
    Z -= nbytes;
    Z_BYTE -= nbytes;
    GPT = from;
    GPT_BYTE = from;
    *(GPT_ADDR) = 0;
    if (GPT - BEG < b->beg_unchanged) b->beg_unchanged = GPT - BEG;
    if (Z - GPT < b->end_unchanged) b->end_unchanged = Z - GPT;
}

/* The text before and after the gap. */
const char *emacs_part(const emacs_buffer *b, int second, size_t *n) {
    size_t front = (size_t)(b->gpt_byte - 1);
    *n = second ? (size_t)(b->z_byte - b->gpt_byte) : front;
    return (const char *)b->beg + (second ? front + (size_t)b->gap_size : 0);
}
