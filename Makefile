CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic -std=c99

.PHONY: all test clean

ifeq ($(OS),Windows_NT)
WINDOWS_TEST = build/tcw-hostfs-win32-test
endif

all: build/tcw-loader-test build/tcw-memory-test build/tcw-image-test build/tcw-cpu-test build/tcw-syscall-test build/tcw-guest-test $(WINDOWS_TEST)

build:
	mkdir -p build

build/tcw-loader-test: src/elf.c src/elf.h src/loader.c src/loader.h tests/test_loader.c | build
	$(CC) $(CFLAGS) -o $@ src/elf.c src/loader.c tests/test_loader.c

build/tcw-memory-test: src/memory.c src/memory.h tests/test_memory.c | build
	$(CC) $(CFLAGS) -o $@ src/memory.c tests/test_memory.c

build/tcw-image-test: src/elf.c src/elf.h src/loader.c src/loader.h src/memory.c src/memory.h src/image.c src/image.h tests/test_image.c | build
	$(CC) $(CFLAGS) -o $@ src/elf.c src/loader.c src/memory.c src/image.c tests/test_image.c

build/tcw-cpu-test: src/memory.c src/memory.h src/cpu.c src/cpu.h tests/test_cpu.c | build
	$(CC) $(CFLAGS) -o $@ src/memory.c src/cpu.c tests/test_cpu.c

build/tcw-syscall-test: src/memory.c src/memory.h src/cpu.h src/syscall.c src/syscall.h src/hostfs_win32.c src/hostfs_win32.h tests/test_syscall.c | build
	$(CC) $(CFLAGS) -o $@ src/memory.c src/syscall.c src/hostfs_win32.c tests/test_syscall.c

build/tcw-guest-test: src/elf.c src/elf.h src/loader.c src/loader.h src/memory.c src/memory.h src/image.c src/image.h src/cpu.c src/cpu.h src/syscall.c src/syscall.h tests/test_guest.c | build
	$(CC) $(CFLAGS) -o $@ src/elf.c src/loader.c src/memory.c src/image.c src/cpu.c src/syscall.c tests/test_guest.c

build/tcw-hostfs-win32-test: src/hostfs_win32.c src/hostfs_win32.h src/syscall.h tests/test_hostfs_win32.c | build
	$(CC) $(CFLAGS) -o $@ src/hostfs_win32.c tests/test_hostfs_win32.c

test: all
	./build/tcw-loader-test
	./build/tcw-memory-test
	./build/tcw-image-test
	./build/tcw-cpu-test
	./build/tcw-syscall-test
	./build/tcw-guest-test
	$(if $(WINDOWS_TEST),./$(WINDOWS_TEST),)

clean:
	rm -rf build
