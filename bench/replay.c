/* Replays sessions from bench/sessions.py. Prints the average time for each
 * edit, from the fastest of several rounds, and checks the final text. */
#define _POSIX_C_SOURCE 199309L
#include "../gapbuf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TOTAL_NS 300e6

static double now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

static void require(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "%s\n", what);
    exit(1);
}

static uint64_t read_uint(const uint8_t **p, size_t size) {
    uint64_t v = 0;
    for (size_t i = 0; i < size; i++) v |= (uint64_t)(*p)[i] << (8 * i);
    *p += size;
    return v;
}

static void replay(const char *name) {
    FILE *f = fopen(name, "rb");
    require(f != NULL, name);
    require(fseek(f, 0, SEEK_END) == 0, name);
    long size = ftell(f);
    require(size >= 24, name);
    rewind(f);
    uint8_t *file = malloc((size_t)size);
    require(file != NULL && fread(file, 1, (size_t)size, f) == (size_t)size, name);
    fclose(f);

    const uint8_t *p = file;
    size_t initial = read_uint(&p, 8), edits = read_uint(&p, 8);
    size_t final = read_uint(&p, 8);
    const uint8_t *start = p + initial + final;

    double best = 0, begin = now_ns();
    for (int round = 0; round < 3 || now_ns() - begin < TOTAL_NS; round++) {
        gapbuf *gb = gapbuf_new(NULL);
        require(gb != NULL && gapbuf_insert(gb, 0, p, initial) == GAPBUF_OK, "load failed");
        const uint8_t *q = start;
        double t = now_ns();
        for (size_t i = 0; i < edits; i++) {
            size_t pos = read_uint(&q, 8), old_n = read_uint(&q, 4);
            size_t n = read_uint(&q, 4);
            require(gapbuf_replace(gb, pos, old_n, q, n) == GAPBUF_OK, "edit failed");
            q += n;
        }
        t = (now_ns() - t) / (double)edits;
        if (round == 0 || t < best) best = t;
        if (round == 0) {
            uint8_t *out = malloc(final + 1);
            require(out != NULL && gapbuf_length(gb) == final &&
                    gapbuf_copy(gb, 0, final, out) == GAPBUF_OK &&
                    memcmp(out, p + initial, final) == 0, "wrong text");
            free(out);
        }
        gapbuf_free(gb);
    }
    const char *base = strrchr(name, '/');
    printf("%-28s %8zu bytes %8zu edits %9.1f ns\n", base ? base + 1 : name,
           final, edits, best);
    free(file);
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) replay(argv[i]);
    return 0;
}
