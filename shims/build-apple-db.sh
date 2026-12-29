#!/bin/bash
# Build the library that Big Sur's lsd and the apps need for the LaunchServices database, and a lookup probe, into OUT/db.
# Needs no Apple files.
set -euo pipefail
[[ $# -eq 1 ]] || { echo "Usage: $0 OUT" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=../build-lib.sh
. "$here/../build-lib.sh"
out=$(compat_out "$1")/db
rm -rf "$out"
mkdir -p "$out"
flags=(-arch x86_64 -mmacosx-version-min=11.0 "-Wl,-no_fixup_chains" -Wall -Wextra -Werror)
clang "${flags[@]}" -framework Foundation -framework CoreServices "$here/apple-db-query.m" -o "$out/apple-db-query"
clang "${flags[@]}" -dynamiclib \
    -framework Foundation -framework CoreFoundation -install_name /usr/local/libexec/libapple-db-shim.dylib \
    "$here/apple-db-shim.m" -o "$out/libapple-db-shim.dylib"
compat_check_fixups "$out/libapple-db-shim.dylib" "$out/apple-db-query"
