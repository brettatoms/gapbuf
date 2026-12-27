"""Generate editing sessions for bench/replay.c.

    sessions.py history REPO FILE OUT    replay the file's Git history as typing
    sessions.py KIND FILE OUT            simulate editor features on a file

KIND is lisp, block, html, or markdown. A session file has the initial text, the
edits, and the final text, which replay.c compares with the result.
"""
import difflib
import random
import re
import struct
import subprocess
import sys


class Session:
    def __init__(self, text):
        self.initial = bytes(text)
        self.text = bytearray(text)
        self.ops = []

    def edit(self, pos, delete, insert=b''):
        assert 0 <= pos and pos + delete <= len(self.text)
        self.text[pos:pos + delete] = insert
        self.ops.append((pos, delete, bytes(insert)))

    def type(self, pos, insert):
        for i in range(len(insert)):
            self.edit(pos + i, 0, insert[i:i + 1])
        return pos + len(insert)

    def backspace(self, end, count):
        for i in range(count):
            self.edit(end - 1 - i, 1)

    def type_at_all(self, places, insert):
        """Type with a cursor at each place, reversing the order each time."""
        places = sorted(places)
        for i in range(len(insert)):
            order = range(len(places))
            for n in order if i % 2 == 0 else reversed(order):
                # Cursors before this one have typed i or i + 1 characters.
                done = n * (i + 1) if i % 2 == 0 else n * i
                self.edit(places[n] + done + i, 0, insert[i:i + 1])

    def save(self, path):
        with open(path, 'wb') as f:
            f.write(struct.pack('<QQQ', len(self.initial), len(self.ops), len(self.text)))
            f.write(self.initial)
            f.write(self.text)
            for pos, delete, insert in self.ops:
                f.write(struct.pack('<QII', pos, delete, len(insert)) + insert)
        print(f'{path}: {len(self.initial)} to {len(self.text)} bytes, {len(self.ops)} edits')


PASTE = 400  # A longer change counts as a paste, not as typing.


def history(repo, name):
    git = lambda *a: subprocess.run(['git', '-C', repo, *a], check=True, capture_output=True).stdout
    commits = git('log', '--reverse', '--format=%h', '--diff-filter=AM', '--', name).decode().split()
    s = Session(git('show', f'{commits[0]}:{name}'))
    for commit in commits[1:]:
        new = git('show', f'{commit}:{name}')
        a, b = bytes(s.text).splitlines(True), new.splitlines(True)
        shift, starts = 0, [0]
        for line in a:
            starts.append(starts[-1] + len(line))
        for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, a, b, False).get_opcodes():
            if tag == 'equal':
                continue
            old, ins = b''.join(a[i1:i2]), b''.join(b[j1:j2])
            p = 0
            while p < min(len(old), len(ins)) and old[p] == ins[p]:
                p += 1
            q = 0
            while q < min(len(old), len(ins)) - p and old[-1 - q] == ins[-1 - q]:
                q += 1
            pos = starts[i1] + shift + p
            gone, added = len(old) - p - q, ins[p:len(ins) - q]
            if gone > PASTE:
                s.edit(pos, gone)
            else:
                s.backspace(pos + gone, gone)
            if len(added) > PASTE:
                s.edit(pos, 0, added)
            else:
                s.type(pos, added)
            shift += len(ins) - len(old)
        assert s.text == new
    return s


def line_starts(text, start, end):
    first = text.rfind(b'\n', 0, start) + 1
    return [first] + [first + m.end() for m in re.finditer(rb'\n(?=[^\n])', text[first:end])]


def matching(text, open_at, pair=b'()'):
    depth = 0
    for i in range(open_at, len(text)):
        if text[i] == pair[0]:
            depth += 1
        elif text[i] == pair[1]:
            depth -= 1
            if depth == 0:
                return i
    return None


def rename(s, rng):
    """Rename a symbol everywhere, with a cursor at each use."""
    words = re.findall(rb'[A-Za-z][A-Za-z0-9_-]{4,}', bytes(s.text))
    word = rng.choice([w for w in sorted(set(words)) if 5 <= words.count(w) <= 80] or words)
    places = [m.end() for m in re.finditer(rb'(?<![\w-])' + re.escape(word) + rb'(?![\w-])', bytes(s.text))]
    s.type_at_all(places, b'-renamed' if rng.random() < .5 else b'_v2')


def reindent(s, places):
    for n, p in enumerate(places):
        s.edit(p + 2 * n, 0, b'  ')


def lisp(s, rng):
    opens = [m.start() for m in re.finditer(rb'\((?=[a-z])', bytes(s.text))]
    at = rng.choice(opens)
    close = matching(s.text, at)
    if close is None:
        return
    # Wrap the form: the editor adds both parentheses and reindents the lines.
    s.edit(close + 1, 0, b')')
    at = s.type(at, b'(when ')
    reindent(s, line_starts(s.text, at, min(close + 7, at + 3000))[1:])
    # Type a new form with automatic closing parentheses.
    at = rng.choice([m.start() for m in re.finditer(rb'\n\n', bytes(s.text))]) + 1
    for part in (b'(defn helper [x y]\n  ', b'(let [z ', b'(+ x y)'):
        s.edit(at, 0, b'()')
        at = s.type(at + 1, part.strip(b'()'))


def block(s, rng):
    text = bytes(s.text)
    # Comment out a block of lines, and then change your mind.
    places = line_starts(text, at := rng.randrange(len(text) - 2000), at + rng.randrange(200, 1500))
    for n, p in enumerate(places):
        s.edit(p + 3 * n, 0, b'// ')
    for p in places:
        s.edit(p, 3)
    # Type a line. Accepting a completion adds an import at the top.
    at = s.text.find(b'\n', rng.randrange(len(s.text) - 100)) + 1
    for part in (b'    value = compute(', b'item, options', b');\n'):
        at = s.type(at, part)
        new = b'#include "compute.h"\n'
        s.edit(0, 0, new)
        at += len(new)


def html(s, rng):
    # Rename an element. The editor changes both tags with each keystroke.
    text = bytes(s.text)
    tags = [m for m in re.finditer(rb'<(p|td|tr|li|ul|div|span|table|section|a)\b', text)]
    for _ in range(20):
        m = rng.choice(tags)
        depth = 1
        for n in re.finditer(rb'<(/?)' + m[1] + rb'\b', text[m.end():]):
            depth += -1 if n[1] else 1
            if depth == 0:
                s.type_at_all([m.end(), m.end() + n.end()], b'-panel')
                break
        else:
            continue
        break
    at = rng.choice(tags).start()
    s.edit(at, 0, b'<em></em>')
    s.type(at + 4, b'emphasis in the text')


def markdown(s, rng):
    # Type a sentence with a reference link, which is defined at the end.
    text = bytes(s.text)
    at = rng.choice([m.end() for m in re.finditer(rb'\.\n', text)] or [0])
    at = s.type(at, b'For more information, see [the guide][ref].\n')
    s.type(len(s.text), b'\n[ref]: https://example.com/guide\n')
    # Type in a table cell. The editor realigns the column in every row.
    rows = [m.start() for m in re.finditer(rb'(?m)^\|', bytes(s.text))]
    if rows:
        first = rng.randrange(len(rows))
        table = rows[first:first + 25]
        for _ in range(12):
            for n, p in enumerate(table):
                s.edit(p + 1 + n, 0, b' ')
            table = [p + n for n, p in enumerate(table)]
    # Renumber a list.
    items = [m.start(1) for m in re.finditer(rb'(?m)^(\d)\. ', bytes(s.text))]
    for p in items[:40]:
        s.edit(p, 1, b'1')


def features(kind, name):
    rng = random.Random(1)
    s = Session(open(name, 'rb').read())
    for _ in range(60):
        globals()[kind](s, rng)
        rename(s, rng)
        # A formatter changes spacing in a few places across the file on save.
        for _ in range(8):
            p = s.text.find(b' ', rng.randrange(len(s.text) - 100))
            if p >= 0:
                s.edit(p, 1, b' ')
    return s


if __name__ == '__main__':
    if sys.argv[1] == 'history':
        history(*sys.argv[2:4]).save(sys.argv[4])
    else:
        features(*sys.argv[1:3]).save(sys.argv[3])
