set positional-arguments

# List available recipes
default:
    @just --list

# Check the links and the scripts, and build what needs no Apple files into a temporary directory
check: check-links
    #!/usr/bin/env bash
    set -euo pipefail
    shellcheck -x ./*.sh shims/*.sh
    out=$(mktemp -d)
    trap 'rm -rf "$out"' EXIT
    just build "$out"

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

# Build what needs no Apple files into OUT; the README has the scripts for the rest
build out:
    ./build-overlays.sh "$1"
    ./shims/build-finder-compat.sh "$1"
    ./shims/build-apple-lsd-list.sh "$1"
