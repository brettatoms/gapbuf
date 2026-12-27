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
- A pointer from `gapbuf_chunk` or `gapbuf_contiguous` is valid only until the
  next edit or call to `gapbuf_contiguous`.
- The buffer doesn't return memory to the system when text is deleted. Freeing
  the buffer returns all of it.
- There's no locking. Any number of threads can read at the same time, but an
  edit or a call to `gapbuf_contiguous` needs exclusive access.
- Undo, markers, and change notifications are up to your editor.

## Performance

| Operation | Cost |
|---|---|
| Edit at the gap | The number of bytes inserted, plus a binary search for a deletion |
| Edit elsewhere | The same, plus the distance that the gap moves |
| `gapbuf_line_start`, `gapbuf_line_end`, `gapbuf_byte_at`, `gapbuf_chunk` | Constant |
| `gapbuf_line_at` | A binary search over the lines |
| `gapbuf_contiguous` | Constant if the gap is outside the range. Otherwise, the distance from the gap to the nearer end of the range |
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

The following table compares gapbuf with three Rust ropes. Lower is better, and
the best result in each row is bold.

| Benchmark | gapbuf | crop 0.4.3 | ropey 2.0.0-beta.1 | Zed's rope |
|---|---|---|---|---|
| Replay a long editing session (automerge-paper) | **6.5 ms** | 8.4 ms | 12 ms | 1,580 ms |
| Replay a short editing session (friendsforever_flat) | 0.148 ms | **0.113 ms** | 0.184 ms | 15.6 ms |
| 100 cursors, 100 bytes apart | **30 µs** | 45 µs | 40 µs | 452 µs |
| 100 cursors, 6,000 bytes apart | 226 µs | **45 µs** | 54 µs | 3,330 µs |
| Load 256 MB | **11 ms** | 21 ms | 40 ms | 55 ms |
| Copy out 256 MB | **6.3 ms** | 23 ms | 28 ms | 48 ms |
| Regex search, 256 MB | **6.4 ms** | 90 ms | 67 ms | 55 ms |
| Snapshot, 256 MB | 6.3 ms | **4 ns** | **4 ns** | **4 ns** |
| Memory overhead after edits | **36%** | 71% | 81% | 352% |

Measured on December 27, 2026, on an Apple M3. In the cursor rows, each cursor
types 10 characters. [bench/ropes](bench/ropes/README.md) has the complete
results, which also cover jumprope, ropey 1, and another gap buffer. It explains
how to read the numbers and how to repeat the benchmark.

In short, gapbuf edits, loads, and searches quickly, but it can't take cheap
snapshots. If your editor needs an unchanging copy of a large file after every
keystroke, for example to parse it on another thread, consider a rope.

## References

[REFERENCES.md](REFERENCES.md) lists the papers, articles, and source code that
relate to the design.

## License

gapbuf is available under the [MIT license](LICENSE). `bench/ropes` contains
code from another project. For its license, see
[bench/ropes](bench/ropes/README.md#license).

## Development

To run the tests, the sanitizers, the C++ check, and the static analyzer, run
`make check`. To fuzz for 60 seconds, run `make fuzz`. To run the benchmarks,
run `make bench`. All of these need `utf8proc` and `pkg-config`. Fuzzing needs a
version of Clang that includes libFuzzer, which Apple's version doesn't.

On Linux, you can also run `make valgrind`. GitHub Actions runs all of these
except the benchmarks on every push to `master` and every pull request.

To run Unicode's own grapheme cluster tests, run `make unicode`. The first run
downloads the test file.

The fuzzer and the random test share `test/model.h`, which compares every query
with a plain byte array after each edit.
