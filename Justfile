set positional-arguments

# List available recipes
default:
    @just --list

# Check the links and the scripts, run the tests, and build everything into a temporary directory
check: check-commit test
    #!/usr/bin/env bash
    set -euo pipefail
    out=$(mktemp -d)
    trap 'rm -rf "$out"' EXIT
    just build "$out"

# The checks that take seconds: links and scripts; the commit hook runs them
check-commit: check-links
    shellcheck -x ./*.sh shims/*.sh

# Check the links between the files and to their headings; `just check-links --web` also checks web links
check-links mode="":
    #!/usr/bin/env bash
    set -euo pipefail
    offline=(--offline)
    case "{{ mode }}" in
        '') ;;
        --web) offline=() ;;
        *) echo 'Usage: just check-links [--web]' >&2; exit 2 ;;
    esac
    files=()
    while IFS= read -r -d '' file; do
        if [[ -f $file ]]; then files+=("$file"); fi
    done < <(git ls-files -coz --exclude-standard -- '*.md')
    if ((${#files[@]} == 0)); then echo 'check-links: git listed no Markdown files' >&2; exit 1; fi
    lychee "${offline[@]}" --include-fragments --no-progress -- "${files[@]}"

# Test the libraries that can run on the Mac itself
test:
    #!/usr/bin/env bash
    set -euo pipefail
    dir=$(mktemp -d)
    # The test takes permissions away from some of its folders.
    trap 'chmod -R u+rwx "$dir"; rm -rf "$dir"' EXIT
    mkdir "$dir/files"
    /Library/Developer/CommandLineTools/usr/bin/clang -isysroot /Library/Developer/CommandLineTools/SDKs/MacOSX.sdk \
        -mmacosx-version-min=11.0 -Wall -Wextra -Werror -g -fsanitize=address,undefined tests/system_gaps_test.c \
        -framework IOKit -o "$dir/system_gaps_test"
    "$dir/system_gaps_test" "$dir/files"

# Build everything into OUT
build out:
    ./build-overlays.sh "$1"
    ./shims/build-finder-compat.sh "$1"
    ./shims/build-apple-lsd-list.sh "$1"
    ./shims/build-apple-lsd.sh "$1"
    ./shims/build-apple-db.sh "$1"
    ./shims/build-apple-filecoordination.sh "$1"
    ./shims/build-apple-icons.sh "$1"
    ./shims/build-apple-fonts.sh "$1"
    ./shims/build-apple-appleevents.sh "$1"
    ./shims/build-apple-cvms.sh "$1"
