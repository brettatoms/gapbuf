#!/bin/sh
# Compare gapbuf with Rust ropes. Arguments go to the benchmark program, for
# example a name to filter by: ./run.sh realworld_ascii
#
#   ./run.sh           run the timings (about 10 minutes)
#   ./run.sh memory    report memory overhead
#   ./run.sh test      replay the recorded editing sessions as a test
set -eu
here=$(cd "$(dirname "$0")" && pwd)
GAPBUF_DIR=$(cd "$here/../.." && pwd)
export GAPBUF_DIR
work=$GAPBUF_DIR/build/rope-benches
zed=$GAPBUF_DIR/build/zed
commit=12b7fb4e1541de27a6b1894b5ff467ff13d7d4bd
zed_commit=653d9b9fb1201edc55902db5996e190e260f720c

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
if [ ! -d "$work" ]; then
    rm -rf "$work.tmp"
    git clone https://github.com/CeleritasCelery/rope-benches "$work.tmp"
    git -C "$work.tmp" checkout --quiet "$commit"
    git -C "$work.tmp" apply "$here/gapbuf.patch"
    mv "$work.tmp" "$work"
fi
cd "$work"
case ${1-} in
memory) cargo run --release --locked --features memory ;;
test) cargo test --release --locked ;;
*) cargo run --release --locked -- --bench --noplot --warm-up-time 0.3 \
    --measurement-time 1 --sample-size 20 "$@" ;;
esac
