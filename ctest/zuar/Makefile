# The R-free core (src/core/) built into a plain C test binary, with no R
# headers and no R library. From the package root:
#
#   make -C ctest            # build and run
#   make -C ctest CC=clang CFLAGS='-fsanitize=address,undefined -g'
#   make -C ctest mutation   # the one binary mutation.yaml runs (below)
#
# tools/fuzz/zip.c, cfb.c and tar.c build the same core under
# libFuzzer.

CC ?= cc
CFLAGS ?= -O1 -g
WARN = -std=c99 -Wall -Wextra -Wpedantic -Werror
CORE = ../src/core
# zukomp's installed tree: include/miniz.h, include/zukomp.h and
# lib/libzukomp.a, the miniz the ZIP reader links (design D1) and the codecs
# (D6). test-ctest.R passes it; by hand it is
# found through Rscript.
ZUKOMP = $(shell Rscript --vanilla -e 'cat(system.file(package = "zukomp"))')
MINIZ_DEFS = -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
SRCS = test_core.c $(CORE)/zuar_api.c $(CORE)/zuar_cfb.c $(CORE)/zuar_codec.c $(CORE)/zuar_core.c \
  $(CORE)/zuar_path.c $(CORE)/zuar_tar.c $(CORE)/zuar_tarw.c \
  $(CORE)/zuar_zip.c $(CORE)/zuar_zipw.c
# Where the binaries go; test-ctest.R points them at temporary files.
BIN = ./zuar_ctest
API_BIN = ./zuar_capi_test
# The C interface's tests (roadmap Stage 7) include the public header alone,
# as a consumer does, and link the core as libzuarchive.a would hold it.
API_SRCS = test_capi.c $(CORE)/zuar_api.c $(CORE)/zuar_cfb.c \
  $(CORE)/zuar_codec.c $(CORE)/zuar_core.c $(CORE)/zuar_tar.c \
  $(CORE)/zuar_zip.c
INCLUDE = ../inst/include

all: run

$(BIN): $(SRCS) $(INCLUDE)/zuarchive.h $(CORE)/zuar_cfb.h $(CORE)/zuar_codec.h $(CORE)/zuar_core.h $(CORE)/zuar_fs.h $(CORE)/zuar_path.h \
  $(CORE)/zuar_tar.h $(CORE)/zuar_tarw.h $(CORE)/zuar_zip.h $(CORE)/zuar_zipw.h
	$(CC) $(WARN) $(CFLAGS) $(MINIZ_DEFS) -I$(CORE) -I'$(ZUKOMP)/include' -o $(BIN) $(SRCS) '$(ZUKOMP)/lib/libzukomp.a' -lm

$(API_BIN): $(API_SRCS) $(INCLUDE)/zuarchive.h $(CORE)/zuar_core.h $(CORE)/zuar_fs.h
	$(CC) $(WARN) $(CFLAGS) $(MINIZ_DEFS) -I$(INCLUDE) -I'$(ZUKOMP)/include' -o $(API_BIN) $(API_SRCS) '$(ZUKOMP)/lib/libzukomp.a' -lm

# Run from here: test_capi.c reads ../tests/testthat/fixtures.
run: $(BIN) $(API_BIN)
	$(BIN)
	$(API_BIN)

# The mutation build (roadmap Stage 9, .github/workflows/mutation.yaml):
# both suites in one binary, zuar_mutation, through mutation_main.c, so
# Mull judges each mutant against all the C tests at once. Mull re-parses
# every file from its recorded command line, and a command that compiles
# several files cannot be re-parsed (r-actions mutation.yml), so here each
# source is compiled by a command of its own into $(MUT_DIR) and linked
# separately. The directory is emptied first: objects from a plain build
# would give Mull an uninstrumented binary that reports no mutants. The
# fixtures' absolute path goes to test_capi.c, because the binary runs in a
# private directory, not in ctest/. Warnings are not errors here: this
# build is Mull's clang at -O0, not a warnings gate (the plain build is).
MUT_DIR = mutation-build
MUT_BIN = $(MUT_DIR)/zuar_mutation
MUT_CORE = zuar_api zuar_cfb zuar_codec zuar_core zuar_path zuar_tar \
  zuar_tarw zuar_zip zuar_zipw
MUT_OBJS = $(MUT_CORE:%=$(MUT_DIR)/%.o) $(MUT_DIR)/test_core.o \
  $(MUT_DIR)/test_capi.o $(MUT_DIR)/mutation_main.o
MUT_CFLAGS = $(filter-out -Werror,$(WARN)) $(CFLAGS) $(MINIZ_DEFS) -I'$(ZUKOMP)/include'

mutation:
	rm -rf $(MUT_DIR)
	mkdir -p $(MUT_DIR)
	$(MAKE) $(MUT_BIN)

$(MUT_BIN): $(MUT_OBJS)
	$(CC) $(CFLAGS) -o $@ $(MUT_OBJS) '$(ZUKOMP)/lib/libzukomp.a' -lm

$(MUT_DIR)/%.o: $(CORE)/%.c
	$(CC) $(MUT_CFLAGS) -I$(CORE) -c $< -o $@

$(MUT_DIR)/test_core.o: test_core.c
	$(CC) $(MUT_CFLAGS) -I$(CORE) -Dmain=zuar_test_core_main -c test_core.c -o $@

$(MUT_DIR)/test_capi.o: test_capi.c
	$(CC) $(MUT_CFLAGS) -I$(INCLUDE) -Dmain=zuar_test_capi_main \
	  -DZUAR_FIXTURES='"$(CURDIR)/../tests/testthat/fixtures/"' \
	  -c test_capi.c -o $@

$(MUT_DIR)/mutation_main.o: mutation_main.c
	$(CC) $(MUT_CFLAGS) -c mutation_main.c -o $@

clean:
	rm -f $(BIN) $(API_BIN)
	rm -rf $(MUT_DIR)

.PHONY: all run mutation clean
