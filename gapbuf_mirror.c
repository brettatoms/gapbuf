/* gapbuf_mirror.c - see gapbuf_mirror.h for the interface.
 *
 * The editing thread owns everything here except the copy, which it lends to
 * the reading threads. The lent flag is the only thing that both sides change:
 *
 *   - gapbuf_mirror_take sets it and then returns the copy. The caller hands
 *     the copy to another thread, which synchronizes the 2 threads.
 *   - gapbuf_mirror_release clears it with release ordering, and the next
 *     gapbuf_mirror_take reads it with acquire ordering. All the reads of the
 *     old snapshot therefore happen before the edits for the next one.
 */
#include "gapbuf_mirror.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* An edit whose text is in the text array, after the text of earlier edits. */
typedef struct {
    size_t start, old_n, n;
} edit;

struct gapbuf_mirror {
    const gapbuf *gb;
    gapbuf *copy;
    atomic_bool lent;

    /* The edits that turn copy into the text of gb at the given version. If
     * stale is set, there are none, and copy needs all the text again. */
    uint64_t version;
    int stale;
    edit *edits;
    size_t edit_count, edit_cap;
    uint8_t *text;
    size_t text_n, text_cap;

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

static void mem_free(const gapbuf_mirror *m, void *ptr, size_t size) {
    if (ptr != NULL) m->allocator.free(m->allocator.ctx, ptr, size);
}

gapbuf_mirror *gapbuf_mirror_new(const gapbuf *gb,
                                 const gapbuf_allocator *allocator) {
    gapbuf_allocator a = {default_alloc, default_free, NULL};
    if (allocator != NULL) a = *allocator;
    gapbuf_mirror *m = a.alloc(a.ctx, sizeof *m);
    if (m == NULL) return NULL;
    memset(m, 0, sizeof *m);
    m->gb = gb;
    m->stale = 1;
    m->edits = NULL;
    m->text = NULL;
    m->allocator = a;
    atomic_init(&m->lent, 0);
    m->copy = gapbuf_new(&a);
    if (m->copy == NULL) {
        a.free(a.ctx, m, sizeof *m);
        return NULL;
    }
    return m;
}

void gapbuf_mirror_free(gapbuf_mirror *mirror) {
    if (mirror == NULL) return;
    gapbuf_allocator a = mirror->allocator;
    gapbuf_free(mirror->copy);
    mem_free(mirror, mirror->edits, mirror->edit_cap * sizeof(edit));
    mem_free(mirror, mirror->text, mirror->text_cap);
    a.free(a.ctx, mirror, sizeof *mirror);
}

static void forget_edits(gapbuf_mirror *m, int stale) {
    m->edit_count = 0;
    m->text_n = 0;
    m->stale = stale;
}

/* Make room for need items in an array of *cap items, of which used are in use.
 * Returns the array, which might have moved, or NULL if an allocation fails.
 * add_edit keeps the sizes far below SIZE_MAX. */
static void *reserve(const gapbuf_mirror *m, void *array, size_t *cap,
                     size_t used, size_t need, size_t size) {
    if (need <= *cap) return array;
    size_t new_cap = need + need / 2 + 16;
    void *new_array = m->allocator.alloc(m->allocator.ctx, new_cap * size);
    if (new_array == NULL) return NULL;
    if (used > 0) memcpy(new_array, array, used * size);
    mem_free(m, array, *cap * size);
    *cap = new_cap;
    return new_array;
}

/* Add an edit to the list. Returns 0 if copying the whole text is better, or if
 * an allocation fails. */
static int add_edit(gapbuf_mirror *m, size_t start, size_t old_n,
                    const void *text, size_t n) {
    /* Beyond these limits, the list needs more time or memory than a copy. */
    size_t len = gapbuf_length(m->gb);
    if (m->edit_count >= 64 + len / 256 || n > len || m->text_n > len + 4096)
        return 0;

    if (n > 0) {
        uint8_t *to = reserve(m, m->text, &m->text_cap, m->text_n,
                              m->text_n + n, 1);
        if (to == NULL) return 0;
        m->text = to;
        memcpy(to + m->text_n, text, n);
        m->text_n += n;
    }
    /* Typing continues the last edit. */
    if (m->edit_count > 0 && old_n == 0) {
        edit *last = &m->edits[m->edit_count - 1];
        if (start == last->start + last->n) {
            last->n += n;
            return 1;
        }
    }
    edit *edits = reserve(m, m->edits, &m->edit_cap, m->edit_count,
                          m->edit_count + 1, sizeof *edits);
    if (edits == NULL) return 0;
    m->edits = edits;
    edits[m->edit_count++] = (edit){start, old_n, n};
    return 1;
}

void gapbuf_mirror_record(gapbuf_mirror *mirror, size_t start, size_t old_n,
                          const void *text, size_t n) {
    if (mirror->stale || (old_n == 0 && n == 0)) return;
    /* Check that this is the only edit since the last one that was recorded. */
    uint64_t version = gapbuf_version(mirror->gb);
    if (version != mirror->version + 1 ||
        !add_edit(mirror, start, old_n, text, n))
        forget_edits(mirror, 1);
    mirror->version = version;
}

/* Bring copy up to date. Returns 0 if an allocation fails. Then copy needs all
 * the text again. */
static int update(gapbuf_mirror *m) {
    gapbuf *copy = m->copy;
    if (m->stale) {
        if (gapbuf_delete(copy, 0, gapbuf_length(copy)) != GAPBUF_OK) return 0;
        size_t n;
        const uint8_t *p;
        for (size_t pos = 0; (p = gapbuf_chunk(m->gb, pos, &n)) != NULL;
             pos += n)
            if (gapbuf_insert(copy, pos, p, n) != GAPBUF_OK) return 0;
        return 1;
    }
    size_t text_at = 0;
    for (size_t i = 0; i < m->edit_count; i++) {
        const edit *e = &m->edits[i];
        const uint8_t *text = e->n > 0 ? m->text + text_at : NULL;
        if (gapbuf_replace(copy, e->start, e->old_n, text, e->n) != GAPBUF_OK)
            return 0;
        text_at += e->n;
    }
    return 1;
}

const gapbuf *gapbuf_mirror_take(gapbuf_mirror *mirror) {
    if (atomic_load_explicit(&mirror->lent, memory_order_acquire)) return NULL;
    uint64_t version = gapbuf_version(mirror->gb);
    if (version != mirror->version) forget_edits(mirror, 1);
    int updated = update(mirror);
    forget_edits(mirror, !updated);
    mirror->version = version;
    if (!updated) return NULL;
    /* No other thread uses the flag until it gets the copy. */
    atomic_store_explicit(&mirror->lent, 1, memory_order_relaxed);
    return mirror->copy;
}

void gapbuf_mirror_release(gapbuf_mirror *mirror) {
    atomic_store_explicit(&mirror->lent, 0, memory_order_release);
}
