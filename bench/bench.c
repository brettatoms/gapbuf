/* Benchmarks. Each result is the best of 3 rounds, in nanoseconds for each
 * operation. The text is made of 40-byte lines. */
#define _POSIX_C_SOURCE 199309L
#include "../gapbuf.h"
#include "../gapbuf_grapheme.h"
#include "../gapbuf_mirror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ROUND_NS 40e6

static volatile size_t sink;
static uint64_t seed = 88172645463325252u;

static size_t random_below(size_t n) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (size_t)(seed % n);
}

static double now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

static void check(gapbuf_status s) {
    if (s != GAPBUF_OK) {
        fprintf(stderr, "edit failed\n");
        exit(1);
    }
}

/* Each operation leaves the text length unchanged. */
typedef void (*op)(gapbuf *gb, size_t i);

static void type_char(gapbuf *gb, size_t i) {
    size_t mid = gapbuf_length(gb) / 2;
    if (i % 2 == 0)
        check(gapbuf_insert(gb, mid, "x", 1));
    else
        check(gapbuf_delete(gb, mid, 1));
}

static void type_newline(gapbuf *gb, size_t i) {
    size_t mid = gapbuf_length(gb) / 2;
    if (i % 2 == 0)
        check(gapbuf_insert(gb, mid, "\n", 1));
    else
        check(gapbuf_delete(gb, mid, 1));
}

/* Two cursors that are 100 lines apart. */
static void two_places(gapbuf *gb, size_t i) {
    size_t mid = gapbuf_length(gb) / 2 + (i % 4 < 2 ? 0 : 4000);
    if (i % 2 == 0)
        check(gapbuf_insert(gb, mid, "x", 1));
    else
        check(gapbuf_delete(gb, mid, 1));
}

static void random_edit(gapbuf *gb, size_t i) {
    static size_t pos;
    if (i % 2 == 0) {
        pos = random_below(gapbuf_length(gb));
        check(gapbuf_insert(gb, pos, "x", 1));
    } else {
        check(gapbuf_delete(gb, pos, 1));
    }
}

static void line_start(gapbuf *gb, size_t i) {
    (void)i;
    sink += gapbuf_line_start(gb, random_below(gapbuf_line_count(gb)));
}

static void line_at(gapbuf *gb, size_t i) {
    (void)i;
    sink += gapbuf_line_at(gb, random_below(gapbuf_length(gb)));
}

static void next_grapheme(gapbuf *gb, size_t i) {
    static size_t pos;
    if (i == 0 || pos >= gapbuf_length(gb)) pos = 0;
    pos = gapbuf_next_grapheme(gb, pos);
}

static void prev_grapheme(gapbuf *gb, size_t i) {
    static size_t pos;
    if (i == 0 || pos == 0) pos = gapbuf_length(gb);
    pos = gapbuf_prev_grapheme(gb, pos);
}

static void run(const char *name, gapbuf *gb, op f) {
    double best = 0;
    for (int round = 0; round < 3; round++) {
        size_t n = 0;
        double start = now_ns(), t;
        do {
            size_t batch = n < 64 ? 2 : 64;
            for (size_t i = 0; i < batch; i++) f(gb, n + i);
            n += batch;
            t = now_ns() - start;
        } while (t < ROUND_NS);
        if (round == 0 || t / (double)n < best) best = t / (double)n;
    }
    printf("  %-16s %12.1f ns\n", name, best);
}

static char *make_text(const char *unit, size_t lines, size_t *n) {
    size_t u = strlen(unit);
    *n = u * lines;
    char *text = malloc(*n);
    if (text == NULL) exit(1);
    for (size_t i = 0; i < lines; i++) memcpy(text + i * u, unit, u);
    return text;
}

static gapbuf *load(const char *text, size_t n) {
    gapbuf *gb = gapbuf_new(NULL);
    if (gb == NULL) exit(1);
    check(gapbuf_insert(gb, 0, text, n));
    return gb;
}

static gapbuf_mirror *mirror;

/* Type a character, and take a snapshot of the text by copying all of it. */
static void snapshot_by_copy(gapbuf *gb, size_t i) {
    type_char(gb, i);
    size_t n = gapbuf_length(gb);
    char *copy = malloc(n);
    if (copy == NULL) exit(1);
    check(gapbuf_copy(gb, 0, n, copy));
    sink += (size_t)copy[n / 2];
    free(copy);
}

/* The same with gapbuf_mirror. */
static void snapshot_by_mirror(gapbuf *gb, size_t i) {
    size_t mid = gapbuf_length(gb) / 2;
    size_t old_n = i % 2, n = 1 - old_n;
    check(gapbuf_replace(gb, mid, old_n, "x", n));
    gapbuf_mirror_record(mirror, mid, old_n, "x", n);
    const gapbuf *snapshot = gapbuf_mirror_take(mirror);
    if (snapshot == NULL) exit(1);
    sink += (size_t)gapbuf_byte_at(snapshot, mid);
    gapbuf_mirror_release(mirror);
}

/* Type a key at each of many cursors, which are distance bytes apart.
 * Returns the time for 1 keystroke. With sweep, every other keystroke visits
 * the cursors in reverse, so the gap doesn't return to the first cursor. */
static double many_cursors(gapbuf *gb, const char *key, size_t count,
                           size_t distance, int sweep) {
    double best = 0;
    for (int round = 0; round < 3; round++) {
        double start = now_ns(), t;
        size_t keys = 0;
        do {
            /* Every other keystroke deletes what the last one inserted, so
             * that the text returns to its original state. */
            int insert = keys % 2 == 0;
            for (size_t k = 0; k < count; k++) {
                size_t i = sweep && !insert ? count - 1 - k : k;
                /* The cursors before i have moved by 1 byte if this keystroke
                 * already reached them, or if only the last one did. */
                size_t before = sweep || insert ? i : 0;
                size_t pos = i * distance + before;
                check(insert ? gapbuf_insert(gb, pos, key, 1)
                             : gapbuf_delete(gb, pos, 1));
            }
            keys++;
            t = now_ns() - start;
        } while (t < ROUND_NS || keys % 2 != 0);
        if (round == 0 || t / (double)keys < best) best = t / (double)keys;
    }
    return best;
}

int main(void) {
    static const size_t sizes[] = {1000, 100000, 1000000};
    for (size_t s = 0; s < 3; s++) {
        size_t n;
        char *text = make_text("the quick brown fox jumps over the dog.\n",
                               sizes[s], &n);
        printf("%zu lines\n", sizes[s]);
        double best = 0;
        for (int round = 0; round < 3; round++) {
            double start = now_ns();
            gapbuf *gb = load(text, n);
            double t = now_ns() - start;
            gapbuf_free(gb);
            if (round == 0 || t < best) best = t;
        }
        printf("  %-16s %12.3f ms\n", "load", best / 1e6);

        gapbuf *gb = load(text, n);
        run("type a character", gb, type_char);
        run("type a newline", gb, type_newline);
        run("two cursors", gb, two_places);
        run("random edits", gb, random_edit);
        run("line_start", gb, line_start);
        run("line_at", gb, line_at);
        run("snapshot, copy", gb, snapshot_by_copy);
        mirror = gapbuf_mirror_new(gb, NULL);
        if (mirror == NULL) exit(1);
        run("snapshot, mirror", gb, snapshot_by_mirror);
        gapbuf_mirror_free(mirror);
        gapbuf_free(gb);
        free(text);
    }

    static const struct { size_t count, distance; } cursors[] = {
        {10, 40}, {100, 40}, {1000, 40}, {10000, 40},
        {100, 4000}, {100, 40000}, {100, 400000},
    };
    printf("1 keystroke with many cursors, 1000000 lines\n");
    printf("  %7s %9s %12s %12s %12s\n", "cursors", "distance",
           "x, in order", "x, sweep", "Enter, sweep");
    size_t n;
    char *big = make_text("the quick brown fox jumps over the dog.\n",
                          1000000, &n);
    gapbuf *many = load(big, n);
    for (size_t i = 0; i < sizeof cursors / sizeof cursors[0]; i++) {
        size_t count = cursors[i].count, distance = cursors[i].distance;
        printf("  %7zu %9zu %9.2f us %9.2f us %9.2f us\n", count, distance,
               many_cursors(many, "x", count, distance, 0) / 1e3,
               many_cursors(many, "x", count, distance, 1) / 1e3,
               many_cursors(many, "\n", count, distance, 1) / 1e3);
        fflush(stdout);
    }
    gapbuf_free(many);
    free(big);

    char *text = make_text("the quick brown fox jumps over the dog.\n", 1000, &n);
    gapbuf *gb = load(text, n);
    printf("graphemes, ASCII\n");
    run("next", gb, next_grapheme);
    run("prev", gb, prev_grapheme);
    gapbuf_free(gb);
    free(text);
    text = make_text("\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97\xE7\xAC\xA6\n", 1000, &n);
    gb = load(text, n);
    printf("graphemes, Chinese\n");
    run("next", gb, next_grapheme);
    run("prev", gb, prev_grapheme);
    gapbuf_free(gb);
    free(text);
    return 0;
}
