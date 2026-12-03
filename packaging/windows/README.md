# Windows packaging

Build files for the Windows x64 installers.

| File | Used by | Purpose |
|---|---|---|
| `Ferny.wxs` | `scripts/package-msi.ps1` | WiX v3 definition for the MSI |
| `ferny.nsi` | `scripts/package-exe-macos.sh` | NSIS definition for the `.exe` installer |
| `mingw-x64.cmake` | `scripts/package-exe-macos.sh` | MinGW-w64 toolchain file for CMake |
| `ferny.rc`, `ferny.ico` | both | Executable resources and icon |

## Building the `.exe` from macOS (arm64)

`scripts/package-exe-macos.sh [--ref <ref> | --working-tree] [--out <dir>]`

Needs on the host:

- Homebrew `mingw-w64`, `ninja`, `cmake`, `makensis` (NSIS), and the Rust
  toolchain pinned in `rust-toolchain.toml` with the target
  `x86_64-pc-windows-gnu`.
- Qt 6.10.3 for Windows (`mingw_64`) and for macOS, same version. Override the
  locations with `QT_WIN_DIR`, `QT_MAC_DIR` and `MINGW_SYSROOT`. The paths must
  not contain quotes, `$`, backticks or backslashes.

The script builds from a committed ref (`git archive`) unless
`--working-tree` is given, and never replaces an existing output. The
installer is not signed.

## Other hosts

Only macOS arm64 is supported by `scripts/package-exe-macos.sh`. The MSI route
(`scripts/package-msi.ps1`) runs on Windows. Neither installer has been
verified on a Windows machine: not verified.
