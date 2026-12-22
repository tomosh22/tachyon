# Releasing Hotvane

## Make a release

1. Set the version in `CMakeLists.txt` (`project(hotvane VERSION ...)`) and add a section to `CHANGELOG.md`.
2. Merge to `main` and wait for CI. It builds the packages, installs them, records the demo program with them and
   uninstalls them, on both systems.
3. Push the tag: `git tag v0.9.0 && git push origin v0.9.0`.
4. The `release` workflow checks that the tree is ready, builds everything again and creates a **draft** release with the
   packages and `SHA256SUMS`. Try the packages on a real machine, then publish the draft.
5. Keep the artifacts `symbols-linux` and `symbols-windows` of that run (they expire): crash reports from customers
   cannot be read without them.

`packaging/test/smoke_linux.sh` and `packaging/test/smoke_windows.ps1` are the installation tests; they can be run by hand.

## Before the first sale

The `release` workflow refuses to run until the first three are done.

| What | Where |
|---|---|
| Publisher name and support address | repository variables `HOTVANE_VENDOR` and `HOTVANE_SUPPORT_CONTACT` |
| Licence agreement | `packaging/EULA.txt`: a draft with `[[placeholders]]`, for a lawyer to review |
| Changelog | `CHANGELOG.md` |
| Code signing | The Windows programs are not signed, so SmartScreen warns about them. With a certificate, set the repository variable `HOTVANE_SIGN_COMMAND` (see `packaging/windows/sign.ps1`) and, if needed, the secret `HOTVANE_SIGN_SECRET`. |
| Product name | No domain, package or product called Hotvane was found in December 2026, but the trademark registers were not searched. Search USPTO, TMview and WIPO (classes 9 and 42), have a lawyer confirm it, and register the domain. |
| Licence keys and payment | There is no licence check in the programs. Decide whether to add one or to sell on trust. |
| This repository | It is public and has no licence file. Decide whether it should be private. |
| Real machines | The verification queue in [PROGRESS.md](PROGRESS.md): a Windows desktop, a real GPU, high DPI, a real engine. |

## Supported systems

- Windows 10 1703 or newer, 64-bit. Paths outside the system's code page need Windows 10 1903 or newer.
- Linux x86-64 with glibc 2.38 and libstdc++ 13.1 or newer: Ubuntu 24.04, Debian 13 and later. The packages are built on
  Ubuntu 24.04; for older systems they would have to be built on one.
