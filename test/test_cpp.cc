// Checks that the headers compile and link as C++.
#include "../gapbuf.h"
#include "../gapbuf_grapheme.h"

int main() {
    gapbuf *gb = gapbuf_new(nullptr);
    bool ok = gb != nullptr && gapbuf_insert(gb, 0, "a\nb", 3) == GAPBUF_OK &&
              gapbuf_line_count(gb) == 2 && gapbuf_next_grapheme(gb, 0) == 1;
    gapbuf_free(gb);
    return ok ? 0 : 1;
}
