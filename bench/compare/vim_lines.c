/* Runs the line storage from Vim, a tree of blocks, for the benchmarks.
 *
 * This links with all of Vim except its main function, the way that Vim's own
 * unit tests do. It uses the functions in memline.c, and nothing in Vim is
 * changed. Undo, marks, and the swap file aren't used.
 *
 * Vim stores lines, and the benchmark uses byte positions. This converts between
 * them with ml_find_line_or_offset, which is also what Vim's :goto command uses.
 * Vim itself knows the line and column of the cursor, so it needs fewer of these
 * conversions. The text is the lines of the buffer with '\n' between them.
 *
 * Vim is distributed under the Vim license.
 */
#define NO_VIM_MAIN
#include "main.c"

typedef struct {
    buf_T *buf;
    size_t len;
} vim_text;

static void require(int ok) {
    if (!ok) abort();
}

static void bvim_start(void) {
    static int started;
    static char *argv[] = {"vim", NULL};
    if (started) return;
    started = 1;
    CLEAR_FIELD(params);
    params.argc = 1;
    params.argv = argv;
    common_init_1();
    common_init_2(&params);
    set_option_value_give_err((char_u *)"encoding", 0, (char_u *)"utf-8", 0);
    /* Keep everything in memory. */
    set_option_value_give_err((char_u *)"swapfile", 0, NULL, OPT_GLOBAL);
    set_option_value_give_err((char_u *)"maxmem", 2000000, NULL, 0);
    set_option_value_give_err((char_u *)"maxmemtot", 2000000, NULL, 0);
}

vim_text *bvim_new(void) {
    bvim_start();
    vim_text *t = calloc(1, sizeof *t);
    require(t != NULL);
    t->buf = buflist_new(NULL, NULL, 1L, BLN_NEW);
    require(t->buf != NULL);
    t->buf->b_p_swf = FALSE;
    curbuf = t->buf;
    require(ml_open(t->buf) == OK);
    return t;
}

void bvim_free(vim_text *t) {
    curbuf = curwin->w_buffer;
    ml_close(t->buf, TRUE);
    wipe_buffer(t->buf, FALSE);
    free(t);
}

size_t bvim_length(const vim_text *t) {
    return t->len;
}

/* Find the line (from 1) and the column of a position. */
static linenr_T find(vim_text *t, size_t at, size_t *col) {
    curbuf = t->buf;
    /* An empty buffer has no index of byte positions yet. */
    if (at == 0) {
        *col = 0;
        return 1;
    }
    long offset = (long)at;
    linenr_T line = (linenr_T)ml_find_line_or_offset(t->buf, 0, &offset);
    require(line > 0);
    *col = (size_t)offset;
    return line;
}

size_t bvim_line_of(vim_text *t, size_t pos) {
    size_t col;
    return (size_t)find(t, pos, &col) - 1;
}

size_t bvim_line_start(vim_text *t, size_t line) {
    curbuf = t->buf;
    if (line >= (size_t)t->buf->b_ml.ml_line_count) return t->len;
    if (line == 0) return 0;
    return (size_t)ml_find_line_or_offset(t->buf, (linenr_T)line + 1, NULL);
}

/* Return a new line made of 3 parts, in memory that Vim owns. */
static char_u *join(const char_u *a, size_t an, const char *b, size_t bn,
                    const char_u *c, size_t cn) {
    char_u *line = alloc(an + bn + cn + 1);
    require(line != NULL);
    mch_memmove(line, a, an);
    mch_memmove(line + an, b, bn);
    mch_memmove(line + an + bn, c, cn);
    line[an + bn + cn] = NUL;
    return line;
}

static void replace_line(linenr_T n, char_u *line, size_t len) {
    require(ml_replace_len(n, line, (colnr_T)len, FALSE, FALSE) == OK);
}

void bvim_insert(vim_text *t, size_t at, const char *text, size_t n) {
    if (n == 0) return;
    size_t col;
    linenr_T line = find(t, at, &col);
    char_u *old = ml_get_buf(t->buf, line, FALSE);
    size_t old_len = (size_t)ml_get_buf_len(t->buf, line);
    const char *end = text + n, *stop = memchr(text, '\n', n);
    t->len += n;
    if (stop == NULL) {
        char_u *new = join(old, col, text, n, old + col, old_len - col);
        replace_line(line, new, old_len + n);
        return;
    }
    /* The first line gets the text before the first newline. The text after the
     * last one joins the rest of the old line. */
    const char *last = end;
    while (last[-1] != '\n') last--;
    size_t tail = (size_t)(end - last), first = (size_t)(stop - text);
    size_t after_len = tail + old_len - col;
    char_u *after = join((const char_u *)"", 0, last, tail, old + col,
                         old_len - col);
    replace_line(line, join(old, col, text, first, NULL, 0), col + first);
    for (const char *p = stop + 1; p < last; p = stop + 1) {
        stop = memchr(p, '\n', (size_t)(end - p));
        char_u *new = vim_strnsave((char_u *)p, (size_t)(stop - p));
        require(new != NULL);
        require(ml_append_buf(t->buf, line++, new, (colnr_T)(stop - p) + 1,
                              TRUE) == OK);
        vim_free(new);
    }
    require(ml_append_buf(t->buf, line, after, (colnr_T)after_len + 1, TRUE) ==
            OK);
    vim_free(after);
}

/* Vim loads a file by appending its lines to an empty buffer. */
void bvim_load(vim_text *t, char *text, size_t n) {
    curbuf = t->buf;
    linenr_T line = 0;
    char *p = text, *end = text + n;
    for (;;) {
        char *stop = memchr(p, '\n', (size_t)(end - p));
        size_t len = (size_t)((stop != NULL ? stop : end) - p);
        char saved = NUL;
        /* The last line is a copy, because the text has no byte after it. */
        char_u *copy = stop != NULL ? NULL : vim_strnsave((char_u *)p, len);
        if (stop != NULL) {
            saved = *stop;
            *stop = NUL;
        }
        require(ml_append_buf(t->buf, line++, copy != NULL ? copy : (char_u *)p,
                              (colnr_T)len + 1, TRUE) == OK);
        vim_free(copy);
        if (stop == NULL) break;
        *stop = saved;
        p = stop + 1;
    }
    require(ml_delete(line + 1) == OK); /* The line of the empty buffer. */
    t->len = n;
}

void bvim_delete(vim_text *t, size_t at, size_t n) {
    if (n == 0) return;
    size_t col, last_col;
    linenr_T line = find(t, at, &col), last = find(t, at + n, &last_col);
    /* ml_get_buf returns memory that the next call can change. */
    size_t tail_len = (size_t)ml_get_buf_len(t->buf, last) - last_col;
    char_u *tail = vim_strnsave(ml_get_buf(t->buf, last, FALSE) + last_col,
                                tail_len);
    require(tail != NULL);
    char_u *old = ml_get_buf(t->buf, line, FALSE);
    replace_line(line, join(old, col, "", 0, tail, tail_len), col + tail_len);
    vim_free(tail);
    for (linenr_T i = last; i > line; i--) require(ml_delete(line + 1) == OK);
    t->len -= n;
}

/* Call visit with each piece of the text in [at, end), until it returns 0. */
void bvim_read(vim_text *t, size_t at, size_t end,
              int (*visit)(void *ctx, const char *p, size_t n), void *ctx) {
    if (at >= end) return;
    size_t col;
    linenr_T line = find(t, at, &col);
    while (at < end) {
        const char *p = (const char *)ml_get_buf(t->buf, line, FALSE);
        size_t n = (size_t)ml_get_buf_len(t->buf, line) - col;
        if (n > end - at) n = end - at;
        if (n > 0 && !visit(ctx, p + col, n)) return;
        at += n;
        if (at < end) {
            if (!visit(ctx, "\n", 1)) return;
            at++;
        }
        line++;
        col = 0;
    }
}
