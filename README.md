# gapbuf

A *fast* gap buffer for text editors, written in C11. It stores text as bytes,
keeps an index of lines up to date with every edit, and can move by
user-perceived character (grapheme cluster). See how it
[compares with other editors and libraries](#comparison-with-other-editors-and-libraries).

## Add gapbuf to a project

Copy the files that you need into your project and compile them:

| Files | Provides | Depends on |
|---|---|---|
| `gapbuf.h`, `gapbuf.c` | Text storage, edits, and lines | The C standard library |
| `gapbuf_grapheme.h`, `gapbuf_grapheme.c` | Movement by grapheme cluster | `gapbuf` and [utf8proc](https://github.com/JuliaStrings/utf8proc) |
| `gapbuf_mirror.h`, `gapbuf_mirror.c` | Snapshots for background threads | `gapbuf` and C11 atomics |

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

The header files document every function.

## Read the text on another thread

Slow work, such as parsing or saving, often runs on a background thread. It needs
a snapshot: a version of the text that doesn't change while a person continues to
type. Copying the whole text for each snapshot is slow in a large file.

A `gapbuf_mirror` avoids that. It keeps a second buffer, and brings it up to date
by repeating only the edits since the last snapshot. On the thread that edits,
record each edit and take snapshots:

```c
gapbuf_mirror *mirror = gapbuf_mirror_new(gb, NULL);

/* After each edit: */
if (gapbuf_insert(gb, pos, "x", 1) == GAPBUF_OK)
    gapbuf_mirror_record(mirror, pos, 0, "x", 1);

/* When there's work to do: */
const gapbuf *snapshot = gapbuf_mirror_take(mirror);
if (snapshot != NULL) start_parser(snapshot);
```

When the background thread is done with the snapshot, it calls
`gapbuf_mirror_release(mirror)`. Until then, `gapbuf_mirror_take` returns `NULL`,
and you can continue to edit.

Typing a character and taking a snapshot takes about 28 ns in a file of any size.
Copying the text instead takes 59 µs for 100,000 lines. The mirror uses as much
memory as a second copy of the text. For tasks that need different versions at
the same time, use one mirror for each task.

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
  edit or a call to `gapbuf_contiguous` needs exclusive access. To read while you
  edit, use a `gapbuf_mirror`.
- Undo, markers, and change notifications are up to your editor.

## Performance

| Operation | Cost |
|---|---|
| Edit at a gap | The number of bytes inserted, plus a binary search for most deletions |
| Edit elsewhere | The same, plus the distance to the nearest gap |
| `gapbuf_line_start`, `gapbuf_line_end`, `gapbuf_byte_at`, `gapbuf_chunk` | A binary search over the gaps |
| `gapbuf_line_at` | A binary search over the lines |
| `gapbuf_contiguous` | Constant if there's no gap inside the range. Otherwise, at most the length of the range |
| `gapbuf_next_grapheme`, `gapbuf_prev_grapheme` | The length of the cluster, or of the whole run for a run of flag emoji |

The first insert into an empty buffer reserves about 6% of spare room. When the
spare room runs out, one edit copies all the text to storage that's about 1/8
larger. The line index uses 8 bytes for each line on a 64-bit system,
plus room to grow.

### More than one gap

A classic gap buffer has one gap, which has to move to each edit. That's slow
when edits alternate between distant places. In gapbuf, a gap that moves more
than 4,096 bytes leaves a gap of 64 bytes at its old place, and an edit uses the
nearest gap. The next edit at the old place then moves almost nothing.

This helps most with code and markup, where one action often changes several
places. The following table shows the average time for each edit with a limit of
1 gap and with the default limit of 32:

| Session | 1 gap | 32 gaps |
|---|---|---|
| C: comment out blocks, add includes, rename symbols | 107 ns | **37 ns** |
| Lisp: wrap and reindent forms, rename symbols | 77 ns | **30 ns** |
| HTML: rename paired tags, rename symbols | 178 ns | **45 ns** |
| Markdown: align tables, add reference links | 39 ns | **29 ns** |

The files have 60 KB to 144 KB of text. In these sessions, 8 gaps are almost as
good as 32, and more than 32 don't help. To try your own files, generate sessions
with `bench/sessions.py` and replay them with `bench/replay.c`.

To change the limit, call `gapbuf_new_with_gaps`:

- For more than 32 cursors that are far apart, raise the limit to at least the
  number of cursors. Beyond the limit, a gap has to travel between cursors.
- To keep the text in at most 2 pieces, set the limit to 1.

### Comparison with other editors and libraries

The following table compares gapbuf with other data structures for text, using
tasks that an editor does. The file is a C source file from Emacs with 40,000
lines (1.3 MB). Lower is better, and the best result in each row is bold.

| Task | gapbuf | Emacs 31.1 | text-buffer | crop | ropey 2 | Zed |
|---|---|---|---|---|---|---|
| Structure | Gaps | Gap | Gap | Rope | Rope | Rope |
| Finds lines quickly | Yes | No | No | Yes | Yes | Yes |
| Moves by visible character | Yes | No | No | Yes | No | Yes |
| Type 100 characters, and redraw 50 lines after each | **12 µs** | 36 µs | 40 µs | 20 µs | 24 µs | 966 µs |
| Type 100 characters, and get the line and column | **6 µs** | 14,800 µs | 14,800 µs | 7 µs | 9 µs | 943 µs |
| Type 100 characters, and take a snapshot after each | 1,950 µs | 1,960 µs | 2,890 µs | **18 µs** | 24 µs | 937 µs |
| The same with a `gapbuf_mirror` | 23 µs | – | – | – | – | – |
| Type 100 characters while output arrives at the end | 38 µs | 2,080 µs | 3,140 µs | **8 µs** | 11 µs | 1,330 µs |
| Go to 100 lines, and show each one | **10 µs** | 10,400 µs | 10,400 µs | 20 µs | 22 µs | 30 µs |
| Page through the whole file | **66 µs** | 303 µs | 313 µs | 139 µs | 154 µs | 223 µs |
| Find 3,240 matches | **55 µs** | **55 µs** | **54 µs** | 86 µs | 88 µs | 399 µs |
| Replace 3,240 matches | 208 µs | **87 µs** | 330 µs | 453 µs | 610 µs | 37,600 µs |
| Indent 1,000 lines | 54 µs | **28 µs** | 71 µs | 93 µs | 107 µs | 11,100 µs |
| Move a line down 100 times | **10 µs** | **10 µs** | 19 µs | 31 µs | 43 µs | 2,090 µs |
| Paste 3,000 lines, undo, and redo | 38 µs | 24 µs | 28 µs | **12 µs** | 45 µs | 133 µs |
| Open the file | 85 µs | **19 µs** | 35 µs | 69 µs | 138 µs | 320 µs |
| Memory overhead after edits | 35% | **2%** | 3% | 71% | 81% | 352% |

Measured on December 27, 2026, on an Apple M3. To read these numbers correctly,
note the following:

- The first snapshot row copies the text for the gap buffers. A `gapbuf_mirror`
  avoids the copy.
- The Emacs column measures only the gap functions from Emacs. It and text-buffer
  can't look up lines, so the benchmark counts newlines from the start of the
  file. The real Emacs avoids some of that work by remembering earlier results.
- Zed's editor applies all the edits of one command together, which is faster than
  the separate edits in this benchmark.
- A person can't notice most of these differences. A screen that refreshes 60
  times a second has 16,000 µs for each frame.

[bench/compare](bench/compare/README.md) has more results, including recorded
editing sessions, multiple cursors, and very large files. It also shows how to
repeat the benchmark.

To choose a data structure, consider the following:

- **gapbuf** suits editors that look up lines and redraw after every keystroke,
  and that edit code and markup.
- **A gap buffer without a line index**, like the one in Emacs, uses less memory
  and loads faster. Finding a line then means scanning the text.
- **A rope** suits editors that keep many versions of a large file at the same
  time, or that have many cursors far apart.

## References

[REFERENCES.md](REFERENCES.md) lists the papers, articles, and source code that
relate to the design.

## License

gapbuf is available under the [MIT license](LICENSE). `bench/compare` contains
code from other projects. For their licenses, see
[bench/compare](bench/compare/README.md#licenses).

## Development

To run the tests, the sanitizers (including ThreadSanitizer), the C++ check, and
the static analyzer, run `make check`. To fuzz for 60 seconds, run `make fuzz`. To run the benchmarks,
run `make bench`. All of these need `utf8proc` and `pkg-config`. Fuzzing needs a
version of Clang that includes libFuzzer, which Apple's version doesn't.

On Linux, you can also run `make valgrind`. GitHub Actions runs all of these
except the benchmarks on every push to `master` and every pull request.

To run Unicode's own grapheme cluster tests, run `make unicode`. The first run
downloads the test file.

The fuzzer and the random test share `test/model.h`, which compares every query
with a plain byte array after each edit.
