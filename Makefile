# make         build the static libraries
# make test    run the tests
# make check   run everything that must pass before a commit
# make valgrind
#              run the tests under Valgrind (Linux)
# make unicode download and run Unicode's own grapheme tests
# make threads run the mirror tests with ThreadSanitizer
# make fuzz    fuzz for FUZZ_TIME seconds (needs a clang with libFuzzer)
# make bench   run the benchmarks

CFLAGS ?= -O2 -g
CXXFLAGS ?= -O2 -g
B := build

STD := -std=c11
WARN := -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion \
	-Wcast-qual -Wcast-align -Wpointer-arith -Wstrict-prototypes \
	-Wmissing-prototypes -Wvla -Wundef
SAN := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
	-fno-omit-frame-pointer
TSAN := -O1 -g -fsanitize=thread -fno-omit-frame-pointer
# Gaps are left behind all the time with these settings, and they fill up fast.
SMALL := -DFAR=8 -DCRUMB=2 -DNL_CRUMB=1

# -isystem keeps utf8proc's header out of our warnings.
UTF8PROC_CFLAGS := $(patsubst -I%,-isystem %,$(shell pkg-config --cflags libutf8proc))
UTF8PROC_LIBS := $(shell pkg-config --libs libutf8proc)

# The newest Homebrew LLVM, or clang from PATH. Apple's clang has no libFuzzer.
FUZZ_CC ?= $(or $(lastword $(sort $(wildcard /opt/homebrew/opt/llvm*/bin/clang))),clang)
FUZZ_TIME ?= 60

LIB := gapbuf.c gapbuf_grapheme.c
HDR := gapbuf.h gapbuf_grapheme.h gapbuf_mirror.h
TEST := test/test_gapbuf.c $(LIB)
MIRROR := test/test_mirror.c gapbuf_mirror.c gapbuf.c

.PHONY: all test check sanitize valgrind analyze cpp threads unicode fuzz bench clean

all: $(B)/libgapbuf.a $(B)/libgapbuf_grapheme.a $(B)/libgapbuf_mirror.a

$(B):
	mkdir -p $@

$(B)/gapbuf.o: gapbuf.c $(HDR) | $(B)
	$(CC) $(STD) $(WARN) $(CFLAGS) -c $< -o $@

$(B)/gapbuf_grapheme.o: gapbuf_grapheme.c $(HDR) | $(B)
	$(CC) $(STD) $(WARN) $(CFLAGS) $(UTF8PROC_CFLAGS) -c $< -o $@

$(B)/gapbuf_mirror.o: gapbuf_mirror.c $(HDR) | $(B)
	$(CC) $(STD) $(WARN) $(CFLAGS) -c $< -o $@

$(B)/lib%.a: $(B)/%.o
	$(AR) rcs $@ $^

$(B)/test: $(TEST) $(HDR) test/model.h test/heap.h | $(B)
	$(CC) $(STD) $(WARN) -Werror $(CFLAGS) $(UTF8PROC_CFLAGS) $(TEST) $(UTF8PROC_LIBS) -o $@

$(B)/test-san: $(TEST) $(HDR) test/model.h test/heap.h | $(B)
	$(CC) $(STD) $(WARN) -Werror $(SAN) $(UTF8PROC_CFLAGS) $(TEST) $(UTF8PROC_LIBS) -o $@

$(B)/test-san-small: $(TEST) $(HDR) test/model.h test/heap.h | $(B)
	$(CC) $(STD) $(WARN) -Werror $(SAN) $(SMALL) $(UTF8PROC_CFLAGS) $(TEST) $(UTF8PROC_LIBS) -o $@

$(B)/test-mirror: $(MIRROR) $(HDR) test/heap.h | $(B)
	$(CC) $(STD) $(WARN) -Werror $(CFLAGS) $(MIRROR) -pthread -o $@

$(B)/test-mirror-san: $(MIRROR) $(HDR) test/heap.h | $(B)
	$(CC) $(STD) $(WARN) -Werror $(SAN) $(SMALL) $(MIRROR) -pthread -o $@

$(B)/test-mirror-tsan: $(MIRROR) $(HDR) test/heap.h | $(B)
	$(CC) $(STD) $(WARN) -Werror $(TSAN) $(MIRROR) -pthread -o $@

$(B)/test-cpp: test/test_cpp.cc all
	$(CXX) $(CXXFLAGS) -Wall -Wextra -Werror $< $(B)/libgapbuf_mirror.a $(B)/libgapbuf_grapheme.a $(B)/libgapbuf.a $(UTF8PROC_LIBS) -o $@

$(B)/test-unicode: test/test_unicode.c $(LIB) $(HDR) | $(B)
	$(CC) $(STD) $(WARN) -Werror $(SAN) $(UTF8PROC_CFLAGS) test/test_unicode.c $(LIB) $(UTF8PROC_LIBS) -o $@

$(B)/fuzz: fuzz/fuzz_gapbuf.c $(LIB) $(HDR) test/model.h test/heap.h | $(B)
	$(FUZZ_CC) $(STD) $(SAN) $(SMALL) -fsanitize=fuzzer $(UTF8PROC_CFLAGS) fuzz/fuzz_gapbuf.c $(LIB) $(UTF8PROC_LIBS) -o $@

$(B)/replay: bench/replay.c gapbuf.c gapbuf.h | $(B)
	$(CC) $(STD) $(WARN) $(CFLAGS) bench/replay.c gapbuf.c -o $@

$(B)/bench: bench/bench.c $(LIB) gapbuf_mirror.c $(HDR) | $(B)
	$(CC) $(STD) $(WARN) $(CFLAGS) $(UTF8PROC_CFLAGS) bench/bench.c $(LIB) gapbuf_mirror.c $(UTF8PROC_LIBS) -o $@

test: $(B)/test $(B)/test-mirror
	./$(B)/test
	./$(B)/test-mirror

threads: $(B)/test-mirror-tsan
	./$<

sanitize: $(B)/test-san $(B)/test-san-small $(B)/test-mirror-san
	./$(B)/test-san
	./$(B)/test-san-small
	./$(B)/test-mirror-san

VALGRIND := valgrind --quiet --error-exitcode=1 --leak-check=full \
	--errors-for-leak-kinds=all

# Valgrind runs 1 thread at a time. Without --fair-sched, the thread that edits
# rarely lets the others run.
valgrind: $(B)/test $(B)/test-mirror
	$(VALGRIND) ./$(B)/test 40
	$(VALGRIND) --fair-sched=yes ./$(B)/test-mirror

cpp: $(B)/test-cpp
	./$<

# Uses the test file for the Unicode version that utf8proc implements.
unicode: $(B)/test-unicode
	version=$$(./$<) && file=$(B)/GraphemeBreakTest-$$version.txt && \
	{ test -f $$file || curl -fsSL -o $$file \
	https://www.unicode.org/Public/$$version/ucd/auxiliary/GraphemeBreakTest.txt; } && \
	./$< $$file

analyze:
	$(FUZZ_CC) --analyze --analyzer-output text -Xclang -analyzer-werror $(STD) $(UTF8PROC_CFLAGS) $(LIB) gapbuf_mirror.c

check: test sanitize threads cpp analyze

fuzz: $(B)/fuzz
	mkdir -p $(B)/corpus
	./$< -max_total_time=$(FUZZ_TIME) -max_len=2048 $(B)/corpus

bench: $(B)/bench
	./$<

clean:
	rm -rf $(B)
