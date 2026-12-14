CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic -std=c99

.PHONY: all test clean

all: build/tcw-loader-test

build:
	mkdir -p build

build/tcw-loader-test: src/elf.c src/elf.h src/loader.c src/loader.h tests/test_loader.c | build
	$(CC) $(CFLAGS) -o $@ src/elf.c src/loader.c tests/test_loader.c

test: build/tcw-loader-test
	./build/tcw-loader-test

clean:
	rm -rf build
