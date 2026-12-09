CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -g -I. -Isrc
SRCS = $(wildcard *.c) $(wildcard src/*.c)
HDRS = $(wildcard *.h) $(wildcard src/*.h)
TARGET = search

all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRCS) -lm

split_cranfield: tools/split_cranfield.c loader.c common.h
	$(CC) $(CFLAGS) -o split_cranfield tools/split_cranfield.c loader.c

# same program built with AddressSanitizer + UBSan, to catch memory bugs
# the old test harness (tokenizer tests + index sample/Cranfield), builds ./search_test
TEST_SRCS = $(filter-out main.c,$(SRCS)) tests/test_main.c
test: $(TEST_SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $(TARGET)_test $(TEST_SRCS) -lm

BENCH_SRCS = $(filter-out main.c,$(SRCS)) tools/bench.c

bench: $(BENCH_SRCS) common.h
	$(CC) $(CFLAGS) -o bench $(BENCH_SRCS) -lm

# Zoyal's hash index vs sorted index benchmark (synthetic corpus), builds ./bench_index
BENCH_INDEX_SRCS = $(filter-out main.c,$(SRCS)) tools/bench_index.c

bench_index: $(BENCH_INDEX_SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o bench_index $(BENCH_INDEX_SRCS) -lm

# tests for MAP, NDCG and the sorted index, builds ./test_adv
TEST_ADV_SRCS = $(filter-out main.c,$(SRCS)) tests/test_adv.c

test_adv: $(TEST_ADV_SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o test_adv $(TEST_ADV_SRCS) -lm

# builds ./search_asan, so ./search is always the normal build
sanitize: CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
sanitize: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $(TARGET)_asan $(SRCS) -lm

clean:
ifeq ($(OS),Windows_NT)
	del /Q $(TARGET).exe $(TARGET)_asan.exe $(TARGET)_test.exe split_cranfield.exe bench.exe bench_index.exe test_adv.exe 2>nul
else
	rm -f $(TARGET) $(TARGET)_asan $(TARGET)_test split_cranfield bench bench_index test_adv
endif

.PHONY: all clean sanitize test bench bench_index test_adv 
