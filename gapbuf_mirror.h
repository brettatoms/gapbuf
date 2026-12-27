/* gapbuf_mirror.h - read a gapbuf on another thread while you edit it.
 *
 * This part is optional and needs C11 atomics.
 *
 * A mirror is a second buffer that follows the first one. A background task,
 * such as a parser or a save, reads the mirror's copy of the text while you
 * continue to edit yours. The next snapshot applies only the edits that were
 * made in the meantime, so its cost depends on how much you typed and not on
 * the size of the text.
 *
 *     On the thread that edits:
 *
 *         gapbuf_replace(gb, start, old_n, text, n);
 *         gapbuf_mirror_record(mirror, start, old_n, text, n);
 *         ...
 *         const gapbuf *snapshot = gapbuf_mirror_take(mirror);
 *         if (snapshot != NULL) start_task(snapshot);
 *
 *     On the background thread, when the task is done:
 *
 *         gapbuf_mirror_release(mirror);
 *
 * A mirror has one snapshot at a time. For tasks that need different versions
 * of the text at the same time, use one mirror for each task, and record each
 * edit in all of them.
 *
 * Threads: call every function except gapbuf_mirror_release on the thread that
 * edits the buffer.
 */
#ifndef GAPBUF_MIRROR_H
#define GAPBUF_MIRROR_H

#include "gapbuf.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gapbuf_mirror gapbuf_mirror;

/* Create a mirror of gb, which must exist for as long as the mirror does. Pass
 * NULL to use malloc and free. The first snapshot copies the text. Returns NULL
 * if an allocation fails. */
gapbuf_mirror *gapbuf_mirror_new(const gapbuf *gb,
                                 const gapbuf_allocator *allocator);

/* Free the mirror and its copy of the text, but not the buffer that it follows.
 * The snapshot must have been released. Accepts NULL. */
void gapbuf_mirror_free(gapbuf_mirror *mirror);

/* Record an edit right after the same edit in the buffer succeeded. text can't
 * point into the buffer, because the edit might have moved it.
 *
 * This can't fail. If you don't record an edit, or if there's no memory to
 * record it, the next snapshot copies the whole text instead. */
void gapbuf_mirror_record(gapbuf_mirror *mirror, size_t start, size_t old_n,
                          const void *text, size_t n);

/* Return a buffer with the current text, which doesn't change until you release
 * it. Pass it to another thread in a way that synchronizes the threads, such as
 * creating the thread or using a mutex. Any number of threads can read it.
 *
 * Returns NULL if the last snapshot hasn't been released, or if an allocation
 * fails. In both cases, try again later. */
const gapbuf *gapbuf_mirror_take(gapbuf_mirror *mirror);

/* Release the snapshot after the last use of it. You can call this on any
 * thread. */
void gapbuf_mirror_release(gapbuf_mirror *mirror);

#ifdef __cplusplus
}
#endif

#endif
