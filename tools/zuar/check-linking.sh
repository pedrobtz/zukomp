#!/bin/sh
# The C interface's linking test (roadmap Stage 7, design section 7), in the
# shape of zukomp's tools/check-linking.sh: tools/zuarchivelink links the
# installed libzuarchive.a and libzukomp.a through its own ./configure, as
# zuxlsx will, and never loads zuarchive's namespace.
#
#   1. zuarchive installs lib${R_ARCH}/libzuarchive.a and its headers;
#   2. the fixture declares no Imports and no import directive;
#   3. it installs, from scratch, against both archives;
#   4. on a platform whose nm reads the shared object: zuarchive's code is
#      linked in, not left for the loader, and nothing but
#      R_init_zuarchivelink is exported (no zuar_, zuarchive_, mz_ or
#      zukomp symbol), and tools/check-symbols.sh audits libzuarchive.a;
#   5. it reads every member of the ZIP and Compound File fixtures (and a
#      tar, a compressed tar) to the bytes archive_read() gives
#      (tools/check-linking.R record);
#   6. with zuarchive moved off the library path it reads them again
#      (tools/check-linking.R replay).
#
# Run from the package root, with zukomp installed: by tools/ci/platform.sh
# on every OS leg, by hand on any.
set -eu

# Relative paths, not mktemp: on Windows the compiler is a native mingw
# binary that does not understand a Git Bash /tmp path.
LIB=./.check-linking/lib
rm -rf ./.check-linking
mkdir -p "$LIB"
trap 'rm -rf ./.check-linking' EXIT
# Absolute from here on, so the fixture's configure, which R CMD INSTALL
# runs in the fixture's own directory, finds this library: Git Bash's
# `pwd -W` gives the Windows form R understands, elsewhere plain `pwd`.
LIB=$(cd "$LIB" && { pwd -W 2>/dev/null || pwd; })
# R_LIBS prepends: zukomp, testthat and the rest still come from the
# default libraries, and this zuarchive shadows any installed one.
export R_LIBS="$LIB"

echo "==> installing zuarchive"
# --clean too: it cleans before install.libs.R runs, and must leave it the
# archive (pedrobtz/zukomp#184).
R CMD INSTALL --preclean --clean --no-multiarch --library="$LIB" . >/dev/null

echo "==> the static archive and the headers are installed"
ZUARCHIVE_LIB=$(Rscript --vanilla -e 'arch <- .Platform$r_arch; d <- if (nzchar(arch)) system.file("lib", arch, package = "zuarchive") else ""; if (!nzchar(d)) d <- system.file("lib", package = "zuarchive"); cat(d)')
[ -n "$ZUARCHIVE_LIB" ] || { echo "FAIL: zuarchive installed no lib directory" >&2; exit 1; }
[ -f "$ZUARCHIVE_LIB/libzuarchive.a" ] || { echo "FAIL: libzuarchive.a is not installed" >&2; exit 1; }
for f in include/zuarchive.h include/zuarchive-r.h; do
  [ -f "$LIB/zuarchive/$f" ] || { echo "FAIL: $f is not installed" >&2; exit 1; }
done

echo "==> the fixture declares no run-time dependency"
if grep -qE '^(Imports|Depends):' tools/zuarchivelink/DESCRIPTION; then
  echo "FAIL: zuarchivelink declares Imports or Depends; it must link, not load" >&2
  exit 1
fi
if grep -qE '^[[:space:]]*(import|importFrom)\(' tools/zuarchivelink/NAMESPACE; then
  echo "FAIL: zuarchivelink imports a namespace; it must link, not load" >&2
  exit 1
fi

# --preclean, so configure and Makevars.in run from scratch.
echo "==> installing the fixture (its configure resolves both archives)"
R CMD INSTALL --preclean --no-multiarch --library="$LIB" \
  tools/zuarchivelink >/dev/null

so=$(find "$LIB/zuarchivelink/libs" -name 'zuarchivelink.*' | head -1)
case "$(uname -s)" in
  MINGW* | MSYS* | CYGWIN*) windows=yes ;;
  *) windows=no ;;
esac
if [ "$windows" = no ] && command -v nm >/dev/null 2>&1 && [ -n "$so" ] &&
   [ "$(nm "$so" 2>/dev/null | wc -l | tr -d ' ')" != "0" ]; then
  echo "==> zuarchive's code is linked into the fixture, and none of it is exported"
  # Undefined zuar_ symbols would be left for the loader: macOS links
  # package shared objects with -undefined dynamic_lookup, so a dropped
  # PKG_LIBS fails only at load time there.
  u=$(nm -u "$so" 2>/dev/null | grep -cE '_*(zuar_|zuarchive_|mz_|zukomp_)' || true)
  [ "$u" = "0" ] || { echo "FAIL: $u zuarchive or zukomp symbols are undefined in $so" >&2; exit 1; }
  d=$(nm "$so" 2>/dev/null | grep -cE ' [Tt] _*zuar_archive_open_mem$' || true)
  [ "$d" = "1" ] || { echo "FAIL: zuar_archive_open_mem is not linked into $so" >&2; exit 1; }
  sh tools/check-symbols.sh --package zuarchivelink "$so"
else
  # Windows: R exports from a .def file and mingw nm does not read a PE
  # DLL's export table (tools/check-symbols.sh says so), and the link is
  # strict, so a dropped PKG_LIBS failed the install above.
  echo "==> skipped the shared object's symbol audit on this platform: $so"
fi
if command -v nm >/dev/null 2>&1; then
  sh tools/check-symbols.sh --archive "$ZUARCHIVE_LIB/libzuarchive.a"
fi

echo "==> the fixture reads what archive_read() reads"
FIXTURES=$(cd tests/testthat/fixtures && { pwd -W 2>/dev/null || pwd; })
Rscript --vanilla tools/check-linking.R record "$FIXTURES" ./.check-linking/bytes.rds

echo "==> and the same with zuarchive uninstalled"
# R_LIBS_USER='-' and an empty R_LIBS_SITE, so a zuarchive in the user's own
# library cannot stand in for the one moved away.
mv "$LIB/zuarchive" "$LIB/.zuarchive-hidden"
R_LIBS="$LIB" R_LIBS_USER='-' R_LIBS_SITE='' \
  Rscript --vanilla tools/check-linking.R replay "$FIXTURES" ./.check-linking/bytes.rds
mv "$LIB/.zuarchive-hidden" "$LIB/zuarchive"

echo "==> libzuarchive.a links, reads ZIP and Compound File members, and needs no zuarchive at run time"
