#!/usr/bin/env bash
# Negative tests for scripts/package-exe-macos.sh: it must refuse before it
# needs the Windows toolchain, Qt or git. Runs anywhere; synthetic data only.
# Usage: bash test/scripts/package_exe_macos_test.sh
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SCRIPT="$ROOT/scripts/package-exe-macos.sh"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/ferny-exe-test.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

PASSED=0; FAILED=0
expect() { # expect <name> <expected exit code> <pattern> <command...>
  local name="$1" want="$2" pattern="$3"; shift 3
  local got
  "$@" >"$TMP/out.log" 2>&1; got=$?
  if [ "$got" -eq "$want" ] && grep -q -- "$pattern" "$TMP/out.log"; then
    echo "ok   $name"; PASSED=$((PASSED + 1))
  else
    echo "FAIL $name (exit $got, expected $want and '$pattern')"
    sed 's/^/     /' "$TMP/out.log" | tail -n 10
    FAILED=$((FAILED + 1))
  fi
}

if bash -n "$SCRIPT"; then
  echo "ok   syntax"; PASSED=$((PASSED + 1))
else
  echo "FAIL syntax"; FAILED=$((FAILED + 1))
fi

expect "unknown option" 1 "unknown argument: --bogus" bash "$SCRIPT" --bogus
expect "missing option value" 1 "needs a value" bash "$SCRIPT" --ref
expect "ref and working tree conflict" 1 "choose either" \
  bash "$SCRIPT" --ref HEAD --working-tree
expect "quote in a path is refused" 1 "must not contain quotes" \
  env QT_WIN_DIR="$TMP/a\"b" bash "$SCRIPT" --working-tree
expect "dollar in a path is refused" 1 "must not contain quotes" \
  env QT_MAC_DIR="$TMP/a\$b" bash "$SCRIPT" --working-tree

if [ "$(uname -s)" != "Darwin" ]; then
  expect "other systems refused" 1 "run on macOS" bash "$SCRIPT" --working-tree
else
  echo "skip other systems (this is macOS)"
fi

echo "$PASSED passed, $FAILED failed"
[ "$FAILED" -eq 0 ]
