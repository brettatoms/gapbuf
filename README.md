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

| Task | gapbuf | Emacs | fredbuf | Vim | crop | Zed |
|---|---|---|---|---|---|---|
| Structure | Gaps | Gap | Piece tree | Tree of blocks | Rope | Rope |
| Finds lines quickly | Yes | No | Yes | Yes | Yes | Yes |
| Moves by visible character | Yes | No | No | Partly | Yes | Yes |
| Type 100 characters, and redraw 50 lines after each | **11 µs** | 36 µs | 68 µs | 206 µs | 20 µs | 958 µs |
| Type 100 characters, and tokenize 50 lines after each | **198 µs** | 218 µs | 248 µs | 402 µs | 201 µs | 1,180 µs |
| Type 100 characters, and get the line and column | **6 µs** | 14,600 µs | 53 µs | 92 µs | 7 µs | 939 µs |
| Type 100 characters, and take a snapshot after each | 1,950 µs | 1,950 µs | 54 µs | 98,200 µs | **18 µs** | 928 µs |
| The same with a `gapbuf_mirror` | 24 µs | – | – | – | – | – |
| Type 100 characters while output arrives at the end | 38 µs | 2,070 µs | 99 µs | 91 µs | **8 µs** | 1,320 µs |
| Go to 100 lines, and show each one | **9 µs** | 10,100 µs | 10 µs | 204 µs | 20 µs | 32 µs |
| Page through the whole file | **67 µs** | 275 µs | 75 µs | 1,590 µs | 139 µs | 231 µs |
| Find 3,240 matches | **55 µs** | **55 µs** | 57 µs | 2,070 µs | 85 µs | 405 µs |
| Replace 3,240 matches | 209 µs | **84 µs** | 15,100 µs | 4,160 µs | 441 µs | 38,500 µs |
| Indent 1,000 lines | 55 µs | **27 µs** | 3,580 µs | 916 µs | 93 µs | 11,200 µs |
| Move a line down 100 times | **10 µs** | **10 µs** | 262 µs | 358 µs | 30 µs | 2,080 µs |
| Paste 3,000 lines, remove them, and paste again | 39 µs | 23 µs | 102 µs | 492 µs | **12 µs** | 132 µs |
| Undo and redo a replacement of 3,240 matches | 345 µs | 147 µs | **0.3 µs** | 8,210 µs | 769 µs | 75,900 µs |
| Undo and redo 1,000 edits, one at a time | 1,050 µs | 6,360 µs | 151 µs | 1,390 µs | **139 µs** | 24,200 µs |
| Open the file | 80 µs | **19 µs** | 622 µs | 1,300 µs | 65 µs | 357 µs |

These tasks leave out most of the work in a real editor. For example, updating a
Tree-sitter syntax tree and finding the highlights on the screen takes about
3,250 µs after each keystroke in this file, whichever structure stores the text.

Measured on December 27, 2026, on an Apple M3. To read these numbers correctly,
note the following:

- The first snapshot row copies the text for the gap buffers. A `gapbuf_mirror`
  avoids the copy.
- The Emacs column measures only the gap functions from Emacs 31.1. They can't look
  up lines, so the benchmark counts newlines from the start of the file. The real
  Emacs avoids some of that work by remembering earlier results.
- fredbuf is a C++ piece tree based on the one in VS Code. It keeps old versions of
  the text for undo, and its times include that.
- For undo, fredbuf returns to an old version. The others make the opposite edits,
  as most editors do. A rope can also keep a snapshot for each undo step.
- Vim stores separate lines, and the benchmark uses byte positions. Its times
  include conversions that Vim itself often doesn't need, because it knows the
  line and column of the cursor.
- Zed's editor applies all the edits of one command together, which is faster than
  the separate edits in this benchmark.
- A person can't notice most of these differences. A screen that refreshes 60
  times a second has 16,000 µs for each frame.

[bench/compare](bench/compare/README.md) has more results, including five more
libraries, recorded editing sessions, multiple cursors, and very large files. It also shows how to
repeat the benchmark.

To choose a data structure, consider the following:

- **gapbuf** suits editors that look up lines and redraw after every keystroke,
  and that edit code and markup.
- **A gap buffer without a line index**, like the one in Emacs, uses less memory
  and loads faster. Finding a line then means scanning the text.
- **A piece tree** suits editors that need cheap undo and cheap snapshots, and that
  can accept slower edits. A simple piece table, like the one in vis, also has
  cheap undo, but many scattered edits make every later edit slower.
- **A rope** suits editors that keep many versions of a large file at the same
  time, or that have many cursors far apart.

## Design tradeoffs

gapbuf aims to be the fastest at what an editor does after each keystroke, to depend on
nothing, and to work everywhere. It doesn't fully meet these goals in the following cases:

- **Other structures are faster at some tasks.** Ropes and piece trees take snapshots, and
  some undo steps, faster, because they can share text between versions. A gap buffer changes
  its text in place, which keeps the text in few pieces and makes it fast to read. For
  snapshots, use a `gapbuf_mirror`. The
  [comparison](#comparison-with-other-editors-and-libraries) lists every task that gapbuf
  loses.
- **The line index costs memory and time.** It uses 8 bytes for each line on a 64-bit system,
  and makes opening a file and replacing many matches slower than in Emacs. In return, finding
  a line doesn't need a scan of the text.
- **Movement by grapheme cluster needs utf8proc,** because the rules depend on Unicode's
  tables. This part is optional, and the rest of the library doesn't need it.
- **SIMD is used only to find line breaks,** on ARM64 and x86 with SSE2. Other processors use
  `memchr`, with the same results.
- **Windows is untested.** The code compiles for Windows with Zig's C compiler, but the tests
  haven't run there. Microsoft's compiler hasn't been tried. The tests also don't run on
  32-bit systems.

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
