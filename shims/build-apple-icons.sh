#!/bin/bash
# Build the libraries that Big Sur's two icon services need into OUT/icons. Needs no Apple files.
set -euo pipefail
[[ $# -eq 1 ]] || { echo "Usage: $0 OUT" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=../build-lib.sh
. "$here/../build-lib.sh"
out=$(compat_out "$1")/icons
rm -rf "$out"
mkdir -p "$out"
for part in shim cache; do
    lib=libapple-icons-$part.dylib
    clang -arch x86_64 -mmacosx-version-min=11.0 -Wl,-no_fixup_chains -dynamiclib \
        -install_name "/usr/local/libexec/$lib" -Wall -Wextra -Werror \
        "$here/apple-icons-$part.c" -o "$out/$lib"
    compat_check_fixups "$out/$lib"
done
