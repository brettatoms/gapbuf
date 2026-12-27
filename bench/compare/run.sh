#!/bin/sh
# Compare gapbuf with other data structures for text editors.
#
#   ./run.sh           run the timings (about 10 minutes)
#   ./run.sh NAME      run the timings that match NAME, such as editor_tasks
#   ./run.sh memory    report memory overhead
#   ./run.sh test      check that the libraries produce the right text
set -eu
here=$(cd "$(dirname "$0")" && pwd)
GAPBUF_DIR=$(cd "$here/../.." && pwd)
build=$GAPBUF_DIR/build
work=$build/compare
zed=$build/zed
sessions=$build/compare-sessions
harness_commit=12b7fb4e1541de27a6b1894b5ff467ff13d7d4bd
zed_commit=653d9b9fb1201edc55902db5996e190e260f720c
emacs=https://raw.githubusercontent.com/emacs-mirror/emacs/emacs-31.1
file=$build/xdisp.c
export GAPBUF_DIR COMPARE_SESSIONS="$sessions" COMPARE_FILE="$file"

make -C "$GAPBUF_DIR"

if [ ! -d "$zed" ]; then
    # Fetch only the crates that Zed's rope needs.
    rm -rf "$zed.tmp"
    git init --quiet "$zed.tmp"
    git -C "$zed.tmp" remote add origin https://github.com/zed-industries/zed
    git -C "$zed.tmp" sparse-checkout set \
        crates/rope crates/ztracing crates/ztracing_macro
    git -C "$zed.tmp" fetch --quiet --depth 1 --filter=blob:none origin "$zed_commit"
    git -C "$zed.tmp" checkout --quiet FETCH_HEAD
    mv "$zed.tmp" "$zed"
fi

if [ ! -f "$build/emacs/insdel.c" ]; then
    mkdir -p "$build/emacs"
    curl -fsSL -o "$build/emacs/insdel.c.tmp" "$emacs/src/insdel.c"
    mv "$build/emacs/insdel.c.tmp" "$build/emacs/insdel.c"
fi
# Extract whole functions. Each one starts with its return type on its own line.
: > "$build/emacs/emacs_functions.inc"
for f in gap_left gap_right move_gap_both make_gap_larger make_gap; do
    awk -v f="$f" 'index($0, f " (") == 1 { on = 1; print before }
        on { print } { before = $0 } on && /^}/ { exit }' \
        "$build/emacs/insdel.c" >> "$build/emacs/emacs_functions.inc"
done
${CC:-cc} -std=c11 -O2 -I"$build/emacs" -c "$here/emacs_gap.c" -o "$build/emacs/emacs_gap.o"
ar rcs "$build/libemacsgap.a" "$build/emacs/emacs_gap.o"

if [ ! -f "$file" ]; then
    # Some libraries also end lines at a form feed or a carriage return.
    curl -fsSL "$emacs/src/xdisp.c" | LC_ALL=C tr -d '\013-\015\200-\377' > "$file.tmp"
    mv "$file.tmp" "$file"
fi

if [ ! -d "$sessions" ]; then
    # Some libraries take character positions, so remove everything but ASCII.
    rm -rf "$sessions.tmp" "$build/compare-files"
    mkdir -p "$sessions.tmp" "$build/compare-files"
    add() {
        curl -fsSL "$3" | LC_ALL=C tr -d '\200-\377' > "$build/compare-files/$2"
        python3 "$here/../sessions.py" "$1" "$build/compare-files/$2" "$sessions.tmp/$2"
    }
    add lisp pcase.el "$emacs/lisp/emacs-lisp/pcase.el"
    add block insdel.c "$emacs/src/insdel.c"
    add html tr29.html https://www.unicode.org/reports/tr29/tr29-47.html
    add markdown vim.md \
        "https://raw.githubusercontent.com/zed-industries/zed/$zed_commit/docs/src/vim.md"
    mv "$sessions.tmp" "$sessions"
fi

if [ ! -d "$work" ]; then
    rm -rf "$work.tmp"
    git clone --quiet https://github.com/CeleritasCelery/rope-benches "$work.tmp"
    git -C "$work.tmp" checkout --quiet "$harness_commit"
    git -C "$work.tmp" apply "$here/harness.patch"
    mv "$work.tmp" "$work"
fi
cd "$work"
case ${1-} in
memory) cargo run --release --locked --features memory ;;
# The code from Emacs has global state, so run 1 test at a time.
test) cargo test --release --locked -- --test-threads=1 ;;
*) cargo run --release --locked -- --bench --noplot --warm-up-time 0.3 \
    --measurement-time 1 --sample-size 20 "$@" ;;
esac
