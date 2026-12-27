#!/bin/bash
# Build the library that Big Sur's file coordination daemon needs into OUT/filecoordination, next to the Intel part of the
# daemon and its job from ROOT, the extracted Big Sur files.
set -euo pipefail
[[ $# -eq 2 ]] || { echo "Usage: $0 ROOT OUT" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=../build-lib.sh
. "$here/../build-lib.sh"
root=$(compat_root "$1")
out=$(compat_out "$2")/filecoordination
rm -rf "$out"
mkdir -p "$out"
shim=$out/libapple-filecoordination-shim.dylib
clang -arch x86_64 -mmacosx-version-min=11.0 -Wl,-no_fixup_chains -Wall -Wextra -Werror -dynamiclib \
    -framework CoreFoundation -framework DiskArbitration -install_name "/usr/local/libexec/${shim##*/}" \
    "$here/apple-filecoordination-shim.c" -o "$shim"
compat_check_fixups "$shim"
lipo "$root/usr/sbin/filecoordinationd" -thin x86_64 -output "$out/filecoordinationd"
install -m 0644 "$root/System/Library/LaunchDaemons/com.apple.FileCoordination.plist" "$out/"
