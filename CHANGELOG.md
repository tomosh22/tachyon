# Changelog

## 0.9.0

First packaged version.

- Installers for Windows (`.exe`, `.zip`) and Linux (`.deb`, `.tar.gz`) with the programs, the SDK, a sample trace and
  the documentation.
- The agent records with the platform's own backend by default. It used to replay a file unless told otherwise.
- `--out` is relative to the directory in which `hotvane-cli` runs.
- Raw recordings are deleted after the conversion. `--keep-raw` keeps them.
- Linux: programs started by an agent that runs as root get the rights of the user who asked, and the traces belong to
  that user. `sudo hotvane-agent` listens where that user's programs look for it.
- Linux: `hotvane-enable-capture` allows chosen users to record without a password.
- Viewer: the analysis can be limited to chosen threads; symbol servers can be added in the Symbols panel; sample
  trace, user guide and version details are in the menus.
- `hotvane-cli export` uses the `.symbols.json` file beside a trace.
