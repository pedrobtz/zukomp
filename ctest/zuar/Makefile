# The R-free core (src/core/) built into a plain C test binary, with no R
# headers and no R library. From the package root:
#
#   make -C ctest            # build and run
#   make -C ctest CC=clang CFLAGS='-fsanitize=address,undefined -g'
#
# Later stages add fuzz harnesses and mutation runs over the same core.

CC ?= cc
CFLAGS ?= -O1 -g
WARN = -std=c99 -Wall -Wextra -Wpedantic -Werror
CORE = ../src/core
# Where the binary goes; test-ctest.R points it at a temporary file.
BIN = ./zuar_ctest

all: run

$(BIN): test_core.c $(CORE)/zuar_core.c $(CORE)/zuar_core.h
	$(CC) $(WARN) $(CFLAGS) -I$(CORE) -o $(BIN) test_core.c $(CORE)/zuar_core.c -lm

run: $(BIN)
	$(BIN)

clean:
	rm -f $(BIN)

.PHONY: all run clean
