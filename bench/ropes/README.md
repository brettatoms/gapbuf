# Compare gapbuf with Rust ropes

This benchmark repeats the ones from Troy Hinckley's article
[Text showdown: Gap Buffers vs Ropes](https://coredumped.dev/2023/08/09/text-showdown-gap-buffers-vs-ropes/)
with gapbuf added and with newer library versions.

## Run the benchmark

You need Rust, Git, and a C compiler.

```sh
./run.sh                  # All timings, about 8 minutes
./run.sh realworld_ascii  # One group
./run.sh memory           # Memory overhead
./run.sh test             # Replay the editing sessions and compare the text
```

The script clones
[rope-benches](https://github.com/CeleritasCelery/rope-benches) into
`build/rope-benches` and applies `gapbuf.patch`. To get stable results, close
other programs first.

## Results

Measured on December 27, 2026, on an Apple M3 with 16 GB of memory. Lower is
better. The versions are crop 0.4.3, jumprope 1.1.2, ropey 1.6.1,
ropey 2.0.0-beta.1, and text-buffer at rune commit `3df4e5c`. text-buffer is the
gap buffer from the article.

| Benchmark | gapbuf | text-buffer | crop | jumprope | ropey 1 | ropey 2 |
|---|---|---|---|---|---|---|
| Replay: automerge-paper | 6.0 ms | 8.3 ms | 8.3 ms | 10.6 ms | 18.5 ms | 12.2 ms |
| Replay: rustcode | 1.13 ms | 1.46 ms | 1.58 ms | 2.32 ms | 3.60 ms | 2.17 ms |
| Replay: sveltecomponent | 0.33 ms | 0.46 ms | 0.47 ms | 0.90 ms | 1.69 ms | 0.78 ms |
| Replay: seph-blog1 | 1.6 ms | 3.3 ms | 3.9 ms | 5.7 ms | 10.2 ms | 5.6 ms |
| Replay: friendsforever_flat | 0.147 ms | 0.176 ms | 0.119 ms | 0.281 ms | 0.357 ms | 0.179 ms |
| Load 256 MB from a string slice | 11.6 ms | 11.4 ms | 21 ms | 134 ms | 70 ms | 39 ms |
| Copy out 256 MB | 6.4 ms | 6.4 ms | 25 ms | 31 ms | 30 ms | 31 ms |
| Regex search, 256 MB | 5.8 ms | 6.1 ms | 63 ms | 73 ms | 78 ms, or 12 ms with regex-cursor | 71 ms |
| Memory overhead after opening 1 MB | 21% | 5% | 4% | 133% | 13% | 8% |
| Memory overhead after edits | 36% | 3% | 71% | 471% | 84% | 81% |

The next table shows 100 cursors that each type 10 characters into text with
40-byte lines, by the distance between the cursors:

| Distance | gapbuf | text-buffer | crop | jumprope | ropey 1 | ropey 2 |
|---|---|---|---|---|---|---|
| 100 bytes | 30 µs | 31 µs | 45 µs | 67 µs | 78 µs | 40 µs |
| 1,000 bytes | 50 µs | 46 µs | 49 µs | 71 µs | 89 µs | 49 µs |
| 2,000 bytes | 83 µs | 76 µs | 39 µs | 83 µs | 92 µs | 51 µs |
| 6,000 bytes | 227 µs | 169 µs | 44 µs | 107 µs | 96 µs | 55 µs |

## How to read the results

- gapbuf, crop, and ropey 2 take byte positions. The others take character
  positions, which costs them extra work in every edit.
- The libraries keep different indexes. For example, text-buffer counts
  characters as well as lines.
- The rope results for 256 MB searches vary by about 100% between samples.
  Except with regex-cursor, each search copies the whole text first.
- The regex search is the best case for a gap buffer, because the gap doesn't
  split the text. If the gap is in the middle, both gap buffers need to move it
  or copy the text first.
- Ropes also offer cheap snapshots, which none of these benchmarks measure.

## Differences from the original

- All libraries are at their latest versions, and ropey 2 is added.
- The large tests use 256 MB instead of 1 GB, and fewer sizes are measured.
- `append` resets its position. The original inserts past the end of an empty
  buffer from the second pass on.
- Memory is counted by an allocator that all the libraries share, instead of by
  each library's own estimate.
- `mc_lines` is new. The original cursor text has no newlines, which hides the
  cost of a gap buffer's line index.
