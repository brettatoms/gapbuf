#!/bin/sh
# Compare gapbuf with other data structures for text editors.
#
#   ./run.sh           run the timings (about 15 minutes)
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
vis_commit=739d21b1cf22cc2e2d2df1848643f079c8c685ba
fredbuf_commit=0fe604ab31cd49f96b23551a8e69a946f8e07d19
vim_commit=79a9f8873fb53fedc0e2f9a646a1143076ed16ac # 9.2.1607
emacs=https://raw.githubusercontent.com/emacs-mirror/emacs/emacs-31.1
file=$build/xdisp.c
export GAPBUF_DIR COMPARE_SESSIONS="$sessions" COMPARE_FILE="$file"

make -C "$GAPBUF_DIR"

# Fetch 1 commit of a repository into a directory. More arguments are the only
# directories to fetch.
fetch() {
    repo=$1 commit=$2 dir=$3
    shift 3
    if [ -d "$dir" ]; then return; fi
    rm -rf "$dir.tmp"
    git init --quiet "$dir.tmp"
    git -C "$dir.tmp" remote add origin "https://github.com/$repo"
    if [ $# -gt 0 ]; then git -C "$dir.tmp" sparse-checkout set "$@"; fi
    git -C "$dir.tmp" fetch --quiet --depth 1 --filter=blob:none origin "$commit"
    git -C "$dir.tmp" checkout --quiet FETCH_HEAD
    mv "$dir.tmp" "$dir"
}
fetch zed-industries/zed "$zed_commit" "$zed" \
    crates/rope crates/ztracing crates/ztracing_macro
fetch martanne/vis "$vis_commit" "$build/vis"
fetch cdacamar/fredbuf "$fredbuf_commit" "$build/fredbuf"
fetch vim/vim "$vim_commit" "$build/vim"

${CC:-cc} -O2 -w -I"$build/vis" -c "$here/vis_text.c" -o "$build/vis/bvis.o"
rm -f "$build/libbvis.a"
ar rcs "$build/libbvis.a" "$build/vis/bvis.o"

${CXX:-c++} -std=c++20 -O2 -DNDEBUG -w -I"$build/fredbuf" -c "$here/fredbuf_tree.cc" \
    -o "$build/fredbuf/bfred.o"
rm -f "$build/libbfred.a"
ar rcs "$build/libbfred.a" "$build/fredbuf/bfred.o"

# Build Vim the way that its unit tests do, with everything except main.
# PKG_CONFIG=false keeps it from using optional libraries.
if [ ! -f "$build/vim/src/objects/message.o" ]; then
    (cd "$build/vim" &&
        PKG_CONFIG=false ./configure --with-features=normal --with-tlib=ncurses \
            --disable-gui --without-x --disable-darwin --disable-selinux \
            --disable-gpm --disable-netbeans --disable-nls --disable-canberra \
            --disable-libsodium --disable-pixman --disable-channel &&
        cd src && make message_test && make objects/message.o) \
        > "$build/vim-build.log" 2>&1 ||
        { tail -20 "$build/vim-build.log"; exit 1; }
fi
(
    cd "$build/vim/src"
    # Use the flags that Vim uses for its own test.
    compile=$(make -n -W message_test.c objects/message_test.o | grep -- ' -c ')
    ${compile%% -o *} -w -o objects/bvim.o "$here/vim_lines.c"
    rm -f "$build/libbvim.a"
    find objects -name '*.o' ! -name '*_test.o' ! -name main.o |
        xargs ar rcs "$build/libbvim.a"
)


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
