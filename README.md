# compat

The small libraries and stand-ins that get macOS Big Sur's own binaries (11.7.11, build 20G1443, `x86_64`) running on [Darling](https://www.darlinghq.org/). It is part of [Sugarplum](https://github.com/SugarplumProject/sugarplum), which runs the macOS UI on Linux using Darling. Paths such as `harness/…` in the comments are in that repository. Nothing here is Apple's code.

| Part | What it is |
| --- | --- |
| [`src/`](src/) | Overlay libraries for a Darling prefix: `libsystem_eligibility`, which Big Sur's libraries need and Darling lacks (with a variant for Finder), the crash tracer, read access to the keyboard layout preferences, the mounted volumes that Darling leaves out of its list ([`mounted_volumes.c`](src/mounted_volumes.c)), the libraries of Darling's that must look absent ([`absent-libraries.txt`](src/absent-libraries.txt)), the switch that makes Apple's OpenCL compile inside the app ([`software_opencl.c`](src/software_opencl.c)), answers for system calls and IOKit functions that Darling lacks and an app needs to save over a file or to scroll with a touchpad ([`system_gaps.c`](src/system_gaps.c)), the startup metadata probe that is inserted into every app, and a `SystemVersion.plist` that says Big Sur. |
| [`shims/`](shims/) | What Apple's `launchservicesd`, `lsd`, `filecoordinationd`, `appleeventsd`, font daemons, OpenCL compiler daemons and icon services need to run: inserted libraries (`apple-*-shim.c`, `apple-db-shim.m`, `apple-icons-cache.c`), a replacement for RunningBoard ([`sugarplum-runningboardd.m`](shims/sugarplum-runningboardd.m)) and two read-only query tools. `apple-db-shim.m` lets `lsd` and the apps read three bundles that Darling refuses them: Calculator, TextEdit and `CoreTypes.bundle`, which declares the system's file types. |

## Building

The builds need macOS with the Command Line Tools, and GNU awk as `awk`. Each script takes the output directory as its argument, writes `x86_64` files for macOS 11, and removes only its own part of `OUT`. It fails if a program has chained fixups (`LC_DYLD_CHAINED_FIXUPS`), which Darling's dyld cannot load.

```sh
./build-overlays.sh OUT                     # OUT/System and OUT/usr, laid out as in the prefix
./shims/build-finder-compat.sh OUT          # OUT/finder
./shims/build-apple-lsd-list.sh OUT         # OUT/list
./shims/build-apple-lsd.sh OUT              # OUT/lsd
./shims/build-apple-db.sh OUT               # OUT/db
./shims/build-apple-filecoordination.sh OUT # OUT/filecoordination
./shims/build-apple-icons.sh OUT            # OUT/icons
./shims/build-apple-fonts.sh OUT            # OUT/fonts
./shims/build-apple-appleevents.sh OUT      # OUT/appleevents
./shims/build-apple-cvms.sh OUT             # OUT/cvms
```

## Apple's files

This repository has none of Apple's files, and no build needs any. The daemons that the shims are for come from your own Big Sur installer. Sugarplum's [system image builder](https://github.com/SugarplumProject/sugarplum/blob/main/runtime/image.manifest) puts both together.

## Checks

`just check` runs shellcheck, checks the Markdown links, runs the tests in [`tests/`](tests/) and runs all the builds. The dev shell (`nix develop`, or direnv) has the tools; the compiler is Apple's. [CI](.github/workflows/check.yml) runs it on every pull request and push to `main`, or just the link check if only Markdown files changed. `just check-commit` is only the links and shellcheck, for the commit hook of the Sugarplum repository.

## Issues

Issues are kept in one place, the [Sugarplum repository](https://github.com/SugarplumProject/sugarplum/issues). This repository has none of its own. In a commit message, name an issue in full: `SugarplumProject/sugarplum#128`. In older messages, `sugarplum#N` is an issue there.

## License

[Mozilla Public License 2.0](LICENSE).

_Not affiliated with, authorized, sponsored or endorsed by Apple Inc. macOS is Apple's. See [Legal](https://github.com/SugarplumProject/sugarplum/blob/main/docs/LEGAL.md)._
