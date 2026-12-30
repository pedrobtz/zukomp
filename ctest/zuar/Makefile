# The archive layer's C tests (from zuarchive, pedrobtz/zukomp#208): its
# R-free core (src/zuar/) built into plain C test binaries, with no R
# headers and no R library. From the package root:
#
#   make -C ctest/zuar            # build and run
#   make -C ctest/zuar CC=clang CFLAGS='-fsanitize=address,undefined -g'
#   make -C ctest/zuar mutation   # the one binary mutation.yaml runs (below)
#
# fuzz/zuar/zip.c, cfb.c and tar.c build the same core under libFuzzer.
#
# The core calls miniz and zukomp's codecs, which a consumer gets from
# libzukomp.a. Here they come from the same sources, compiled as src/Makevars
# compiles the archive: ../Makefile's static-lib target builds the archive's
# objects (src/archive/ and miniz with the ZIP layer) into $(ZK_LIB), with
# this build's compiler and flags, so a sanitizer build covers them too. No
# installed zukomp is needed, or read.

CC ?= cc
CFLAGS ?= -O1 -g
WARN = -std=c99 -Wall -Wextra -Wpedantic -Werror
SRC = ../../src
CORE = $(SRC)/zuar
INCLUDE = ../../inst/include
# miniz.h as zukomp installs it (src/install.libs.R copies this one), and
# zukomp.h and zuarchive.h from inst/include.
ZK_INC = -I$(INCLUDE) -I$(SRC)/vendor/miniz
MINIZ_DEFS = -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
ZK_BUILD = $(CURDIR)/build-zk
# Or ZK_LIB=<pkg>/src/libzukomp.a, the archive an in-tree build left, as
# test-archive-ctest.R passes: the same objects, without compiling them again.
ZK_LIB = $(ZK_BUILD)/libzkt_static.a
SRCS = test_core.c $(CORE)/zuar_api.c $(CORE)/zuar_cfb.c $(CORE)/zuar_codec.c $(CORE)/zuar_core.c \
  $(CORE)/zuar_path.c $(CORE)/zuar_tar.c $(CORE)/zuar_tarw.c \
  $(CORE)/zuar_zip.c $(CORE)/zuar_zipw.c
# Where the binaries go; test-archive-ctest.R points them at temporary files.
BIN = ./zuar_ctest
API_BIN = ./zuar_capi_test
# The C interface's tests (roadmap Stage 7) include the public header alone,
# as a consumer does, and link the core as libzukomp.a holds it.
API_SRCS = test_capi.c $(CORE)/zuar_api.c $(CORE)/zuar_cfb.c \
  $(CORE)/zuar_codec.c $(CORE)/zuar_core.c $(CORE)/zuar_tar.c \
  $(CORE)/zuar_zip.c

all: run

# zukomp's half of libzukomp.a, unless ZK_LIB names one. Rebuilt by
# ../Makefile only when a source changed, so `make clean` here first when
# changing CC or CFLAGS (a sanitizer build), or the old objects are linked.
ifeq ($(ZK_LIB),$(ZK_BUILD)/libzkt_static.a)
$(ZK_LIB): FORCE
	$(MAKE) -C .. SBUILD='$(ZK_BUILD)' CC='$(CC)' CFLAGS='$(CFLAGS)' static-lib
endif

$(BIN): $(SRCS) $(ZK_LIB) $(INCLUDE)/zuarchive.h $(CORE)/zuar_cfb.h $(CORE)/zuar_codec.h $(CORE)/zuar_core.h $(CORE)/zuar_fs.h $(CORE)/zuar_path.h \
  $(CORE)/zuar_tar.h $(CORE)/zuar_tarw.h $(CORE)/zuar_zip.h $(CORE)/zuar_zipw.h
	$(CC) $(WARN) $(CFLAGS) $(MINIZ_DEFS) -I$(CORE) $(ZK_INC) -o $(BIN) $(SRCS) '$(ZK_LIB)' -lm

$(API_BIN): $(API_SRCS) $(ZK_LIB) $(INCLUDE)/zuarchive.h $(CORE)/zuar_core.h $(CORE)/zuar_fs.h
	$(CC) $(WARN) $(CFLAGS) $(MINIZ_DEFS) $(ZK_INC) -o $(API_BIN) $(API_SRCS) '$(ZK_LIB)' -lm

# Run from here: test_capi.c reads ../../tests/testthat/fixtures-archive.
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
# private directory, not in ctest/zuar/. Warnings are not errors here: this
# build is Mull's clang at -O0, not a warnings gate (the plain build is).
# zukomp's half is built by Mull's compiler too, but mutation.yaml's
# include filter mutates src/zuar/ alone.
MUT_DIR = mutation-build
MUT_BIN = $(MUT_DIR)/zuar_mutation
MUT_CORE = zuar_api zuar_cfb zuar_codec zuar_core zuar_path zuar_tar \
  zuar_tarw zuar_zip zuar_zipw
MUT_OBJS = $(MUT_CORE:%=$(MUT_DIR)/%.o) $(MUT_DIR)/test_core.o \
  $(MUT_DIR)/test_capi.o $(MUT_DIR)/mutation_main.o
MUT_CFLAGS = $(filter-out -Werror,$(WARN)) $(CFLAGS) $(MINIZ_DEFS) $(ZK_INC)

mutation:
	rm -rf $(MUT_DIR)
	mkdir -p $(MUT_DIR)
	$(MAKE) $(MUT_BIN)

$(MUT_BIN): $(MUT_OBJS) $(ZK_LIB)
	$(CC) $(CFLAGS) -o $@ $(MUT_OBJS) '$(ZK_LIB)' -lm

$(MUT_DIR)/%.o: $(CORE)/%.c
	$(CC) $(MUT_CFLAGS) -I$(CORE) -c $< -o $@

$(MUT_DIR)/test_core.o: test_core.c
	$(CC) $(MUT_CFLAGS) -I$(CORE) -Dmain=zuar_test_core_main -c test_core.c -o $@

$(MUT_DIR)/test_capi.o: test_capi.c
	$(CC) $(MUT_CFLAGS) -I$(INCLUDE) -Dmain=zuar_test_capi_main \
	  -DZUAR_FIXTURES='"$(CURDIR)/../../tests/testthat/fixtures-archive/"' \
	  -c test_capi.c -o $@

$(MUT_DIR)/mutation_main.o: mutation_main.c
	$(CC) $(MUT_CFLAGS) -c mutation_main.c -o $@

clean:
	rm -f $(BIN) $(API_BIN)
	rm -rf $(MUT_DIR) $(ZK_BUILD) *.dSYM

FORCE:

.PHONY: all run mutation clean FORCE
