#!/bin/sh
# Symbol checks on zuarchive's compiled code (roadmap Stage 1, design
# section 4). Run by tests/testthat/test-abi.R; by hand:
#
#   tools/check-symbols.sh [--no-exports] <zuarchive.so> [<object.o>...]
#
# 1. The shared object exports R_init_zuarchive and nothing else. Every
#    .Call entry point is reached through R_registerRoutines, so nothing
#    else need be visible, and an exported mz_ symbol from the miniz linked
#    out of libzukomp.a could bind to another package's miniz. --no-exports
#    skips this for an instrumented build, whose sanitizer or coverage
#    runtime exports symbols of its own.
# 2. No file given links a symbol CRAN's compiled-code check rejects:
#    anything that ends the process, writes to its standard streams, or
#    draws from the C library's random number generator. Pass zuarchive's
#    own objects (src/*.o, src/core/*.o) as well as the shared object when
#    they exist: the shared object also carries miniz, whose stdio use
#    (fopen, fwrite) is allowed, so the objects show what zuarchive's own
#    code asks for.
#
# Linux and macOS. Windows is not checked: R exports from a .def file there,
# and MinGW's start-up code in every DLL imports abort and fwrite.
set -eu

check_exports=yes
if [ "${1:-}" = "--no-exports" ]; then
  check_exports=no
  shift
fi
[ $# -ge 1 ] || { echo "usage: $0 [--no-exports] <shared object> [<object>...]" >&2; exit 2; }
so=$1
[ -f "$so" ] || { echo "FAIL: no shared object at $so" >&2; exit 2; }

status=0

if [ "$check_exports" = yes ]; then
  case "$(uname -s)" in
    Darwin)
      # Mach-O: external and defined; every C name has a leading underscore.
      exports=$(nm -gU "$so" | awk '{print $NF}' | sed -e 's/^_//')
      ;;
    *)
      # ELF: the dynamic symbol table, which is what the loader binds
      # against. _init and _fini come from the C runtime's crti.o.
      exports=$(nm -D --defined-only "$so" | awk '{print $NF}' |
        grep -v -x -e _init -e _fini || true)
      ;;
  esac
  if [ "$exports" != "R_init_zuarchive" ]; then
    echo "FAIL: $so exports more than R_init_zuarchive:" >&2
    echo "$exports" >&2
    status=1
  else
    echo "ok: $so exports R_init_zuarchive only"
  fi
fi

for f in "$@"; do
  # glibc versions (@GLIBC_2.2.5) and Mach-O's leading underscore stripped.
  bad=$(nm -u "$f" | awk '{print $NF}' | sed -e 's/@.*//' -e 's/^_//' |
    grep -x -E '(abort|assert|__assert_fail|__assert_rtn|exit|_exit|_Exit|quick_exit|printf|vprintf|fprintf|vfprintf|puts|putchar|sprintf|vsprintf|stdout|stderr|__stdoutp|__stderrp|rand|srand|random|srandom|rand_r|drand48|lrand48)' ||
    true)
  if [ -n "$bad" ]; then
    echo "FAIL: $f links forbidden symbols:" >&2
    echo "$bad" >&2
    status=1
  else
    echo "ok: $f links no forbidden symbol"
  fi
done

exit "$status"
