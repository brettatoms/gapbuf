/* gapbuf_grapheme.h - move by user-perceived character through a gapbuf.
 *
 * This part is optional and needs utf8proc. Text is read as UTF-8 and split
 * into extended grapheme clusters (Unicode UAX #29). Each byte that isn't part
 * of a valid UTF-8 sequence is a cluster of its own.
 */
#ifndef GAPBUF_GRAPHEME_H
#define GAPBUF_GRAPHEME_H

#include "gapbuf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The end of the cluster that starts at pos, or the text length if pos is at
 * or past the end. pos is assumed to be a cluster boundary. */
size_t gapbuf_next_grapheme(const gapbuf *gb, size_t pos);

/* The last cluster boundary before pos, or 0 if pos is 0. pos can be any
 * position. A pos past the end is treated as the end. */
size_t gapbuf_prev_grapheme(const gapbuf *gb, size_t pos);

#ifdef __cplusplus
}
#endif

#endif
