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
set -eu
os=${1:?usage: platform.sh macos|windows|ubuntu}
profile=${R_ACTIONS_PROFILE:-full}
echo "platform.sh: $os, profile $profile"

step() { printf '\n==> %s\n' "$*"; }

case "$os" in
macos | windows | ubuntu)
    step "libzuarchive.a, linked by a consumer package (tools/check-linking.sh)"
    sh tools/check-linking.sh
    ;;
*)
    echo "platform.sh: unknown os '$os'" >&2
    exit 2
    ;;
esac
echo
echo "platform.sh: $os done"
