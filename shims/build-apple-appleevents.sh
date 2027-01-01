#!/bin/bash
# Build the library that Big Sur's Apple event daemon needs into OUT/appleevents. Needs no Apple files.
set -euo pipefail
[[ $# -eq 1 ]] || { echo "Usage: $0 OUT" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=../build-lib.sh
. "$here/../build-lib.sh"
out=$(compat_out "$1")/appleevents
rm -rf "$out"
mkdir -p "$out"
shim=$out/libapple-appleevents-shim.dylib
clang -arch x86_64 -mmacosx-version-min=11.0 -Wl,-no_fixup_chains -Wall -Wextra -Werror -dynamiclib \
    -install_name "/usr/local/libexec/${shim##*/}" \
    "$here/apple-appleevents-shim.c" -o "$shim"
compat_check_fixups "$shim"
