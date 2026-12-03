# CMake toolchain for cross-building Ferny for Windows x64 from macOS (or Linux)
# with MinGW-w64 and Qt for Windows. Used by scripts/package-exe-macos.sh.
#
#   FERNY_MINGW_SYSROOT  MinGW-w64 sysroot (x86_64-w64-mingw32 directory)
#   FERNY_QT_WIN_DIR     Qt for Windows mingw_64 installation (lib, include, lib/cmake)
#
# The MinGW static entry point of Qt needs __argc/__argv, which live in
# libmsvcrt-os, so it is added after the objects of every executable.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

set(CMAKE_FIND_ROOT_PATH "${FERNY_MINGW_SYSROOT}" "${FERNY_QT_WIN_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(CMAKE_CXX_STANDARD_LIBRARIES "-lmsvcrt-os")
set(CMAKE_C_STANDARD_LIBRARIES "-lmsvcrt-os")
