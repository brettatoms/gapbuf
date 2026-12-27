# gapbuf

A gap buffer for text editors, written in C11. It stores text as bytes, keeps
an index of lines up to date with every edit, and can move by user-perceived
character (grapheme cluster).

## Add gapbuf to a project

Copy the files that you need into your project and compile them:

| Files | Provides | Depends on |
|---|---|---|
| `gapbuf.h`, `gapbuf.c` | Text storage, edits, and lines | The C standard library |
| `gapbuf_grapheme.h`, `gapbuf_grapheme.c` | Movement by grapheme cluster | `gapbuf` and [utf8proc](https://github.com/JuliaStrings/utf8proc) |

To build static libraries instead, run `make`. The headers also work from C++.

## Example

The following program edits a buffer and prints its second line:

```c
#include "gapbuf.h"
#include <stdio.h>

int main(void) {
    gapbuf *gb = gapbuf_new(NULL);
    if (gb == NULL) return 1;
    if (gapbuf_insert(gb, 0, "one\ntwo\nthree", 13) != GAPBUF_OK) return 1;
    if (gapbuf_replace(gb, 4, 3, "2", 1) != GAPBUF_OK) return 1;

    size_t end = gapbuf_line_end(gb, 1);
    for (size_t pos = gapbuf_line_start(gb, 1); pos < end; pos++)
        putchar(gapbuf_byte_at(gb, pos)); /* Prints 2. */
    putchar('\n');

    gapbuf_free(gb);
    return 0;
}
```

`gapbuf.h` and `gapbuf_grapheme.h` document every function.

## Behavior to know about

- Positions are byte offsets, not character counts.
- Only `\n` ends a line. In a file with `\r\n` line endings, the `\r` is part of
  the line's text.
- An edit either succeeds completely or leaves the text unchanged, even when
  memory runs out.
- An out-of-range position returns an error. It never reads or writes out of
  bounds.
- A pointer from `gapbuf_chunk` is valid only until the next edit.
- The buffer doesn't return memory to the system when text is deleted. Freeing
  the buffer returns all of it.
- There's no locking. Any number of threads can read at the same time, but an
  edit needs exclusive access.
- Undo, markers, and change notifications are up to your editor.

## Performance

| Operation | Cost |
|---|---|
| Edit at the gap | The number of bytes inserted, plus a binary search for a deletion |
| Edit elsewhere | The same, plus the distance that the gap moves |
| `gapbuf_line_start`, `gapbuf_line_end`, `gapbuf_byte_at`, `gapbuf_chunk` | Constant |
| `gapbuf_line_at` | A binary search over the lines |
| `gapbuf_next_grapheme`, `gapbuf_prev_grapheme` | The length of the cluster, or of the whole run for a run of flag emoji |

The first insert into an empty buffer reserves about 6% of spare room. When the
text outgrows its storage, one edit copies all of it to storage that's about 1.5
times as large. The line index uses 8 bytes for each line on a 64-bit system,
plus room to grow.

Edits that jump between random places in a large file are the weak spot of any
gap buffer, because each jump moves the text in between.

### Multiple cursors

Make one edit for each cursor. To save time, reverse the order in which you
visit the cursors on every other keystroke, so that the gap doesn't return to
the first cursor each time. Remember that each edit shifts the cursors after it.

The number of cursors matters less than the distance between them. The
many-cursor results from `make bench` show both effects.

### Comparison with ropes

[bench/ropes](bench/ropes/README.md) compares gapbuf with crop, jumprope, ropey,
and another gap buffer.

## References

[REFERENCES.md](REFERENCES.md) lists the papers, articles, and source code that
relate to the design.

## Development

To run the tests, the sanitizers, the C++ check, and the static analyzer, run
`make check`. To fuzz for 60 seconds, run `make fuzz`. To run the benchmarks,
run `make bench`. All of these need `utf8proc` and `pkg-config`. Fuzzing needs a
version of Clang that includes libFuzzer, which Apple's version doesn't.

The fuzzer and the random test share `test/model.h`, which compares every query
with a plain byte array after each edit.
