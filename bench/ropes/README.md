# Compare gapbuf with Rust ropes

This benchmark repeats the ones from Troy Hinckley's article
[Text showdown: Gap Buffers vs Ropes](https://coredumped.dev/2023/08/09/text-showdown-gap-buffers-vs-ropes/)
with gapbuf added and with newer library versions.

## Run the benchmark

You need Rust, Git, and a C compiler.

```sh
./run.sh                  # All timings, about 10 minutes
./run.sh realworld_ascii  # One group
./run.sh memory           # Memory overhead
./run.sh test             # Replay the editing sessions and compare the text
```

The script clones
[rope-benches](https://github.com/CeleritasCelery/rope-benches) into
`build/rope-benches` and applies `gapbuf.patch`. It also fetches the rope from
[Zed](https://github.com/zed-industries/zed) into `build/zed`. To get stable results, close
other programs first.

## Results

Measured on December 27, 2026, on an Apple M3 with 16 GB of memory. Lower is
better. The versions are crop 0.4.3, jumprope 1.1.2, ropey 1.6.1,
ropey 2.0.0-beta.1, text-buffer at rune commit `3df4e5c`, and the rope from Zed
commit `653d9b9`. text-buffer is the gap buffer from the article.

| Benchmark | gapbuf | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed |
|---|---|---|---|---|---|---|---|
| Replay: automerge-paper | 6.5 ms | 8.3 ms | 8.4 ms | 11 ms | 18 ms | 12 ms | 1,580 ms |
| Replay: rustcode | 1.14 ms | 1.48 ms | 1.58 ms | 2.31 ms | 3.57 ms | 2.18 ms | 243 ms |
| Replay: sveltecomponent | 0.34 ms | 0.45 ms | 0.47 ms | 0.90 ms | 1.68 ms | 0.79 ms | 73 ms |
| Replay: seph-blog1 | 1.6 ms | 3.3 ms | 3.9 ms | 5.7 ms | 10 ms | 5.6 ms | 755 ms |
| Replay: friendsforever_flat | 0.148 ms | 0.177 ms | 0.113 ms | 0.277 ms | 0.324 ms | 0.184 ms | 15.6 ms |
| Load 256 MB from a string slice | 11 ms | 11 ms | 21 ms | 124 ms | 67 ms | 40 ms | 55 ms |
| Copy out 256 MB | 6.3 ms | 6.3 ms | 23 ms | 30 ms | 25 ms | 28 ms | 48 ms |
| Regex search, 256 MB | 6.4 ms | 6.6 ms | 90 ms | 54 ms | 39 ms, or 11 ms with regex-cursor | 67 ms | 55 ms |
| Snapshot, 1 MB | 16 µs | 16 µs | 4 ns | 369 µs | 4 ns | 4 ns | 4 ns |
| Snapshot, 256 MB | 6.3 ms | 6.3 ms | 4 ns | 104 ms | 4 ns | 4 ns | 4 ns |
| Memory overhead after opening 1 MB | 21% | 5% | 4% | 133% | 13% | 8% | 139% |
| Memory overhead after edits | 36% | 3% | 71% | 471% | 84% | 81% | 352% |

The next table shows 100 cursors that each type 10 characters into text with
40-byte lines, by the distance between the cursors. The Zed column applies all
the edits of a keystroke in one pass, as Zed's editor does:

| Distance | gapbuf | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed |
|---|---|---|---|---|---|---|---|
| 100 bytes | 30 µs | 32 µs | 45 µs | 67 µs | 76 µs | 40 µs | 452 µs |
| 1,000 bytes | 48 µs | 47 µs | 49 µs | 75 µs | 89 µs | 50 µs | 1,460 µs |
| 2,000 bytes | 80 µs | 77 µs | 40 µs | 89 µs | 93 µs | 51 µs | 2,660 µs |
| 6,000 bytes | 226 µs | 167 µs | 45 µs | 108 µs | 97 µs | 54 µs | 3,330 µs |

## How to read the results

- Zed's rope takes about 6 µs for each edit. That's slow in this table, but a
  person can't notice it. Each edit builds a new rope that shares most of its
  nodes with the old one.
- Zed's founders say in
  [Rope & SumTree](https://zed.dev/blog/zed-decoded-rope-sumtree) that
  concurrent access and snapshots matter more to them than the other
  differences between ropes and gap buffers. The snapshot rows show why: a
  gap buffer has to copy the text.
- This measures only Zed's rope. Zed's editor also keeps collaboration data for
  each edit.
- gapbuf, crop, ropey 2, and Zed take byte positions. The others take character
  positions, which costs them extra work in every edit.
- The libraries keep different indexes. For example, text-buffer counts
  characters as well as lines, and Zed also tracks UTF-16 lengths and the
  longest line.
- The crop and ropey 2 results for 256 MB searches vary by about 100% between
  samples. Except with regex-cursor, each search of a rope copies the whole text
  first.
- The regex search is the best case for a gap buffer, because the gap doesn't
  split the text. If the gap is in the middle, `gapbuf_contiguous` has to move it
  first.

## Differences from the original

- All libraries are at their latest versions, and ropey 2 and Zed's rope are
  added.
- The large tests use 256 MB instead of 1 GB, and fewer sizes are measured.
- `append` resets its position. The original inserts past the end of an empty
  buffer from the second pass on.
- Memory is counted by an allocator that all the libraries share, instead of by
  each library's own estimate.
- `snapshot` is new.
- `mc_lines` is new. The original cursor text has no newlines, which hides the
  cost of a gap buffer's line index.

## License

`gapbuf.patch` contains parts of rope-benches, which has the following license:

```text
ISC License

Copyright 2022 Joseph Gentle

Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby granted,
provided that the above copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
THIS SOFTWARE.
```

The benchmark also downloads and links to text-buffer and Zed's rope, which are
licensed under GPL-3.0-or-later. The gapbuf library doesn't use either of them.
