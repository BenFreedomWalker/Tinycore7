CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic -std=c99
CPPFLAGS ?=

.PHONY: all test clean

all: build/tcw-elf-test

build:
	mkdir -p build

build/tcw-elf-test: src/elf.c src/elf.h tests/test_elf.c | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ src/elf.c tests/test_elf.c

test: build/tcw-elf-test
	./build/tcw-elf-test /bin/true

clean:
	rm -rf build
