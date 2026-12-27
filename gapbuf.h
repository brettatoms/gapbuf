/* gapbuf.h - a gap buffer for text editors, with a built-in line index.
 *
 * Positions are byte offsets into the text, starting at 0. The gap is never
 * visible. Lines are numbered from 0 and separated by '\n'. A buffer always
 * has at least one line, and text that ends in '\n' has an empty last line.
 *
 * The buffer stores arbitrary bytes, including NUL and invalid UTF-8.
 *
 * Every function accepts any integer argument. An out-of-range value produces
 * the documented error result, never an out-of-bounds access. The gapbuf
 * pointer itself must be valid, except in gapbuf_free, which accepts NULL.
 *
 * Threads: functions that take a const gapbuf only read, so any number of
 * threads can call them at the same time. An edit needs exclusive access.
 */
#ifndef GAPBUF_H
#define GAPBUF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gapbuf gapbuf;

/* Returned by functions that produce a position or a line number when the
 * argument is out of range. */
#define GAPBUF_NPOS SIZE_MAX

typedef enum gapbuf_status {
    GAPBUF_OK = 0,
    GAPBUF_EINVAL, /* A range is out of bounds, or a required pointer is NULL. */
    GAPBUF_ENOMEM  /* An allocation failed, or the text would be too large. */
} gapbuf_status;

/* Memory functions. alloc returns memory aligned for any object type, or NULL
 * on failure. free receives the size that was passed to alloc. */
typedef struct gapbuf_allocator {
    void *(*alloc)(void *ctx, size_t size);
    void (*free)(void *ctx, void *ptr, size_t size);
    void *ctx;
} gapbuf_allocator;

/* Create an empty buffer. Pass NULL to use malloc and free. The allocator
 * struct is copied. Returns NULL if the allocation fails. */
gapbuf *gapbuf_new(const gapbuf_allocator *allocator);

/* The same, with a limit on the number of gaps in the storage. More gaps make
 * edits faster when they alternate between distant places, such as multiple
 * cursors. Fewer gaps keep the text in fewer pieces. The limit is adjusted to
 * the range from 1 to 4096. gapbuf_new uses GAPBUF_DEFAULT_GAPS. */
#define GAPBUF_DEFAULT_GAPS 32
gapbuf *gapbuf_new_with_gaps(const gapbuf_allocator *allocator,
                             size_t max_gaps);

void gapbuf_free(gapbuf *gb);

/* --- Edits ---
 *
 * An edit either succeeds completely or leaves the text unchanged.
 * text can point into the buffer itself, for example at a gapbuf_chunk result.
 */

/* Replace old_n bytes at start with n bytes of text. */
gapbuf_status gapbuf_replace(gapbuf *gb, size_t start, size_t old_n,
                             const void *text, size_t n);

/* Insert n bytes of text at pos. */
gapbuf_status gapbuf_insert(gapbuf *gb, size_t pos, const void *text, size_t n);

/* Delete n bytes at start. */
gapbuf_status gapbuf_delete(gapbuf *gb, size_t start, size_t n);

/* --- Reading --- */

/* Text length in bytes. */
size_t gapbuf_length(const gapbuf *gb);

/* A counter that increases by 1 with each edit that inserts or deletes at
 * least 1 byte. */
uint64_t gapbuf_version(const gapbuf *gb);

/* The byte at pos (0 to 255), or -1 if pos is out of range. */
int gapbuf_byte_at(const gapbuf *gb, size_t pos);

/* Copy n bytes at start into out, which must have room for n bytes. Doesn't
 * add a NUL terminator. */
gapbuf_status gapbuf_copy(const gapbuf *gb, size_t start, size_t n, void *out);

/* Return a pointer to the text at pos without copying, and set *n to the
 * number of bytes that are readable there. The number of chunks is at most 1
 * more than the limit on gaps. This loop visits all the text:
 *
 *     size_t n;
 *     const uint8_t *p;
 *     for (size_t pos = 0; (p = gapbuf_chunk(gb, pos, &n)) != NULL; pos += n)
 *         consume(p, n);
 *
 * Returns NULL and sets *n to 0 if pos is at or past the end of the text. The
 * pointer is valid until the next edit, even an edit that fails, or until the
 * next call to gapbuf_contiguous. */
const uint8_t *gapbuf_chunk(const gapbuf *gb, size_t pos, size_t *n);

/* Return a pointer to the n bytes at start, all in one piece. Use this for a
 * library that can't read text in chunks, such as many regex libraries.
 *
 * If there are gaps inside the range, this moves them out of it. That doesn't
 * change the text, the version, or any position, and it can't run out of
 * memory. But it isn't safe while another thread uses the buffer, and it makes
 * earlier pointers into the buffer invalid.
 *
 * Returns NULL if the range is out of bounds. If n is 0, the pointer isn't
 * NULL, but there's nothing to read there. The text has no NUL terminator. The
 * pointer is valid until the next edit or call to gapbuf_contiguous. */
const uint8_t *gapbuf_contiguous(gapbuf *gb, size_t start, size_t n);

/* --- Lines --- */

size_t gapbuf_line_count(const gapbuf *gb);

/* The line that contains pos. The end of the text is a valid pos. A '\n'
 * belongs to the line that it ends. */
size_t gapbuf_line_at(const gapbuf *gb, size_t pos);

/* The position of the first byte of line. */
size_t gapbuf_line_start(const gapbuf *gb, size_t line);

/* The position of the '\n' that ends line, or the text length for the last
 * line. */
size_t gapbuf_line_end(const gapbuf *gb, size_t line);

#ifdef __cplusplus
}
#endif

#endif
