#!/usr/bin/env bash
# zuarchive's own per-OS checks, one job per OS: r-actions' platforms.yml
# (.github/workflows/platforms.yaml) runs
#
#   bash tools/ci/platform.sh <macos | windows | ubuntu>
#
# from the repository root, with R (and Rtools on Windows) and zuarchive's
# dependencies installed, zukomp among them, and R_ACTIONS_PROFILE set to
# `quick` or `full`.
#
# Today that is the C interface's linking test (roadmap Stage 7): the
# fixture package tools/zuarchivelink links libzuarchive.a and libzukomp.a
# and must read archive_read()'s bytes. Each OS links its own way (Apple's
# ld, GNU ld, mingw-w64 with lib/x64), so it runs on every leg, at both
# profiles: it takes a minute or two.
#
# On Ubuntu it also builds both C suites (ctest/: the core's and the C
# interface's, with its out-of-order lifecycle, re-entry and fork tests)
# under AddressSanitizer and UndefinedBehaviorSanitizer and fails on any
# report (#57). R CMD check skips test-ctest.R, so this is the only place
# CI runs them sanitised; it takes about a minute, at both profiles.
set -eu
os=${1:?usage: platform.sh macos|windows|ubuntu}
profile=${R_ACTIONS_PROFILE:-full}
echo "platform.sh: $os, profile $profile"

step() { printf '\n==> %s\n' "$*"; }

case "$os" in
macos | windows | ubuntu)
    step "libzuarchive.a, linked by a consumer package (tools/check-linking.sh)"
    sh tools/check-linking.sh
    if [ "$os" = ubuntu ]; then
        step "the C suites under ASan and UBSan (make -C ctest)"
        san='-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer'
        ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 \
            UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            make -C ctest run CC=clang CFLAGS="$san" \
            BIN=./zuar_ctest_san API_BIN=./zuar_capi_test_san
    fi
    ;;
*)
    echo "platform.sh: unknown os '$os'" >&2
    exit 2
    ;;
esac
echo
echo "platform.sh: $os done"
