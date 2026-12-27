/* Runs the piece table from vis outside of vis, for the benchmarks.
 *
 * This compiles vis's own text.c, unchanged, the way that its unit tests do.
 * vis keeps every version of the text for undo, so the benchmark includes the
 * cost of that.
 *
 * vis is licensed under the ISC license.
 */
#include "util.h"
#include "util.c"

#include "buffer.c"
#include "text.c"

static Vis *bench_vis; /* Only used when memory runs out. */

Text *bvis_new(void) {
    Text *t = vis_text_load(bench_vis, NULL, TEXT_LOAD_AUTO);
    if (t == NULL) abort();
    return t;
}

void bvis_free(Text *t) {
    text_free(t);
}

size_t bvis_length(const Text *t) {
    return text_size(t);
}

void bvis_insert(Text *t, size_t at, const char *text, size_t n) {
    if (n > 0 && !text_insert(bench_vis, t, at, text, n)) abort();
}

void bvis_delete(Text *t, size_t at, size_t n) {
    if (n > 0 && !text_delete(t, at, n)) abort();
}

/* vis counts lines from 1. */
size_t bvis_line_start(Text *t, size_t line) {
    size_t at = text_pos_by_lineno(t, line + 1);
    return at == EPOS ? text_size(t) : at;
}

size_t bvis_line_of(Text *t, size_t pos) {
    return text_lineno_by_pos(t, pos) - 1;
}

/* Edits between 2 calls of this are 1 undo step. */
void bvis_end_step(Text *t) {
    text_snapshot(t);
}

int bvis_undo(Text *t) {
    return text_undo(t) != EPOS;
}

int bvis_redo(Text *t) {
    return text_redo(t) != EPOS;
}

/* Call visit with each piece of the text in [at, end), until it returns 0. */
void bvis_read(const Text *t, size_t at, size_t end,
              int (*visit)(void *ctx, const char *p, size_t n), void *ctx) {
    Iterator it = text_iterator_get(t, at);
    while (at < end && text_iterator_valid(&it)) {
        size_t n = (size_t)(it.end - it.text);
        if (n > end - at) n = end - at;
        if (n > 0 && !visit(ctx, it.text, n)) return;
        at += n;
        text_iterator_next(&it);
    }
}
