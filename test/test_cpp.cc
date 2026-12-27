// Checks that the headers compile and link as C++.
#include "../gapbuf.h"
#include "../gapbuf_grapheme.h"
#include "../gapbuf_mirror.h"

int main() {
    gapbuf *gb = gapbuf_new(nullptr);
    bool ok = gb != nullptr && gapbuf_insert(gb, 0, "a\nb", 3) == GAPBUF_OK &&
              gapbuf_line_count(gb) == 2 && gapbuf_next_grapheme(gb, 0) == 1;
    gapbuf_mirror *mirror = gapbuf_mirror_new(gb, nullptr);
    const gapbuf *snapshot = mirror ? gapbuf_mirror_take(mirror) : nullptr;
    ok = ok && snapshot != nullptr && gapbuf_length(snapshot) == 3;
    if (snapshot != nullptr) gapbuf_mirror_release(mirror);
    gapbuf_mirror_free(mirror);
    gapbuf_free(gb);
    return ok ? 0 : 1;
}
