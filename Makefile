CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -Wpedantic -std=c11 -O2 -g -Iinclude

.PHONY: all test clean

all: bin/scheduler

bin/scheduler: src/scheduler.c | bin
	$(CC) $(CFLAGS) -o $@ $^

bin/test_scheduler: test/test_scheduler.c src/scheduler.c | bin
	$(CC) -DTESTING $(CFLAGS) -o $@ $^

test: bin/test_scheduler
	./bin/test_scheduler

bin:
	mkdir -p bin

clean:
	rm -rf bin
