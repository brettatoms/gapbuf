/* Runs Unicode's GraphemeBreakTest.txt against gapbuf_grapheme. Usage:
 *
 *     test_unicode FILE     run the cases in FILE
 *     test_unicode          print the Unicode version that utf8proc implements
 *
 * A line lists codepoints in hexadecimal. A division sign marks a boundary and
 * a multiplication sign marks the absence of one.
 */
#include "../gapbuf_grapheme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

#define BREAK "\xC3\xB7"
#define NO_BREAK "\xC3\x97"

/* Check every boundary in both directions with the gap at each position. */
static int passes(const uint8_t *text, size_t n, const size_t *bounds,
                  size_t count) {
    int ok = 1;
    for (size_t gap = 0; gap <= n; gap++) {
        gapbuf *gb = gapbuf_new(NULL);
        if (gb == NULL || gapbuf_insert(gb, 0, text + gap, n - gap) ||
            gapbuf_insert(gb, 0, text, gap))
            exit(1);
        for (size_t i = 0; i + 1 < count; i++) {
            ok &= gapbuf_next_grapheme(gb, bounds[i]) == bounds[i + 1];
            ok &= gapbuf_prev_grapheme(gb, bounds[i + 1]) == bounds[i];
        }
        gapbuf_free(gb);
    }
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        puts(utf8proc_unicode_version());
        return 0;
    }
    FILE *f = fopen(argv[1], "r");
    if (f == NULL) {
        perror(argv[1]);
        return 1;
    }
    char line[4096];
    int cases = 0, failed = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        uint8_t text[256];
        size_t bounds[64], n = 0, count = 0;
        line[strcspn(line, "#")] = '\0';
        for (char *p = strtok(line, " \t\r\n"); p != NULL;
             p = strtok(NULL, " \t\r\n")) {
            if (n + 4 > sizeof text || count == 64) return 1;
            if (strcmp(p, BREAK) == 0)
                bounds[count++] = n;
            else if (strcmp(p, NO_BREAK) != 0)
                n += (size_t)utf8proc_encode_char(
                    (utf8proc_int32_t)strtol(p, NULL, 16), text + n);
        }
        if (count == 0) continue;
        cases++;
        if (!passes(text, n, bounds, count)) {
            printf("case %d failed\n", cases);
            failed++;
        }
    }
    fclose(f);
    printf("%d cases, %d failed\n", cases, failed);
    return cases == 0 || failed > 0;
}
