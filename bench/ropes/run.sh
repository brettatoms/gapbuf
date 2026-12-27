#!/bin/sh
# Compare gapbuf with Rust ropes. Arguments go to the benchmark program, for
# example a name to filter by: ./run.sh realworld_ascii
#
#   ./run.sh           run the timings (about 8 minutes)
#   ./run.sh memory    report memory overhead
#   ./run.sh test      replay the recorded editing sessions as a test
set -eu
here=$(cd "$(dirname "$0")" && pwd)
GAPBUF_DIR=$(cd "$here/../.." && pwd)
export GAPBUF_DIR
work=$GAPBUF_DIR/build/rope-benches
commit=12b7fb4e1541de27a6b1894b5ff467ff13d7d4bd

make -C "$GAPBUF_DIR"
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
