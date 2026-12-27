// Runs fredbuf, a piece tree based on the one in VS Code, for the benchmarks.
//
// fredbuf's own code is unchanged. Its TreeWalker returns 1 character at a time,
// which is slower than the other implementations for no good reason. This reads
// whole pieces instead, through the walker's private members.
//
// fredbuf keeps old versions of the tree for undo, and the benchmark includes the
// cost of that.
//
// fredbuf is licensed under the MIT license.
#include <cassert>
#include <cstddef>
#include <forward_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#define private public
#include "fredbuf.cpp"
#undef private

using namespace PieceTree;

namespace {
struct Text {
    Tree tree;
    // Set while several edits belong to 1 undo step.
    SuppressHistory suppress = SuppressHistory::No;
};
}

extern "C" {

Text *bfred_load(const char *text, size_t n) {
    TreeBuilder builder;
    if (n > 0) builder.accept({text, n});
    return new Text{builder.create()};
}

Text *bfred_new() {
    return bfred_load(nullptr, 0);
}

void bfred_free(Text *t) {
    delete t;
}

size_t bfred_length(const Text *t) {
    return rep(t->tree.length());
}

void bfred_insert(Text *t, size_t at, const char *text, size_t n) {
    t->tree.insert(CharOffset{at}, {text, n}, t->suppress);
}

void bfred_delete(Text *t, size_t at, size_t n) {
    if (n > 0) t->tree.remove(CharOffset{at}, Length{n}, t->suppress);
}

// fredbuf counts lines from 1.
size_t bfred_line_start(Text *t, size_t line) {
    if (line >= rep(t->tree.line_count())) return bfred_length(t);
    return rep(t->tree.get_line_range(Line{line + 1}).first);
}

size_t bfred_line_of(Text *t, size_t pos) {
    return rep(t->tree.line_at(CharOffset{pos})) - 1;
}

// Call visit with each piece of the text in [at, end), until it returns 0.
void bfred_read(const Text *t, size_t at, size_t end,
                int (*visit)(void *ctx, const char *p, size_t n), void *ctx) {
    if (at >= end) return;
    TreeWalker walker(&t->tree, CharOffset{at});
    while (at < end) {
        if (walker.first_ptr == walker.last_ptr) {
            walker.populate_ptrs();
            continue;
        }
        size_t n = static_cast<size_t>(walker.last_ptr - walker.first_ptr);
        if (n > end - at) n = end - at;
        if (!visit(ctx, walker.first_ptr, n)) return;
        at += n;
        walker.first_ptr += n;
        walker.total_offset = walker.total_offset + Length{n};
    }
}

// This kind of snapshot stays valid when the text changes, so another thread can
// read it.
OwningSnapshot *bfred_snapshot(const Text *t) {
    return new OwningSnapshot(t->tree.owning_snap());
}

void bfred_snapshot_free(OwningSnapshot *s) {
    delete s;
}

void bfred_start_command(Text *t) {
    t->tree.commit_head(CharOffset{0});
    t->suppress = SuppressHistory::Yes;
}

void bfred_end_command(Text *t) {
    t->suppress = SuppressHistory::No;
}

int bfred_undo(Text *t) {
    return t->tree.try_undo(CharOffset{0}).success;
}

int bfred_redo(Text *t) {
    return t->tree.try_redo(CharOffset{0}).success;
}
}
