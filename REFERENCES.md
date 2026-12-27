# References

Sources for the design of gapbuf, with the part of the library that each one
relates to.

## Text storage

- Charles Crowley.
  [Data Structures for Text Sequences](https://www.cs.unm.edu/~crowley/papers/sds.pdf).
  University of New Mexico, June 10, 1998.

  Compares arrays, gap buffers, linked lists, line spans, fixed-size buffers,
  and piece tables. Of the basic structures, it finds that only the gap buffer
  is a serious option for a general-purpose editor, but it recommends the piece
  table overall. It also suggests that callers ask for the longest contiguous
  span at a position instead of one item at a time. `gapbuf_chunk` works that
  way. The paper mentions a buffer with 2 gaps, but doesn't see an advantage in
  it. gapbuf uses more than one gap because it helps with edits that alternate
  between places.

- Troy Hinckley.
  [Text showdown: Gap Buffers vs Ropes](https://coredumped.dev/2023/08/09/text-showdown-gap-buffers-vs-ropes/).
  Core Dumped, August 9, 2023.

  Benchmarks a gap buffer against three Rust ropes. The gap buffer does well for
  local edits, memory use, and search. With 100 cursors, two of the ropes become
  faster when the cursors are more than about 1K apart. The sweep in
  `bench/bench.c`, which reverses the cursor order on every other keystroke,
  comes from this article. `bench/compare` repeats its benchmarks with gapbuf
  added.

- Peng Lyu.
  [Text Buffer Reimplementation](https://code.visualstudio.com/blogs/2018/03/23/text-buffer-reimplementation).
  Visual Studio Code blog, March 23, 2018.

  Explains why VS Code moved from an array of lines to a piece tree. Reading a
  line turned out to be the hottest operation, not editing. In gapbuf, finding
  the start and end of a line takes constant time. The article also reports that
  frequent calls between JavaScript and C++ cost more than the native code
  saved, which matters if you call gapbuf from a scripting language.

- Thorsten Ball, Nathan Sobo, Antonio Scandurra, and Max Brunsfeld.
  [Rope & SumTree](https://zed.dev/blog/zed-decoded-rope-sumtree).
  Zed's Blog, April 23, 2024.

  Explains Zed's rope, a tree of small text chunks that share nodes between
  versions. Zed uses it mainly for snapshots and concurrent access, which a gap
  buffer can provide only by copying the text. `bench/compare` includes it.

- Ivan Prikaznov.
  [The Hidden Complexity of Text Editors](https://prikaz98.github.io/Posts/The%20Hidden%20Complexity%20of%20Text%20Editors.html).
  December 24, 2026.

  A tour of how editors store, draw, and highlight text, with links to the source
  code of many of them. It points out that the work on top of the text is often
  slower than the text storage. The highlighting tasks in `bench/compare` test
  that, and vis and Vim are included because of this article.

- Cameron DaCamara.
  [Text Editor Data Structures](https://cdacamar.github.io/data%20structures/algorithms/benchmarking/text%20editors/c++/editor-data-structures/).

  Explains why its author chose a piece tree over a gap buffer and a rope, mostly
  for cheap undo. The result is
  [fredbuf](https://github.com/cdacamar/fredbuf), which `bench/compare` includes.
  The undo tasks there test that reason.

- vis, [text.c](https://github.com/martanne/vis/blob/master/text.c), and Vim,
  [memline.c](https://github.com/vim/vim/blob/master/src/memline.c).

  A piece table and a tree of blocks from real editors. `bench/compare` measures
  both.

- GNU Emacs 31.1.
  [src/insdel.c](https://github.com/emacs-mirror/emacs/blob/emacs-31.1/src/insdel.c).

  The gap buffer in Emacs. It has one gap and no line index. A comment there
  explains why the storage grows in proportion to the size of the text, with
  measurements for different steps. `bench/compare` measures these functions.

- Chris Wellons.
  [Gap Buffers Are Not Optimized for Multiple Cursors](https://nullprogram.com/blog/2017/09/07/).
  null program, September 7, 2017.

  Explains how each keystroke with multiple cursors moves the gap to every
  cursor in turn. The many-cursor benchmark in `bench/bench.c` measures this
  case.

## Line index

- Neil Hodgson.
  [Partitioning.h](https://github.com/mirror/scintilla/blob/master/src/Partitioning.h) and
  [SplitVector.h](https://github.com/mirror/scintilla/blob/master/src/SplitVector.h).
  Scintilla source code.

  Prior art for keeping line positions in a gap buffer of their own. Scintilla
  postpones position updates by recording 1 pending offset. gapbuf stores the
  entries after the gap as distances from the end of the text instead, so there's
  no pending state.

- Peter M. Fenwick.
  [A new data structure for cumulative frequency tables](https://doi.org/10.1002/spe.4380240306).
  Software: Practice and Experience, volume 24, issue 3, pages 327-336,
  March 1994.

  The tree that the original jax line index used. gapbuf doesn't use it.

## Unicode

- Unicode Consortium.
  [UAX #29: Unicode Text Segmentation](https://www.unicode.org/reports/tr29/).

  Defines the grapheme cluster rules that `gapbuf_grapheme.c` follows.
  `make unicode` runs the test file that Unicode publishes with it.

- [utf8proc](https://github.com/JuliaStrings/utf8proc).

  Supplies UTF-8 decoding and the grapheme break rules. The utf8proc version
  that you build with determines the Unicode version.
