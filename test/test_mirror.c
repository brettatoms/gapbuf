/* Tests for gapbuf_mirror. Run them with ThreadSanitizer too: the last 2 tests
 * use several threads. */
#include "../gapbuf_mirror.h"
#include "heap.h"

#include <pthread.h>

static uint64_t seed = 88172645463325252u;

static size_t random_below(size_t n) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (size_t)(seed >> 11) % n;
}

/* A checksum of the text and of the line index. */
static uint64_t checksum(const gapbuf *gb) {
    uint64_t h = 14695981039346656037u;
    size_t n;
    const uint8_t *p;
    for (size_t pos = 0; (p = gapbuf_chunk(gb, pos, &n)) != NULL; pos += n)
        for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211u;
    size_t lines = gapbuf_line_count(gb);
    for (size_t i = 0; i < lines; i += 1 + lines / 50)
        h = (h ^ gapbuf_line_start(gb, i)) * 1099511628211u;
    return h ^ lines;
}

static gapbuf *with_text(const char *text) {
    gapbuf *gb = gapbuf_new(NULL);
    REQUIRE(gb != NULL);
    REQUIRE(gapbuf_insert(gb, 0, text, strlen(text)) == GAPBUF_OK);
    return gb;
}

static void edit(gapbuf *gb, gapbuf_mirror *m, size_t start, size_t old_n,
                 const char *text) {
    REQUIRE(gapbuf_replace(gb, start, old_n, text, strlen(text)) == GAPBUF_OK);
    gapbuf_mirror_record(m, start, old_n, text, strlen(text));
}

static int text_is(const gapbuf *gb, const char *expected) {
    char out[256];
    size_t n = strlen(expected);
    return gb != NULL && gapbuf_length(gb) == n &&
           gapbuf_copy(gb, 0, n, out) == GAPBUF_OK &&
           memcmp(out, expected, n) == 0;
}

static void snapshots_have_the_current_text(void) {
    gapbuf *gb = with_text("one\ntwo\n");
    gapbuf_mirror *m = gapbuf_mirror_new(gb, NULL);
    REQUIRE(m != NULL);
    REQUIRE(text_is(gapbuf_mirror_take(m), "one\ntwo\n"));
    gapbuf_mirror_release(m);

    edit(gb, m, 3, 0, "!");
    edit(gb, m, 0, 1, "");
    edit(gb, m, 4, 3, "TWO\n2");
    const gapbuf *s = gapbuf_mirror_take(m);
    REQUIRE(text_is(s, "ne!\nTWO\n2\n"));
    REQUIRE(gapbuf_line_count(s) == 4 && gapbuf_line_start(s, 2) == 8);
    gapbuf_mirror_release(m);

    s = gapbuf_mirror_take(m); /* No edits since the last one. */
    REQUIRE(text_is(s, "ne!\nTWO\n2\n"));
    gapbuf_mirror_release(m);
    gapbuf_mirror_free(m);
    gapbuf_mirror_free(NULL);
    gapbuf_free(gb);
}

static void snapshots_do_not_change(void) {
    gapbuf *gb = with_text("abc");
    gapbuf_mirror *m = gapbuf_mirror_new(gb, NULL);
    const gapbuf *s = gapbuf_mirror_take(m);
    edit(gb, m, 3, 0, "def");
    REQUIRE(text_is(s, "abc") && text_is(gb, "abcdef"));
    REQUIRE(gapbuf_mirror_take(m) == NULL); /* Still in use. */
    REQUIRE(text_is(s, "abc"));
    gapbuf_mirror_release(m);
    REQUIRE(text_is(gapbuf_mirror_take(m), "abcdef"));
    gapbuf_mirror_release(m);
    gapbuf_mirror_free(m);
    gapbuf_free(gb);
}

static void missed_edits_are_noticed(void) {
    gapbuf *gb = with_text("abc");
    gapbuf_mirror *m = gapbuf_mirror_new(gb, NULL);
    REQUIRE(text_is(gapbuf_mirror_take(m), "abc"));
    gapbuf_mirror_release(m);
    /* Not recorded at all. */
    REQUIRE(gapbuf_insert(gb, 0, "1", 1) == GAPBUF_OK);
    REQUIRE(text_is(gapbuf_mirror_take(m), "1abc"));
    gapbuf_mirror_release(m);
    /* Not recorded, and followed by an edit that is. */
    REQUIRE(gapbuf_insert(gb, 0, "2", 1) == GAPBUF_OK);
    edit(gb, m, 5, 0, "3");
    REQUIRE(text_is(gapbuf_mirror_take(m), "21abc3"));
    gapbuf_mirror_release(m);
    /* Recorded, although it failed. */
    REQUIRE(gapbuf_insert(gb, 99, "x", 1) == GAPBUF_EINVAL);
    gapbuf_mirror_record(m, 99, 0, "x", 1);
    REQUIRE(text_is(gapbuf_mirror_take(m), "21abc3"));
    gapbuf_mirror_release(m);
    /* An edit that changes nothing. */
    edit(gb, m, 2, 0, "");
    edit(gb, m, 0, 1, "");
    REQUIRE(text_is(gapbuf_mirror_take(m), "1abc3"));
    gapbuf_mirror_release(m);
    gapbuf_mirror_free(m);
    gapbuf_free(gb);
}

static void many_edits_use_little_memory(void) {
    /* Without a snapshot, the record of the edits can't grow forever. */
    test_heap heap = {0, 0, 0, 0, 0};
    gapbuf_allocator a = heap_allocator(&heap);
    gapbuf *gb = with_text("start\n");
    gapbuf_mirror *m = gapbuf_mirror_new(gb, &a);
    REQUIRE(gapbuf_mirror_take(m) != NULL);
    size_t most = 0;
    for (size_t i = 0; i < 200000; i++) {
        edit(gb, m, random_below(gapbuf_length(gb) + 1), 0, "x");
        edit(gb, m, random_below(gapbuf_length(gb)), 1, "");
        if (heap.live_bytes > most) most = heap.live_bytes;
    }
    REQUIRE(most < 100000);
    gapbuf_mirror_release(m);
    /* The same for a few edits with a lot of text. */
    REQUIRE(gapbuf_mirror_take(m) != NULL);
    static char paste[10001];
    memset(paste, 'p', 10000);
    for (size_t i = 0; i < 30; i++) {
        edit(gb, m, 0, 0, paste);
        edit(gb, m, 0, 10000, "");
        if (heap.live_bytes > most) most = heap.live_bytes;
    }
    REQUIRE(most < 100000);
    gapbuf_mirror_release(m);
    const gapbuf *s = gapbuf_mirror_take(m);
    REQUIRE(s != NULL && checksum(s) == checksum(gb));
    gapbuf_mirror_release(m);
    gapbuf_mirror_free(m);
    gapbuf_free(gb);
    REQUIRE(heap.live_blocks == 0 && heap.live_bytes == 0);
}

static void typing_is_replayed_and_not_copied(void) {
    /* Replaying allocates rarely. Copying would touch all 1 MB. */
    enum { SIZE = 1000000 };
    char *text = malloc(SIZE + 1);
    REQUIRE(text != NULL);
    memset(text, 'a', SIZE);
    text[SIZE] = '\0';
    gapbuf *gb = with_text(text);
    test_heap heap = {0, 0, 0, 0, 0};
    gapbuf_allocator a = heap_allocator(&heap);
    gapbuf_mirror *m = gapbuf_mirror_new(gb, &a);
    const gapbuf *s = gapbuf_mirror_take(m);
    REQUIRE(s != NULL);
    gapbuf_mirror_release(m);
    uint64_t version = gapbuf_version(s);
    for (size_t i = 0; i < 1000; i++) edit(gb, m, 500000 + i, 0, "x");
    s = gapbuf_mirror_take(m);
    REQUIRE(checksum(s) == checksum(gb));
    /* Typing in one place is recorded as a single edit. */
    REQUIRE(gapbuf_version(s) == version + 1);
    gapbuf_mirror_release(m);
    gapbuf_mirror_free(m);
    gapbuf_free(gb);
    free(text);
}

/* Make a random edit. Records most of them. */
static void random_edit(gapbuf *gb, gapbuf_mirror *m) {
    static const char *const texts[] = {"", "x", "\n", "word", "a\nb\nc\n"};
    size_t len = gapbuf_length(gb), start = random_below(len + 1);
    size_t old_n = random_below(3) == 0 ? random_below(len - start + 1) : 0;
    if (old_n > 50) old_n %= 50;
    const char *text = texts[random_below(5)];
    if (len > 20000) old_n = len - start;
    REQUIRE(gapbuf_replace(gb, start, old_n, text, strlen(text)) == GAPBUF_OK);
    if (random_below(500) != 0)
        gapbuf_mirror_record(m, start, old_n, text, strlen(text));
}

static void random_edits_with_failing_allocations(void) {
    for (int run = 0; run < 200; run++) {
        test_heap heap = {0, 0, 0, 0, 0};
        gapbuf_allocator a = heap_allocator(&heap);
        gapbuf *gb = with_text("text\n");
        gapbuf_mirror *m = gapbuf_mirror_new(gb, &a);
        REQUIRE(m != NULL);
        const gapbuf *s = NULL;
        uint64_t expected = 0;
        for (int i = 0; i < 500; i++) {
            if (random_below(20) == 0) heap.fail_in = 1 + random_below(4);
            random_edit(gb, m);
            if (random_below(8) != 0) continue;
            if (s != NULL) {
                REQUIRE(gapbuf_mirror_take(m) == NULL);
                REQUIRE(checksum(s) == expected);
                gapbuf_mirror_release(m);
                s = NULL;
            } else {
                s = gapbuf_mirror_take(m);
                expected = checksum(gb);
                REQUIRE(s != NULL || heap.failures > 0);
                heap.failures = 0;
            }
        }
        if (s != NULL) gapbuf_mirror_release(m);
        heap.fail_in = 0;
        s = gapbuf_mirror_take(m);
        REQUIRE(s != NULL && checksum(s) == checksum(gb));
        gapbuf_mirror_release(m);
        gapbuf_mirror_free(m);
        gapbuf_free(gb);
        REQUIRE(heap.live_blocks == 0 && heap.live_bytes == 0);
    }
}

/* A background thread that reads snapshots, as a parser does. */
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t ready;
    gapbuf_mirror *mirror;
    const gapbuf *snapshot; /* Protected by lock. */
    uint64_t expected;      /* Protected by lock. */
    int stop;               /* Protected by lock. */
    int done;               /* Only the worker uses it until it exits. */
} worker;

static void *work(void *arg) {
    worker *w = arg;
    for (;;) {
        pthread_mutex_lock(&w->lock);
        while (w->snapshot == NULL && !w->stop)
            pthread_cond_wait(&w->ready, &w->lock);
        const gapbuf *s = w->snapshot;
        uint64_t expected = w->expected;
        w->snapshot = NULL;
        pthread_mutex_unlock(&w->lock);
        if (s == NULL) return NULL;
        /* The other thread edits its buffer during these reads. */
        for (int i = 0; i < 3; i++) REQUIRE(checksum(s) == expected);
        w->done++;
        /* The release is the only thing that tells the other thread. */
        gapbuf_mirror_release(w->mirror);
    }
}

static void threads_read_while_another_edits(void) {
    enum { WORKERS = 3 };
    gapbuf *gb = with_text("text\n");
    worker w[WORKERS];
    pthread_t threads[WORKERS];
    for (int i = 0; i < WORKERS; i++) {
        w[i] = (worker){.mirror = gapbuf_mirror_new(gb, NULL)};
        REQUIRE(w[i].mirror != NULL);
        REQUIRE(pthread_mutex_init(&w[i].lock, NULL) == 0);
        REQUIRE(pthread_cond_init(&w[i].ready, NULL) == 0);
        REQUIRE(pthread_create(&threads[i], NULL, work, &w[i]) == 0);
    }
    int taken[WORKERS] = {0}, least = 0;
    /* Edit until each worker has read enough snapshots. */
    for (long edits = 0; least < 300 || edits < 20000; edits++) {
        static const char *const texts[] = {"x", "\n", "more text\n"};
        size_t len = gapbuf_length(gb);
        const char *text = texts[random_below(3)];
        size_t start = random_below(4) == 0 ? random_below(len + 1) : len / 2;
        size_t old_n = len > 5000 ? len - start : 0;
        REQUIRE(gapbuf_replace(gb, start, old_n, text, strlen(text)) ==
                GAPBUF_OK);
        least = taken[0];
        for (int i = 0; i < WORKERS; i++) {
            gapbuf_mirror_record(w[i].mirror, start, old_n, text, strlen(text));
            const gapbuf *s = gapbuf_mirror_take(w[i].mirror);
            if (s != NULL) {
                pthread_mutex_lock(&w[i].lock);
                w[i].snapshot = s;
                w[i].expected = checksum(gb);
                pthread_cond_signal(&w[i].ready);
                pthread_mutex_unlock(&w[i].lock);
                taken[i]++;
            }
            if (taken[i] < least) least = taken[i];
        }
    }
    for (int i = 0; i < WORKERS; i++) {
        pthread_mutex_lock(&w[i].lock);
        w[i].stop = 1;
        pthread_cond_signal(&w[i].ready);
        pthread_mutex_unlock(&w[i].lock);
        REQUIRE(pthread_join(threads[i], NULL) == 0);
        REQUIRE(w[i].done == taken[i]);
        gapbuf_mirror_free(w[i].mirror);
        pthread_mutex_destroy(&w[i].lock);
        pthread_cond_destroy(&w[i].ready);
    }
    gapbuf_free(gb);
}

typedef struct {
    const gapbuf *snapshot;
    uint64_t expected;
} reader;

static void *read_once(void *arg) {
    const reader *r = arg;
    REQUIRE(checksum(r->snapshot) == r->expected);
    return NULL;
}

static void threads_share_one_snapshot(void) {
    enum { READERS = 4 };
    gapbuf *gb = with_text("text\n");
    gapbuf_mirror *m = gapbuf_mirror_new(gb, NULL);
    for (int round = 0; round < 50; round++) {
        for (int i = 0; i < 100; i++) random_edit(gb, m);
        reader r = {gapbuf_mirror_take(m), checksum(gb)};
        REQUIRE(r.snapshot != NULL);
        pthread_t threads[READERS];
        for (int i = 0; i < READERS; i++)
            REQUIRE(pthread_create(&threads[i], NULL, read_once, &r) == 0);
        for (int i = 0; i < 100; i++) random_edit(gb, m);
        for (int i = 0; i < READERS; i++)
            REQUIRE(pthread_join(threads[i], NULL) == 0);
        gapbuf_mirror_release(m);
    }
    gapbuf_mirror_free(m);
    gapbuf_free(gb);
}

#define RUN(test)             \
    do {                      \
        test();               \
        puts("ok   " #test);  \
        fflush(stdout);       \
    } while (0)

int main(void) {
    RUN(snapshots_have_the_current_text);
    RUN(snapshots_do_not_change);
    RUN(missed_edits_are_noticed);
    RUN(many_edits_use_little_memory);
    RUN(typing_is_replayed_and_not_copied);
    RUN(random_edits_with_failing_allocations);
    RUN(threads_read_while_another_edits);
    RUN(threads_share_one_snapshot);
    return 0;
}
