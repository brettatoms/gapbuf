/* Unit tests. Each test runs in turn and reports every failed check.
 *
 * Usage: test [RUNS]. RUNS sets the length of the random test, for slow tools
 * such as Valgrind.
 */
#include "model.h"

static int failures;
static long random_runs = 300;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #cond);   \
            failures++;                                                   \
        }                                                                 \
    } while (0)

static gapbuf *with_text(const char *text) {
    gapbuf *gb = gapbuf_new(NULL);
    REQUIRE(gb != NULL);
    REQUIRE(gapbuf_insert(gb, 0, text, strlen(text)) == GAPBUF_OK);
    return gb;
}

static int text_is(const gapbuf *gb, const char *expected) {
    char out[256] = {0};
    size_t n = strlen(expected);
    return gapbuf_length(gb) == n && gapbuf_copy(gb, 0, n, out) == GAPBUF_OK &&
           memcmp(out, expected, n) == 0;
}

static void new_buffer_is_empty(void) {
    gapbuf *gb = gapbuf_new(NULL);
    CHECK(gapbuf_length(gb) == 0);
    CHECK(gapbuf_version(gb) == 0);
    CHECK(gapbuf_line_count(gb) == 1);
    CHECK(gapbuf_line_start(gb, 0) == 0);
    CHECK(gapbuf_line_end(gb, 0) == 0);
    CHECK(gapbuf_line_at(gb, 0) == 0);
    CHECK(gapbuf_byte_at(gb, 0) == -1);
    size_t n = 99;
    CHECK(gapbuf_chunk(gb, 0, &n) == NULL && n == 0);
    CHECK(gapbuf_copy(gb, 0, 0, NULL) == GAPBUF_OK);
    gapbuf_free(gb);
    gapbuf_free(NULL);
}

static void edits_change_the_text(void) {
    gapbuf *gb = with_text("hello world");
    CHECK(gapbuf_insert(gb, 5, ",", 1) == GAPBUF_OK);
    CHECK(text_is(gb, "hello, world"));
    CHECK(gapbuf_delete(gb, 0, 7) == GAPBUF_OK);
    CHECK(text_is(gb, "world"));
    CHECK(gapbuf_replace(gb, 1, 3, "OR", 2) == GAPBUF_OK);
    CHECK(text_is(gb, "wORd"));
    CHECK(gapbuf_insert(gb, 4, "!", 1) == GAPBUF_OK);
    CHECK(text_is(gb, "wORd!"));
    gapbuf_free(gb);
}

static void version_counts_edits_that_change_bytes(void) {
    gapbuf *gb = with_text("abc");
    CHECK(gapbuf_version(gb) == 1);
    CHECK(gapbuf_insert(gb, 1, "", 0) == GAPBUF_OK);
    CHECK(gapbuf_insert(gb, 1, NULL, 0) == GAPBUF_OK);
    CHECK(gapbuf_delete(gb, 1, 0) == GAPBUF_OK);
    CHECK(gapbuf_version(gb) == 1);
    CHECK(gapbuf_replace(gb, 0, 1, "xy", 2) == GAPBUF_OK);
    CHECK(gapbuf_version(gb) == 2);
    gapbuf_free(gb);
}

static void invalid_arguments_change_nothing(void) {
    gapbuf *gb = with_text("abc");
    char out[8];
    CHECK(gapbuf_insert(gb, 4, "x", 1) == GAPBUF_EINVAL);
    CHECK(gapbuf_insert(gb, SIZE_MAX, "x", 1) == GAPBUF_EINVAL);
    CHECK(gapbuf_insert(gb, 0, NULL, 1) == GAPBUF_EINVAL);
    CHECK(gapbuf_delete(gb, 2, 2) == GAPBUF_EINVAL);
    CHECK(gapbuf_delete(gb, 2, SIZE_MAX) == GAPBUF_EINVAL);
    CHECK(gapbuf_copy(gb, 2, 2, out) == GAPBUF_EINVAL);
    CHECK(gapbuf_copy(gb, 1, SIZE_MAX, out) == GAPBUF_EINVAL);
    CHECK(gapbuf_copy(gb, 0, 1, NULL) == GAPBUF_EINVAL);
    CHECK(gapbuf_line_at(gb, 4) == GAPBUF_NPOS);
    CHECK(gapbuf_line_start(gb, 1) == GAPBUF_NPOS);
    CHECK(gapbuf_line_end(gb, SIZE_MAX) == GAPBUF_NPOS);
    CHECK(gapbuf_byte_at(gb, SIZE_MAX) == -1);
    CHECK(text_is(gb, "abc") && gapbuf_version(gb) == 1);
    gapbuf_free(gb);
}

static void text_too_large_for_memory_is_refused(void) {
    /* The size is checked before the text is read. */
    gapbuf *gb = with_text("abc");
    CHECK(gapbuf_insert(gb, 0, "x", SIZE_MAX) == GAPBUF_ENOMEM);
    CHECK(gapbuf_insert(gb, 0, "x", PTRDIFF_MAX) == GAPBUF_ENOMEM);
    CHECK(text_is(gb, "abc"));
    gapbuf_free(gb);
}

static void lines_follow_newlines(void) {
    gapbuf *gb = with_text("one\ntwo\n\nend");
    CHECK(gapbuf_line_count(gb) == 4);
    CHECK(gapbuf_line_start(gb, 1) == 4 && gapbuf_line_end(gb, 1) == 7);
    CHECK(gapbuf_line_start(gb, 2) == 8 && gapbuf_line_end(gb, 2) == 8);
    CHECK(gapbuf_line_start(gb, 3) == 9 && gapbuf_line_end(gb, 3) == 12);
    CHECK(gapbuf_line_at(gb, 3) == 0 && gapbuf_line_at(gb, 4) == 1);
    CHECK(gapbuf_insert(gb, 1, "\n", 1) == GAPBUF_OK);
    CHECK(gapbuf_line_count(gb) == 5 && gapbuf_line_start(gb, 4) == 10);
    CHECK(gapbuf_delete(gb, 1, 8) == GAPBUF_OK);
    CHECK(text_is(gb, "o\nend") && gapbuf_line_count(gb) == 2);
    CHECK(gapbuf_line_start(gb, 1) == 2);
    gapbuf_free(gb);
}

static void many_newlines_can_arrive_at_once(void) {
    static char text[1000];
    memset(text, '\n', sizeof text);
    for (size_t n = 180; n <= sizeof text; n++) {
        gapbuf *gb = gapbuf_new(NULL);
        CHECK(gapbuf_insert(gb, 0, text, n) == GAPBUF_OK);
        CHECK(gapbuf_line_count(gb) == n + 1);
        CHECK(gapbuf_line_start(gb, n) == n);
        gapbuf_free(gb);
    }
}

static void newlines_are_found_at_every_offset(void) {
    /* Large inserts look for newlines in blocks of 64 bytes. */
    enum { SIZE = 200 };
    for (size_t n = 60; n <= SIZE; n += 5) {
        for (size_t at = 0; at < n; at++) {
            uint8_t text[SIZE];
            memset(text, '\n' + 0x80, n); /* Differs from '\n' in 1 bit. */
            text[at] = text[n - 1] = '\n';
            uint8_t *exact = exact_copy(text, n);
            gapbuf *gb = gapbuf_new(NULL);
            CHECK(gapbuf_insert(gb, 0, exact, n) == GAPBUF_OK);
            CHECK(gapbuf_line_count(gb) == (at == n - 1 ? 2u : 3u));
            CHECK(gapbuf_line_end(gb, 0) == at);
            CHECK(gapbuf_line_end(gb, 1) == (at == n - 1 ? n : n - 1));
            gapbuf_free(gb);
            free(exact);
        }
    }
}

static void any_byte_can_be_stored(void) {
    gapbuf *gb = gapbuf_new(NULL);
    CHECK(gapbuf_insert(gb, 0, "a\0\xFF", 3) == GAPBUF_OK);
    CHECK(gapbuf_length(gb) == 3);
    CHECK(gapbuf_byte_at(gb, 1) == 0 && gapbuf_byte_at(gb, 2) == 0xFF);
    gapbuf_free(gb);
}

static void text_can_come_from_the_buffer_itself(void) {
    /* 100 doublings of a 4-byte prefix cover edits with and without room in
     * the gap. */
    gapbuf *gb = with_text("one\ntwo\n");
    for (size_t i = 1; i <= 100; i++) {
        size_t n;
        const uint8_t *p = gapbuf_chunk(gb, 0, &n);
        CHECK(p != NULL && n >= 4);
        if (p == NULL) break;
        CHECK(gapbuf_insert(gb, 4, p, 4) == GAPBUF_OK);
        CHECK(gapbuf_length(gb) == 8 + 4 * i);
        CHECK(gapbuf_line_count(gb) == 3 + i);
        char out[12];
        CHECK(gapbuf_copy(gb, 4 * i - 4, 12, out) == GAPBUF_OK);
        CHECK(memcmp(out, "one\none\ntwo\n", 12) == 0);
    }
    gapbuf_free(gb);
}

static void contiguous_moves_the_gap_out_of_the_range(void) {
    gapbuf *gb = with_text("one\ntwo\nthree\n");
    CHECK(gapbuf_insert(gb, 5, "W", 1) == GAPBUF_OK); /* The gap is at 6. */
    size_t n;
    CHECK(gapbuf_chunk(gb, 0, &n) != NULL && n == 6);

    const uint8_t *p = gapbuf_contiguous(gb, 0, 15);
    CHECK(p != NULL && memcmp(p, "one\ntWwo\nthree\n", 15) == 0);
    CHECK(text_is(gb, "one\ntWwo\nthree\n"));
    CHECK(gapbuf_version(gb) == 2);
    CHECK(gapbuf_line_count(gb) == 4 && gapbuf_line_start(gb, 2) == 9);

    /* A range that the gap doesn't split stays where it is. */
    CHECK(gapbuf_contiguous(gb, 4, 5) == gapbuf_contiguous(gb, 4, 5));
    gapbuf_free(gb);
}

static void contiguous_moves_a_single_gap_the_shorter_way(void) {
    gapbuf *gb = gapbuf_new_with_gaps(NULL, 1);
    CHECK(gapbuf_insert(gb, 0, "0123456789", 10) == GAPBUF_OK);
    size_t n;
    CHECK(gapbuf_insert(gb, 2, "x", 1) == GAPBUF_OK); /* The gap is at 3. */
    CHECK(gapbuf_contiguous(gb, 1, 9) != NULL);
    CHECK(gapbuf_chunk(gb, 0, &n) != NULL && n == 1);
    CHECK(gapbuf_insert(gb, 7, "x", 1) == GAPBUF_OK); /* The gap is at 8. */
    CHECK(gapbuf_contiguous(gb, 1, 9) != NULL);
    CHECK(gapbuf_chunk(gb, 0, &n) != NULL && n == 10);
    gapbuf_free(gb);
}

static size_t count_chunks(const gapbuf *gb) {
    size_t n, chunks = 0;
    for (size_t pos = 0; gapbuf_chunk(gb, pos, &n) != NULL; pos += n) chunks++;
    return chunks;
}

static void distant_edits_leave_gaps_behind(void) {
    enum { SIZE = 100000, PLACES = 5 };
    static char text[SIZE];
    memset(text, 'a', SIZE);
    static const size_t limits[] = {0, 1, 3, GAPBUF_DEFAULT_GAPS, SIZE_MAX};
    for (size_t k = 0; k < 5; k++) {
        gapbuf *gb = gapbuf_new_with_gaps(NULL, limits[k]);
        CHECK(gb != NULL);
        if (gb == NULL) return;
        CHECK(gapbuf_insert(gb, 0, text, SIZE) == GAPBUF_OK);
        /* Type at 5 places in turn, 20,000 bytes apart. */
        for (size_t key = 0; key < 200; key++)
            for (size_t i = 0; i < PLACES; i++)
                CHECK(gapbuf_insert(gb, i * (20000 + key + 1) + 100 + key,
                                    key % 10 == 9 ? "\n" : "b", 1) == GAPBUF_OK);
        size_t limit = limits[k] == 0 ? 1 : limits[k];
        CHECK(count_chunks(gb) == (limit < PLACES ? limit : PLACES) + 1);
        CHECK(gapbuf_line_count(gb) == 20 * PLACES + 1);
        for (size_t i = 0; i < PLACES; i++) {
            size_t at = i * 20200 + 100;
            CHECK(gapbuf_byte_at(gb, at - 1) == 'a');
            CHECK(gapbuf_byte_at(gb, at) == 'b');
            CHECK(gapbuf_line_end(gb, 20 * i) == at + 9);
            CHECK(gapbuf_byte_at(gb, at + 199) == '\n');
            CHECK(gapbuf_byte_at(gb, at + 200) == 'a');
        }
        /* One piece again. */
        const uint8_t *p = gapbuf_contiguous(gb, 0, gapbuf_length(gb));
        CHECK(p != NULL && p[SIZE + 200 * PLACES - 1] == 'a');
        CHECK(count_chunks(gb) == 1);
        gapbuf_free(gb);
    }
}

static void gaps_share_their_room(void) {
    /* Type much more at each place than the gaps that are left behind can hold,
     * and check that this rarely allocates. */
    test_heap heap = {0, 0, 0, 0, 0};
    gapbuf_allocator a = heap_allocator(&heap);
    gapbuf *gb = gapbuf_new(&a);
    static char text[50000];
    memset(text, 'a', sizeof text);
    CHECK(gapbuf_insert(gb, 0, text, sizeof text) == GAPBUF_OK);
    size_t left = 1000, right = 40000;
    for (size_t i = 0; i < 20000; i++) {
        CHECK(gapbuf_insert(gb, left++, "\n", 1) == GAPBUF_OK);
        CHECK(gapbuf_insert(gb, ++right, "b", 1) == GAPBUF_OK);
        right++;
    }
    CHECK(gapbuf_length(gb) == 90000 && gapbuf_line_count(gb) == 20001);
    CHECK(gapbuf_line_end(gb, 19999) == 20999);
    CHECK(gapbuf_byte_at(gb, 21000) == 'a');
    CHECK(heap.calls < 60);
    gapbuf_free(gb);
    CHECK(heap.live_blocks == 0 && heap.live_bytes == 0);
}

static void replacing_across_gaps_finds_enough_room(void) {
    /* The range contains a small gap and then the largest gap. The sizes include
     * some that are slightly too large for the 2 gaps together. */
    enum { SIZE = 12000 };
    static char text[SIZE], out[SIZE];
    memset(text, 'a', SIZE);
    for (size_t n = 1; n <= SIZE; n += 7) {
        gapbuf *gb = gapbuf_new(NULL);
        CHECK(gapbuf_insert(gb, 0, text, SIZE) == GAPBUF_OK);
        CHECK(gapbuf_insert(gb, SIZE, "\n", 1) == GAPBUF_OK);
        CHECK(gapbuf_insert(gb, 9000, "b", 1) == GAPBUF_OK);
        CHECK(gapbuf_insert(gb, 3000, "b", 1) == GAPBUF_OK);
        CHECK(gapbuf_insert(gb, 5000, "b", 1) == GAPBUF_OK);
        memset(out, 'c', n);
        for (size_t i = 0; i < n; i += 3) out[i] = '\n';
        CHECK(gapbuf_replace(gb, 2990, 2020, out, n) == GAPBUF_OK);
        CHECK(gapbuf_length(gb) == SIZE + 4 - 2020 + n);
        CHECK(gapbuf_line_count(gb) == 2 + (n + 2) / 3);
        const uint8_t *p = gapbuf_contiguous(gb, 2990, n);
        CHECK(p != NULL && memcmp(p, out, n) == 0);
        CHECK(gapbuf_byte_at(gb, 2989) == 'a');
        CHECK(gapbuf_byte_at(gb, 2990 + n) == 'a');
        CHECK(gapbuf_byte_at(gb, 9002 - 2020 + n) == 'b');
        gapbuf_free(gb);
    }
}

static void contiguous_checks_its_range(void) {
    gapbuf *gb = gapbuf_new(NULL);
    CHECK(gapbuf_contiguous(gb, 0, 0) != NULL);
    CHECK(gapbuf_contiguous(gb, 0, 1) == NULL);
    CHECK(gapbuf_insert(gb, 0, "abc", 3) == GAPBUF_OK);
    CHECK(gapbuf_contiguous(gb, 3, 0) != NULL);
    CHECK(gapbuf_contiguous(gb, 4, 0) == NULL);
    CHECK(gapbuf_contiguous(gb, 1, SIZE_MAX) == NULL);
    gapbuf_free(gb);
}

static void every_allocation_failure_is_harmless(void) {
    for (size_t fail = 1;; fail++) {
        test_heap heap = {0, 0, 0, fail, 0};
        gapbuf_allocator a = heap_allocator(&heap);
        gapbuf *gb = gapbuf_new(&a);
        int failed = gb == NULL;
        size_t edits = 0;
        if (gb != NULL) {
            while (edits < 200) {
                gapbuf_status s = gapbuf_insert(gb, edits * 3 / 2, "a\nb", 3);
                if (s != GAPBUF_OK) {
                    CHECK(s == GAPBUF_ENOMEM && !failed);
                    CHECK(gapbuf_length(gb) == edits * 3);
                    CHECK(gapbuf_line_count(gb) == edits + 1);
                    if (failed) break;
                    failed = 1;
                } else {
                    edits++;
                }
            }
            CHECK(gapbuf_line_count(gb) == 201);
        }
        gapbuf_free(gb);
        CHECK(heap.live_blocks == 0 && heap.live_bytes == 0);
        if (!failed || failures > 0) {
            CHECK(fail > 4); /* The loop did inject failures. */
            return;
        }
    }
}

static void typing_allocates_rarely(void) {
    test_heap heap = {0, 0, 0, 0, 0};
    gapbuf_allocator a = heap_allocator(&heap);
    gapbuf *gb = gapbuf_new(&a);
    for (size_t i = 0; i < 100000; i++)
        REQUIRE(gapbuf_insert(gb, i, i % 40 ? "x" : "\n", 1) == GAPBUF_OK);
    CHECK(gapbuf_length(gb) == 100000 && gapbuf_line_count(gb) == 2501);
    CHECK(heap.calls > 1 && heap.calls < 200);
    gapbuf_free(gb);
}

static void many_lines_survive_long_gap_moves(void) {
    /* Newlines at random positions, so that the gap crosses thousands of them
     * while its size varies from large to nothing. */
    enum { LINES = 6000 };
    static char text[2 * LINES];
    size_t len = 0, x = 1;
    gapbuf *gb = gapbuf_new(NULL);
    for (size_t i = 0; i < LINES; i++) {
        x = (x * 1103515245u + 12345u) & 0x7FFFFFFFu;
        size_t pos = (x >> 8) % (len + 1);
        memmove(text + pos + 2, text + pos, len - pos);
        memcpy(text + pos, "a\n", 2);
        len += 2;
        REQUIRE(gapbuf_insert(gb, pos, "a\n", 2) == GAPBUF_OK);
        if (i % 50 != 0 && i != LINES - 1) continue;
        size_t line = 0;
        int same = gapbuf_line_count(gb) == i + 2;
        for (size_t at = 0; at < len; at++)
            if (text[at] == '\n') same &= gapbuf_line_end(gb, line++) == at;
        CHECK(same);
    }
    gapbuf_free(gb);
}

static void multiple_cursors_edit_together(void) {
    /* One cursor in each call, as in "foo()". Each keystroke visits all the
     * cursors, and the direction alternates. */
    const char *keys = "x,\ny";
    for (int sweep = 0; sweep < 2; sweep++) {
        gapbuf *gb = with_text("foo();\nbar();\nbaz();\n");
        size_t cursor[3] = {4, 11, 18};
        for (size_t k = 0; k < 4; k++) {
            for (size_t c = 0; c < 3; c++) {
                size_t i = sweep && k % 2 ? 2 - c : c;
                CHECK(gapbuf_insert(gb, cursor[i], &keys[k], 1) == GAPBUF_OK);
                for (size_t j = i; j < 3; j++) cursor[j]++;
            }
        }
        CHECK(text_is(gb, "foo(x,\ny);\nbar(x,\ny);\nbaz(x,\ny);\n"));
        CHECK(gapbuf_line_count(gb) == 7);
        CHECK(gapbuf_line_at(gb, cursor[2]) == 5);
        gapbuf_free(gb);
    }
}

static size_t next(const char *text, size_t pos) {
    gapbuf *gb = with_text(text);
    size_t r = gapbuf_next_grapheme(gb, pos);
    gapbuf_free(gb);
    return r;
}

static size_t prev(const char *text, size_t pos) {
    gapbuf *gb = with_text(text);
    size_t r = gapbuf_prev_grapheme(gb, pos);
    gapbuf_free(gb);
    return r;
}

static void graphemes_move_by_whole_cluster(void) {
    CHECK(next("ab", 0) == 1 && prev("ab", 2) == 1);
    CHECK(next("a\r\nb", 1) == 3 && prev("a\r\nb", 3) == 1);
    CHECK(next("e\xCC\x81x", 0) == 3 && prev("e\xCC\x81x", 3) == 0);
    /* Woman, zero width joiner, laptop. */
    const char *zwj = "\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB";
    CHECK(next(zwj, 0) == 11 && prev(zwj, 11) == 0);
    /* prev accepts a position inside a codepoint. */
    CHECK(prev("a\xC3\xA9", 2) == 1);
}

static void both_directions_agree_on_linking_characters(void) {
    /* From the official Unicode 18 tests. The first character of each pair
     * links to the next one, but it isn't a combining mark. Older versions of
     * utf8proc break the pair, so this compares the 2 directions. */
    const char *pairs[] = {"\xE1\xB3\xB5\xE0\xA4\x95",
                           "\xF0\x91\xA8\xBA\xF0\x91\xA8\x8B"};
    for (size_t i = 0; i < 2; i++) {
        size_t len = strlen(pairs[i]), first = next(pairs[i], 0);
        CHECK(prev(pairs[i], len) == (first == len ? 0 : first));
    }
}

static void invalid_utf8_moves_one_byte(void) {
    /* The code that this library came from jumped to the end of the text. */
    const char *text = "a\xFF" "bcdef\n";
    for (size_t i = 0; i < 8; i++) {
        CHECK(next(text, i) == i + 1);
        CHECK(prev(text, i + 1) == i);
    }
}

static void long_flag_runs_keep_their_pairs(void) {
    /* 41 regional indicators: 20 flags and 1 unpaired indicator. A fixed
     * lookback can't tell which indicators pair up. */
    char text[41 * 4 + 1] = {0};
    for (size_t i = 0; i < 41; i++) memcpy(text + i * 4, "\xF0\x9F\x87\xBA", 4);
    CHECK(prev(text, 164) == 160);
    CHECK(prev(text, 160) == 152);
    CHECK(prev(text, 152) == 144);
}

static void random_edits_match_the_model(void) {
    uint64_t x = 0x9E3779B97F4A7C15u;
    static uint8_t data[4096];
    for (long run = 0; run < random_runs; run++) {
        for (size_t i = 0; i < sizeof data; i++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            data[i] = (uint8_t)(x >> 32);
        }
        model_run(data, sizeof data);
    }
}

#define RUN(test)                                    \
    do {                                             \
        int before = failures;                       \
        test();                                      \
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", #test); \
        fflush(stdout);                              \
    } while (0)

int main(int argc, char **argv) {
    if (argc > 1) random_runs = strtol(argv[1], NULL, 10);
    RUN(new_buffer_is_empty);
    RUN(edits_change_the_text);
    RUN(version_counts_edits_that_change_bytes);
    RUN(invalid_arguments_change_nothing);
    RUN(text_too_large_for_memory_is_refused);
    RUN(lines_follow_newlines);
    RUN(many_newlines_can_arrive_at_once);
    RUN(newlines_are_found_at_every_offset);
    RUN(any_byte_can_be_stored);
    RUN(text_can_come_from_the_buffer_itself);
    RUN(contiguous_moves_the_gap_out_of_the_range);
    RUN(contiguous_moves_a_single_gap_the_shorter_way);
    RUN(distant_edits_leave_gaps_behind);
    RUN(gaps_share_their_room);
    RUN(replacing_across_gaps_finds_enough_room);
    RUN(contiguous_checks_its_range);
    RUN(every_allocation_failure_is_harmless);
    RUN(typing_allocates_rarely);
    RUN(many_lines_survive_long_gap_moves);
    RUN(multiple_cursors_edit_together);
    RUN(graphemes_move_by_whole_cluster);
    RUN(both_directions_agree_on_linking_characters);
    RUN(invalid_utf8_moves_one_byte);
    RUN(long_flag_runs_keep_their_pairs);
    RUN(random_edits_match_the_model);
    if (failures > 0) printf("%d checks failed\n", failures);
    return failures > 0;
}
