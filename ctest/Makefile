# The standalone C suite for zukomp's core (#66): no R headers, no R.
#
#   make -C ctest          build and run zkt_ctest
#   make -C ctest strict   from clean, with warnings as errors
#   make -C ctest asan     ASan + UBSan, in its own build directory
#   make -C ctest static   zukomp_static_api() from the archive's objects
#   make -C ctest static-asan   the same under ASan + UBSan
#   make -C ctest/zuar     the archive layer's C tests (ctest/zuar/Makefile)
#
# It links the same sources the package compiles, under the same miniz, zstd
# and lz4 defines as src/Makevars and fuzz/build.sh, so it tests the build
# users run. If it stops building with an Rinternals.h error, R has leaked
# into src/zu_internal.h (CLAUDE.md, Fuzzing).
#
# One object per source, each from a compile command of its own, with header
# dependencies (-MMD -MP). Mutation testing needs exactly this: Mull
# re-parses every file from its recorded command line, and one command that
# compiles several files cannot be re-parsed (r-actions mutation.yml). The
# compiler and flags are stamped, and every object is rebuilt when they
# change: mutation.yaml passes Mull's CC, and objects left from a plain build
# would give it an uninstrumented binary that reports no mutants, silently.
#
# GNU make is fine here, unlike src/Makevars: ctest/ is not in the package.

CC     ?= cc
SRC    := ../src
VEND   := $(SRC)/vendor
# `:=`, not `?=`: a variable from the environment does not override these,
# and r-actions' mutation.yml runs the build command with BUILD set to the
# command itself. The command line still does, which is how `asan` works.
BUILD  := build
BIN    := zkt_ctest
SAN    :=

INC    := -I$(SRC) -I../inst/include -I$(VEND)/miniz -I$(VEND)/zstd -I$(VEND)/lz4 \
          -I$(VEND)/snappy -I. \
          -I../tools/zukomptest/src

# src/Makevars' trim set. MINIZ_NO_ASSERT as well: the package sets it.
MINIZ_DEFS := -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_ARCHIVE_WRITING_APIS \
              -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES \
              -DMINIZ_NO_PNG_APIS -DMINIZ_NO_ASSERT
ZSTD_DEFS  := -DXXH_NAMESPACE=ZSTD_ -DZSTD_DISABLE_ASM=1 -DZSTD_LEGACY_SUPPORT=0 \
              -DZSTDLIB_VISIBLE= -DZSTDERRORLIB_VISIBLE=
LZ4_DEFS   := -DXXH_NAMESPACE=LZ4_ -DLZ4LIB_VISIBILITY= -DLZ4FLIB_VISIBILITY= \
              -DNDEBUG

# -Wno-missing-field-initializers: a vtable written before level_fast and
# level_best existed leaves them out on purpose; zero is "not advertised".
WARN   := -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
          -Wold-style-definition -Wvla -Wno-missing-field-initializers
CFLAGS ?= -O1 -g
OWNFLAGS := -std=c99 $(CFLAGS) $(SAN) $(WARN) $(INC) $(MINIZ_DEFS) $(ZSTD_DEFS)
# Vendored code keeps its own dialect and warning policy (CLAUDE.md, Vendored
# native code): its warnings are upstream's.
VFLAGS   := $(CFLAGS) $(SAN) -w $(INC)

# The pure-C core: src/*.c minus the R glue (init.c, zu_whole.c,
# zukomp_r.c, zukomp_api.c, zukomp_test.c), the same list as fuzz/build.sh.
CORE   := zu_status zu_registry zu_buf zu_stream codec_identity \
          codec_deflate zu_gzip zu_frames codec_zstd codec_lz4 codec_snappy
TESTS  := test_main test_api test_roundtrip test_fixtures test_limits test_gzip \
          test_miniz test_threads

ZSTD_SRC := $(wildcard $(VEND)/zstd/common/*.c $(VEND)/zstd/compress/*.c \
                       $(VEND)/zstd/decompress/*.c)
LZ4_SRC  := $(wildcard $(VEND)/lz4/*.c)

OWNOBJ  := $(patsubst %,$(BUILD)/%.o,$(CORE) $(TESTS))
# zstd's sources are in three directories: the object names keep the
# directory, so two files of one name cannot collide.
ZSTD_OBJ := $(foreach s,$(ZSTD_SRC),$(BUILD)/v_zstd_$(notdir $(patsubst %/,%,$(dir $(s))))_$(notdir $(s:.c=.o)))
VENDOBJ  := $(BUILD)/v_miniz.o $(ZSTD_OBJ) \
            $(patsubst %.c,$(BUILD)/v_lz4_%.o,$(notdir $(LZ4_SRC))) \
            $(BUILD)/v_snappy.o

.PHONY: all run strict asan tsan tsan-negative static static-asan static-lib clean
all: run

# Rewritten, and so every object rebuilt, whenever the compiler or flags
# change. Compared when the Makefile is read, so it sees CC, CFLAGS and SAN
# from the command line.
STAMP    := $(BUILD)/.flags
FLAGSNOW := $(CC) $(OWNFLAGS) $(VFLAGS)
ifneq ($(FLAGSNOW),$(shell cat $(STAMP) 2>/dev/null))
$(shell mkdir -p $(BUILD) && printf '%s\n' '$(FLAGSNOW)' > $(STAMP))
endif
$(STAMP):
	mkdir -p $(BUILD)
	printf '%s\n' '$(FLAGSNOW)' > $@

$(BUILD)/%.o: $(SRC)/%.c $(STAMP)
	$(CC) $(OWNFLAGS) -MMD -MP -c -o $@ $<

$(BUILD)/%.o: %.c $(STAMP)
	$(CC) $(OWNFLAGS) -MMD -MP -c -o $@ $<

$(BUILD)/v_miniz.o: $(VEND)/miniz/miniz.c $(STAMP)
	$(CC) $(VFLAGS) $(MINIZ_DEFS) -MMD -MP -c -o $@ $<

define zstd_rule
$(BUILD)/v_zstd_$(notdir $(patsubst %/,%,$(dir $(1))))_$(notdir $(1:.c=.o)): $(1) $(STAMP)
	$$(CC) $$(VFLAGS) $$(ZSTD_DEFS) -MMD -MP -c -o $$@ $$<
endef
$(foreach s,$(ZSTD_SRC),$(eval $(call zstd_rule,$(s))))

$(BUILD)/v_lz4_%.o: $(VEND)/lz4/%.c $(STAMP)
	$(CC) $(VFLAGS) $(LZ4_DEFS) -MMD -MP -c -o $@ $<

$(BUILD)/v_snappy.o: $(VEND)/snappy/snappy.c $(STAMP)
	$(CC) $(VFLAGS) -MMD -MP -c -o $@ $<

-include $(wildcard $(BUILD)/*.d)

# -pthread for test_threads.c (#133), whose body is the table fixture's
# tools/zukomptest/src/zkt_threads.h.
$(BIN): $(OWNOBJ) $(VENDOBJ)
	$(CC) $(CFLAGS) $(SAN) -pthread -o $@ $(OWNOBJ) $(VENDOBJ)

run: $(BIN)
	./$(BIN)

strict: clean
	$(MAKE) WARN='$(WARN) -Werror' run

# -fno-sanitize-recover: a UBSan report fails the run instead of scrolling
# past. detect_leaks=0 on macOS, where LeakSanitizer is unsupported.
asan:
	$(MAKE) BUILD=build-asan BIN=zkt_ctest_asan \
	  SAN='-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined' \
	  zkt_ctest_asan
	ASAN_OPTIONS=detect_leaks=$(if $(filter Darwin,$(shell uname -s)),0,1):abort_on_error=1 \
	  UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ./zkt_ctest_asan

# ThreadSanitizer over the whole suite, with the thread contract's test
# (test_threads.c) at 8 threads and 4 rounds: a data race in any function
# zukomp_api_v1 reaches, between distinct states, fails the run (#133).
tsan:
	$(MAKE) BUILD=build-tsan BIN=zkt_ctest_tsan \
	  SAN='-fsanitize=thread -fno-omit-frame-pointer' zkt_ctest_tsan
	TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1 \
	  ZKT_THREADS=8 ZKT_THREAD_ROUNDS=4 ./zkt_ctest_tsan

# The negative control for `tsan`: the same build with ZKT_SHARE_STATES,
# under which every thread uses one shared set of states -- the contract
# broken on purpose. It passes only when ThreadSanitizer reports the race,
# so a green `tsan` cannot mean a detector that sees nothing.
tsan-negative:
	$(MAKE) BUILD=build-tsan-neg BIN=zkt_ctest_tsan_neg \
	  SAN='-fsanitize=thread -fno-omit-frame-pointer -DZKT_SHARE_STATES' \
	  zkt_ctest_tsan_neg
	@if TSAN_OPTIONS=halt_on_error=1 ZKT_THREADS=4 ZKT_THREAD_ROUNDS=2 \
	    ./zkt_ctest_tsan_neg > tsan-negative.log 2>&1; then \
	  echo "tsan-negative: shared states ran clean; the detector saw nothing"; \
	  exit 1; \
	fi
	@grep -q 'ThreadSanitizer: data race' tsan-negative.log || \
	  { cat tsan-negative.log; \
	    echo "tsan-negative: failed, but not with a reported data race"; \
	    exit 1; }
	@echo "tsan-negative: ThreadSanitizer reported the shared-state race, as it must"

# zukomp_static_api() from the archive's own compilation (#173): every
# wrapper in src/archive/ (each includes zu_archive.h, then the real source)
# and the archive's miniz, compiled as src/Makevars compiles libzukomp.a,
# linked with ctest/test_static.c and nothing else. `static-asan` is the
# same under ASan and UBSan.
ARCH_SRC  := $(wildcard $(SRC)/archive/*.c)
ARCH_DEFS := $(filter-out -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_ARCHIVE_WRITING_APIS \
               -DMINIZ_NO_STDIO -DMINIZ_NO_TIME,$(MINIZ_DEFS)) -DMINIZ_NO_CLOCK \
             $(ZSTD_DEFS) -DLZ4LIB_VISIBILITY= -DLZ4FLIB_VISIBILITY=
SBUILD    := build-static
SBIN      := zkt_static
SOBJ      := $(patsubst $(SRC)/archive/%.c,$(SBUILD)/a_%.o,$(ARCH_SRC)) \
             $(SBUILD)/a_miniz_zip.o $(SBUILD)/test_static.o

$(SBUILD)/a_%.o: $(SRC)/archive/%.c
	@mkdir -p $(SBUILD)
	$(CC) $(VFLAGS) $(ARCH_DEFS) -fvisibility=hidden -c -o $@ $<

$(SBUILD)/a_miniz_zip.o: $(VEND)/miniz/miniz.c
	@mkdir -p $(SBUILD)
	$(CC) $(VFLAGS) $(ARCH_DEFS) -fvisibility=hidden -c -o $@ $<

$(SBUILD)/test_static.o: test_static.c
	@mkdir -p $(SBUILD)
	$(CC) -std=c99 $(CFLAGS) $(SAN) $(WARN) -I../inst/include -c -o $@ $<

$(SBIN): $(SOBJ)
	$(CC) $(CFLAGS) $(SAN) -pthread -o $@ $(SOBJ)

static:
	$(MAKE) $(SBIN)
	./$(SBIN)

# The same objects less test_static.o, as an archive: zukomp's half of
# libzukomp.a, which ctest/zuar/ links the archive layer's C tests against
# (#208), passing an SBUILD of its own.
SLIB := $(SBUILD)/libzkt_static.a
$(SLIB): $(filter-out $(SBUILD)/test_static.o,$(SOBJ))
	rm -f $@
	$(AR) rcs $@ $^

static-lib: $(SLIB)

static-asan:
	$(MAKE) SBUILD=build-static-asan SBIN=zkt_static_asan \
	  SAN='-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined' \
	  zkt_static_asan
	ASAN_OPTIONS=detect_leaks=$(if $(filter Darwin,$(shell uname -s)),0,1):abort_on_error=1 \
	  UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ./zkt_static_asan

clean:
	rm -rf build build-asan build-tsan build-tsan-neg zkt_ctest zkt_ctest_asan \
	  zkt_ctest_tsan zkt_ctest_tsan_neg tsan-negative.log *.dSYM \
	  build-static build-static-asan zkt_static zkt_static_asan
