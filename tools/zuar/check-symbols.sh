#!/bin/sh
# Symbol checks on the archive layer's compiled code (from zuarchive,
# pedrobtz/zukomp#208; zuarchive's roadmap Stage 1, design section 4). Run by
# tests/testthat/test-archive-abi.R; by hand:
#
#   tools/zuar/check-symbols.sh [--instrumented] [--package <name>] <zukomp.so> [<object.o>...]
#
# 1. The shared object exports R_init_zukomp and nothing else. Every
#    .Call entry point is reached through R_registerRoutines, so nothing
#    else need be visible, and an exported mz_ symbol from the miniz linked
#    in could bind to another package's miniz.
# 2. No file given links a symbol CRAN's compiled-code check rejects:
#    anything that ends the process, writes to its standard streams, or
#    draws from the C library's random number generator. Pass the archive
#    layer's own objects (src/zuarchive.o, src/zuar/*.o) as well as the
#    shared object when they exist: the shared object also carries miniz,
#    whose stdio use (fopen, fwrite) is allowed, so the objects show what
#    the layer's own code asks for.
#
# --instrumented, for a sanitizer or coverage build: its runtime, linked
# into the shared object, exports symbols and calls stdio of its own, so
# only the objects are checked, for check 2.
#
# --package <name>, for a consumer's shared object (tools/zuarchivelink,
# run by tools/zuar/check-linking.sh): check 1 with R_init_<name> in place of
# R_init_zukomp. The consumer has libzukomp.a linked in, so this is where an
# exported zuar_, zuarchive_, mz_ or zukomp symbol would show.
#
#   tools/zuar/check-symbols.sh --archive <libzukomp.a> [<member ERE>]
#
# 3. The static archive of the C interface (roadmap Stage 7): every global
#    symbol its members define carries the layer's prefix, zuar_ or
#    zuarchive_, so none can meet another library's in a consumer's link
#    (hidden visibility keeps them out of the consumer's exports, not out of
#    its link); none of its members needs R; and none links a forbidden
#    symbol. With <member ERE>, only the members whose names match it are
#    read: libzukomp.a also holds miniz and zukomp's codecs, whose names
#    tests/testthat/test-linking.R audits, so the archive layer's members
#    are ^zuar_[a-z]+[.]o$.
#    Toolchains spell other symbols' names inside their own, and those are
#    read through to the name they carry: mingw-w64's .refptr.<name> and
#    ASan's __odr_asan_gen_<name>; ASan's own __start_asan_globals,
#    __stop_asan_globals and ___asan_globals_registered are allowed as they
#    are (zukomp's helper-abi.R, archive_unprefixed()).
#
# Linux and macOS. Windows is not checked: R exports from a .def file there,
# and MinGW's start-up code in every DLL imports abort and fwrite.
set -eu

forbidden='(abort|assert|__assert_fail|__assert_rtn|exit|_exit|_Exit|quick_exit|printf|vprintf|fprintf|vfprintf|puts|putchar|sprintf|vsprintf|stdout|stderr|__stdoutp|__stderrp|rand|srand|random|srandom|rand_r|drand48|lrand48)'

# The defined global names of an archive or object, bare: no Mach-O or
# Windows leading underscore. nm -g lists hidden globals too, which is the
# point: hidden keeps a name out of a consumer's exports, not its link.
defined_names() {
  nm -g "$@" 2>/dev/null | awk 'NF >= 3 && $(NF-1) !~ /^[Uuvw]$/ {print $NF}' |
    sed -e 's/^_//' | sort -u
}

# Of those names, the ones without the package prefix, read through the
# toolchain's spellings of another name.
unprefixed() {
  cr=$(printf '\r')
  while IFS= read -r name; do
    # A list written on Windows ends its lines in CRLF; the exact names
    # below would otherwise never match.
    name=${name%"$cr"}
    case "$name" in
      _start_asan_globals | _stop_asan_globals | __asan_globals_registered) continue ;;
    esac
    carried=$(printf '%s\n' "$name" | sed -e 's/^\.refptr\.//' -e 's/^_*odr_asan_gen_//')
    case "$carried" in
      zuar_* | zuarchive_*) ;;
      *) printf '%s\n' "$name" ;;
    esac
  done
}

# The filter alone, on names given one per line: test-abi.R checks that it
# reads through the toolchain spellings without passing an unprefixed name.
if [ "${1:-}" = "--unprefixed" ]; then
  unprefixed
  exit 0
fi

if [ "${1:-}" = "--archive" ]; then
  [ $# -eq 2 ] || [ $# -eq 3 ] || { echo "usage: $0 --archive <archive.a> [<member ERE>]" >&2; exit 2; }
  a=$2
  [ -f "$a" ] || { echo "FAIL: no archive at $a" >&2; exit 2; }
  status=0
  # The files nm reads: the archive whole, or the members the ERE names,
  # extracted, so that the other members' names do not count.
  files=$a
  if [ $# -eq 3 ]; then
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    abs=$(cd "$(dirname "$a")" && pwd)/$(basename "$a")
    picked=$(ar t "$abs" | grep -E "$3" || true)
    [ -n "$picked" ] || { echo "FAIL: $a has no member matching $3" >&2; exit 1; }
    # shellcheck disable=SC2086 # one member name per word
    (cd "$tmp" && ar x "$abs" $picked)
    files=$(for m in $picked; do printf '%s/%s\n' "$tmp" "$m"; done)
    echo "reading $(printf '%s\n' "$picked" | wc -l | tr -d ' ') members of $a matching $3"
  fi
  # shellcheck disable=SC2086 # one path per word, none with a space
  names=$(defined_names $files)
  # A positive control: an archive nm cannot read must not pass as clean.
  if ! printf '%s\n' "$names" | grep -q -x 'zuar_archive_open_mem'; then
    echo "FAIL: $a defines no zuar_archive_open_mem (empty or unreadable)" >&2
    exit 1
  fi
  stray=$(printf '%s\n' "$names" | unprefixed)
  if [ -n "$stray" ]; then
    echo "FAIL: $a defines globals without the zuar_ or zuarchive_ prefix:" >&2
    echo "$stray" >&2
    status=1
  else
    echo "ok: every global $a defines carries the zuar_ or zuarchive_ prefix"
  fi
  # shellcheck disable=SC2086
  needed=$(nm -u $files 2>/dev/null | awk 'NF >= 1 && $NF !~ /:$/ {print $NF}' | sed -e 's/@.*//' -e 's/^_//' | sort -u)
  r=$(printf '%s\n' "$needed" | grep -E '^(Rf_|R_|Rprintf|REprintf|SET_|LOGICAL|INTEGER|REAL|RAW|CHAR|STRING_ELT|VECTOR_ELT|XLENGTH|LENGTH|PROTECT|UNPROTECT)' || true)
  if [ -n "$r" ]; then
    echo "FAIL: $a needs R:" >&2
    echo "$r" >&2
    status=1
  else
    echo "ok: $a needs nothing from R"
  fi
  bad=$(printf '%s\n' "$needed" | grep -x -E "$forbidden" || true)
  if [ -n "$bad" ]; then
    echo "FAIL: $a links forbidden symbols:" >&2
    echo "$bad" >&2
    status=1
  else
    echo "ok: $a links no forbidden symbol"
  fi
  exit "$status"
fi

instrumented=no
package=zukomp
while [ $# -gt 0 ]; do
  case "$1" in
    --instrumented) instrumented=yes; shift ;;
    --package) package=${2:?--package needs a name}; shift 2 ;;
    *) break ;;
  esac
done
[ $# -ge 1 ] || { echo "usage: $0 [--instrumented] [--package <name>] <shared object> [<object>...]" >&2; exit 2; }
so=$1
[ -f "$so" ] || { echo "FAIL: no shared object at $so" >&2; exit 2; }

status=0

if [ "$instrumented" = no ]; then
  case "$(uname -s)" in
    Darwin)
      # Mach-O: external and defined; every C name has a leading underscore.
      exports=$(nm -gU "$so" | awk '{print $NF}' | sed -e 's/^_//')
      ;;
    *)
      # ELF: the dynamic symbol table, which is what the loader binds
      # against. _init and _fini come from the C runtime's crti.o, and
      # some linkers define _edata, _end and __bss_start in every object.
      exports=$(nm -D --defined-only "$so" | awk '{print $NF}' |
        grep -v -x -e _init -e _fini -e _edata -e _end -e __bss_start || true)
      ;;
  esac
  if [ "$exports" != "R_init_$package" ]; then
    echo "FAIL: $so exports more than R_init_$package:" >&2
    echo "$exports" >&2
    status=1
  else
    echo "ok: $so exports R_init_$package only"
  fi
fi

if [ "$instrumented" = yes ]; then
  shift
  echo "skipped: the export check and $so's own symbols (instrumented build)"
fi
for f in "$@"; do
  # glibc versions (@GLIBC_2.2.5) and Mach-O's leading underscore stripped.
  bad=$(nm -u "$f" | awk '{print $NF}' | sed -e 's/@.*//' -e 's/^_//' |
    grep -x -E "$forbidden" ||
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
