# Compare gapbuf with other data structures for text

This benchmark runs the same edits, searches, and copies on several gap buffers
and ropes. It started from the one in Troy Hinckley's article
[Text showdown: Gap Buffers vs Ropes](https://coredumped.dev/2023/08/09/text-showdown-gap-buffers-vs-ropes/).

| Name | Structure | Positions | Finds lines | Moves by visible character |
|---|---|---|---|---|
| gapbuf | Array with up to 32 gaps | Bytes | Yes | Yes |
| [Emacs](https://github.com/emacs-mirror/emacs) 31.1 | Array with 1 gap | Bytes in this benchmark | No | No |
| [text-buffer](https://github.com/CeleritasCelery/rune), commit `3df4e5c` | Array with 1 gap, and a tree of character counts | Characters | No | No |
| [crop](https://github.com/nomad/crop) 0.4.3 | Rope | Bytes | Yes | Yes |
| [jumprope](https://github.com/josephg/jumprope-rs) 1.1.2 | Skip list | Characters | No, although it counts them internally | No |
| [ropey](https://github.com/cessen/ropey) 1.6.1 | Rope | Characters | Yes | No |
| [vis](https://github.com/martanne/vis), commit `739d21b` | Piece table, in a linked list | Bytes | No | Partly, by combining marks |
| [fredbuf](https://github.com/cdacamar/fredbuf), commit `0fe604a` | Piece tree, based on the one in VS Code | Bytes | Yes | No |
| [Vim](https://github.com/vim/vim) 9.2.1607 | Tree of blocks of lines | Lines and columns | Yes | Partly, by combining marks |
| ropey 2.0.0-beta.1 | Rope | Bytes | Yes | No |
| [Zed](https://github.com/zed-industries/zed), commit `653d9b9` | Rope | Bytes | Yes | Within a chunk |

## Run the benchmark

You need Rust, Git, Python, `curl`, `utf8proc`, `pkg-config`, `make`, `ncurses`, and C
and C++ compilers.

```sh
./run.sh                # All timings, about 15 minutes
./run.sh editor_tasks   # One group
./run.sh memory         # Memory overhead
./run.sh test           # Check that the libraries produce the right text
```

The script downloads what it needs into `build`. To get stable results, close
other programs first.

## Results

Measured on December 27, 2026, on an Apple M3 with 16 GB of memory. Lower is
better.

Tasks that an editor does, on a C source file from Emacs with 40,000 lines
(1.3 MB). The file has a few edits before each task, so that no library is in its
best state:

| Task | gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed | vis | Vim | fredbuf |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `open_file` | 85 µs | 19 µs | 35 µs | 69 µs | 445 µs | 293 µs | 138 µs | 320 µs | 19 µs | 1,300 µs | 622 µs |
| `type_and_redraw` | 12 µs | 36 µs | 40 µs | 20 µs | 43 µs | 53 µs | 24 µs | 966 µs | 31 µs | 206 µs | 68 µs |
| `type_and_tokenize` | 198 µs | 218 µs | 221 µs | 201 µs | 227 µs | 234 µs | 207 µs | 1,180 µs | 211 µs | 402 µs | 248 µs |
| `type_with_line_number` | 6 µs | 14,800 µs | 14,800 µs | 7 µs | 4,680 µs | 24 µs | 9 µs | 943 µs | 158 µs | 92 µs | 53 µs |
| `type_with_snapshots` | 1,950 µs | 1,960 µs | 2,890 µs | 18 µs | 46,400 µs | 33 µs | 24 µs | 937 µs | 4,080 µs | 98,200 µs | 54 µs |
| `type_while_output_arrives` | 38 µs | 2,080 µs | 3,140 µs | 8 µs | 12 µs | 19 µs | 11 µs | 1,330 µs | 23 µs | 91 µs | 99 µs |
| `go_to_lines` | 10 µs | 10,400 µs | 10,400 µs | 20 µs | 2,980 µs | 57 µs | 22 µs | 30 µs | 5,590 µs | 204 µs | 10 µs |
| `page_through` | 66 µs | 303 µs | 313 µs | 139 µs | 446 µs | 425 µs | 154 µs | 223 µs | 359 µs | 1,590 µs | 75 µs |
| `find_all` | 55 µs | 55 µs | 54 µs | 86 µs | 159 µs | 88 µs | 88 µs | 399 µs | 60 µs | 2,070 µs | 57 µs |
| `replace_all` | 208 µs | 87 µs | 330 µs | 453 µs | 594 µs | 769 µs | 610 µs | 37,600 µs | 32,400 µs | 4,160 µs | 15,100 µs |
| `indent_lines` | 54 µs | 28 µs | 71 µs | 93 µs | 214 µs | 245 µs | 107 µs | 11,100 µs | 2,610 µs | 916 µs | 3,580 µs |
| `move_line_down` | 10 µs | 10 µs | 19 µs | 31 µs | 47 µs | 77 µs | 43 µs | 2,090 µs | 2,030 µs | 358 µs | 262 µs |
| `paste_and_remove` | 38 µs | 24 µs | 28 µs | 12 µs | 71 µs | 51 µs | 45 µs | 133 µs | 3 µs | 492 µs | 102 µs |

The typing tasks type 100 characters in the middle of the file. `src/editor.rs`,
which `harness.patch` adds, describes each task. gapbuf's time for `open_file`
varies between 65 µs and 90 µs from run to run. With a `gapbuf_mirror`,
`type_with_snapshots` takes 23 µs instead of 1,950 µs.

Undoing and redoing 1 command that replaced 3,240 matches, and 1,000 commands that
each inserted 1 character somewhere else:

| Task | gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed | vis | Vim | fredbuf |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `big_command` | 345 µs | 147 µs | 631 µs | 769 µs | 701 µs | 1,300 µs | 1,010 µs | 75,900 µs | 43 µs | 8,210 µs | 0.3 µs |
| `many_commands` | 1,050 µs | 6,360 µs | 9,790 µs | 139 µs | 308 µs | 164 µs | 153 µs | 24,200 µs | 7 µs | 1,390 µs | 151 µs |

Highlighting with Tree-sitter: type 20 characters, and after each one, update the
syntax tree of the whole file and find the highlights on the screen:

| gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed | vis | Vim | fredbuf |
|---|---|---|---|---|---|---|---|---|---|---|
| 65 ms | 65 ms | 65 ms | 65 ms | 65 ms | 66 ms | 65 ms | 67 ms | 65 ms | 83 ms | 66 ms |

Pressing an arrow key 1,000 times, for the libraries that can move by visible
character (grapheme cluster):

| Task | gapbuf | crop | Zed |
|---|---|---|---|
| Move right through C code | 3 µs | 181 µs | 54 µs |
| Move left through C code | 4 µs | 194 µs | 28 µs |
| Move right through mixed text | 22 µs | 192 µs | 79 µs |
| Move left through mixed text | 66 µs | 178 µs | 53 µs |

The mixed text has emoji, flags, accented letters, and Asian scripts. gapbuf and
crop find the same characters in it. Zed's rope looks at one chunk of up to 128
bytes at a time, so it splits some characters that cross from one chunk to the
next.

Recorded sessions, in which people type a document or a program from the start:

| Session | gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed | vis | Vim | fredbuf |
|---|---|---|---|---|---|---|---|---|---|---|---|
| automerge-paper | 6.6 ms | 5.0 ms | 8.4 ms | 11.2 ms | 11.7 ms | 18.6 ms | 12.9 ms | 1,560 ms | – | – | 576 ms |
| rustcode | 0.77 ms | 0.54 ms | 1.48 ms | 1.58 ms | 2.31 ms | 3.56 ms | 2.21 ms | 247 ms | 13 ms | 26 ms | 85 ms |
| sveltecomponent | 0.28 ms | 0.17 ms | 0.46 ms | 0.48 ms | 0.90 ms | 1.67 ms | 0.80 ms | 74 ms | 7.7 ms | 7.7 ms | 37 ms |
| seph-blog1 | 1.42 ms | 1.02 ms | 3.35 ms | 3.94 ms | 5.65 ms | 10.2 ms | 5.79 ms | 763 ms | 538 ms | 80 ms | 316 ms |
| friendsforever_flat | 0.120 ms | 0.086 ms | 0.178 ms | 0.123 ms | 0.278 ms | 0.331 ms | 0.186 ms | 16 ms | 0.24 ms | 0.94 ms | 6.4 ms |

Simulated editor features that change several places in an existing file:

| Session | gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed | vis | Vim | fredbuf |
|---|---|---|---|---|---|---|---|---|---|---|---|
| C | 0.37 ms | 0.58 ms | 0.87 ms | 0.47 ms | 0.79 ms | 0.81 ms | 0.49 ms | 71 ms | 46.5 ms | 4.5 ms | 20.5 ms |
| Lisp | 0.17 ms | 0.28 ms | 0.43 ms | 0.22 ms | 0.42 ms | 0.44 ms | 0.26 ms | 38 ms | 2.4 ms | 2.6 ms | 12.8 ms |
| HTML | 0.31 ms | 0.78 ms | 0.98 ms | 0.31 ms | 0.59 ms | 0.58 ms | 0.37 ms | 57 ms | 6.6 ms | 3.2 ms | 13.9 ms |
| Markdown | 0.72 ms | 0.60 ms | 1.15 ms | 1.24 ms | 1.74 ms | 1.78 ms | 1.02 ms | 170 ms | 8.7 ms | 10.9 ms | 44 ms |

100 cursors that each type 10 characters into text with 40-byte lines, by the
distance between the cursors. The Zed column applies all the edits of a keystroke
in one pass, as Zed's editor does:

| Distance | gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed |
|---|---|---|---|---|---|---|---|---|
| 100 bytes | 17 µs | 11 µs | 32 µs | 44 µs | 67 µs | 76 µs | 42 µs | 471 µs |
| 1,000 bytes | 29 µs | 18 µs | 47 µs | 49 µs | 71 µs | 89 µs | 51 µs | 1,480 µs |
| 2,000 bytes | 58 µs | 33 µs | 77 µs | 39 µs | 87 µs | 92 µs | 53 µs | 2,670 µs |
| 6,000 bytes | 189 µs | 98 µs | 166 µs | 43 µs | 105 µs | 96 µs | 55 µs | 3,480 µs |

With a limit of 128 gaps, gapbuf takes 43 µs at 6,000 bytes. The other rows don't
change.

The whole text:

| Benchmark | gapbuf | Emacs | text-buffer | crop | jumprope | ropey 1 | ropey 2 | Zed |
|---|---|---|---|---|---|---|---|---|
| Load 256 MB | 20 ms | 6.5 ms | 11 ms | 21 ms | 109 ms | 68 ms | 40 ms | 69 ms |
| Copy out 256 MB | 6.3 ms | 6.4 ms | 6.4 ms | 23 ms | 30 ms | 25 ms | 28 ms | 69 ms |
| Regex search, 256 MB | 5.9 ms | 5.9 ms | 6.0 ms | 102 ms | 93 ms | 54 ms, or 11 ms with regex-cursor | 52 ms | 75 ms |
| Snapshot, 1 MB | 16 µs | 16 µs | 16 µs | 4 ns | 368 µs | 4 ns | 4 ns | 4 ns |
| Snapshot, 256 MB | 6.4 ms | 6.3 ms | 6.4 ms | 4 ns | 103 ms | 4 ns | 4 ns | 4 ns |
| Memory overhead after opening 1 MB | 21% | 0.2% | 5% | 4% | 133% | 13% | 8% | 139% |
| Memory overhead after edits | 35% | 2% | 3% | 71% | 471% | 84% | 81% | 352% |

## How to read the results

- The libraries do different amounts of work. gapbuf and the ropes update a line
  index with every edit. Emacs and text-buffer don't have one, and jumprope can't
  look up lines, so the editor tasks scan the text for them. To redraw, they scan
  from the top of the screen. To find a line number, they count from the start of
  the file. The real Emacs avoids some of that work by remembering earlier
  results. Most of gapbuf's memory overhead is its line index.
- The Emacs column measures only the gap functions from Emacs. The editor also
  records undo information, adjusts markers, and runs hooks for each edit.
- Highlighting costs far more than storing the text. Tree-sitter needs about
  3,250 µs for each keystroke, and gapbuf needs less than 1 µs to store it and to
  read the screen. Tree-sitter reads the text in pieces, so the structure hardly
  matters. Vim is slower because each of its lines is a separate piece.
- vis walks through its list of pieces from the start for each edit. The list grows
  with scattered edits, so `replace_all` and the long sessions are slow. A
  piece tree avoids that.
- fredbuf is based on the piece tree in VS Code, but it isn't the same. It never
  changes a node of the tree. Each edit makes new nodes and shares the others with
  the old version, which makes undo and snapshots cheap and edits slower.
- vis and fredbuf undo by returning to an old version. The others make the opposite
  edits, which is what most editors on top of them do. A rope can also keep a
  snapshot for each undo step, which this benchmark doesn't measure.
- vis and fredbuf keep every version of the text for undo, and all their times
  include that. For the others, the times don't include recording edits for undo.
- Vim stores lines, and the benchmark uses byte positions. The adapter converts
  between them with the function that Vim's `:goto` command uses. Vim itself often
  doesn't need this, because it knows the line and column of the cursor.
- The editor tasks and code sessions make one edit at a time. Zed's editor would
  apply all the edits of one command together, which is faster for Zed.
- Zed's rope takes about 6 µs for each edit. That's slow in this table, but a
  person can't notice it. Each edit builds a new rope that shares most of its
  nodes with the old one.
- Zed's founders say in
  [Rope & SumTree](https://zed.dev/blog/zed-decoded-rope-sumtree) that concurrent
  access and snapshots matter more to them than the other differences between
  ropes and gap buffers. The snapshot rows show why: a gap buffer has to copy the
  text. gapbuf's optional `gapbuf_mirror` avoids the copy for one snapshot at a
  time.
- The rope results for 256 MB searches vary by up to about 110% between samples.
  Except with regex-cursor, each search of a rope copies the whole text first.
- The regex search is the best case for a gap buffer, because no gap splits the
  text. After edits in several places, `gapbuf_contiguous` has to move the gaps
  first.

## Differences from the original benchmark

- Emacs, gapbuf, ropey 2, and Zed's rope are added, and the other libraries are at
  their latest versions.
- `editor_tasks` is new. It includes reading, because an editor redraws the screen
  and looks up lines after each edit.
- vis, Vim, and fredbuf are added.
- `tree_sitter`, `undo_and_redo`, and `move_by_character` are new.
- `code_sessions` is new. `bench/sessions.py` generates the sessions from public
  files.
- `mc_lines` and `load_lines` are new. The original texts for cursors and loading
  have no newlines, which hides the cost of a line index.
- `snapshot` is new.
- The large tests use 256 MB instead of 1 GB, and fewer sizes are measured.
- `append` resets its position. The original inserts past the end of an empty
  buffer from the second pass on.
- Memory is counted by an allocator that all the libraries share, instead of by
  each library's own estimate.

## Licenses

`harness.patch` contains parts of
[rope-benches](https://github.com/CeleritasCelery/rope-benches), which has the
following license:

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

The benchmark also downloads code from Emacs, text-buffer, and Zed's rope, which
are licensed under GPL-3.0-or-later, from vis, which is licensed under the ISC
license, from fredbuf, which is licensed under the MIT license, and from Vim, which
is licensed under the Vim license. The gapbuf library
doesn't use any of them.
