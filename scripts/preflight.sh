#!/usr/bin/env sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CC_BIN=${CC:-cc}

for tool in "$CC_BIN" make python3; do
  command -v "$tool" >/dev/null 2>&1 || {
    echo "required tool not found: $tool" >&2
    exit 1
  }
done

cd "$ROOT"
if command -v sha256sum >/dev/null 2>&1; then
  sha256sum -c SOURCE-MANIFEST.sha256 >/dev/null
elif command -v shasum >/dev/null 2>&1; then
  shasum -a 256 -c SOURCE-MANIFEST.sha256 >/dev/null
else
  echo "warning: no SHA-256 verification tool found" >&2
fi

machine=$(uname -m)
case "$machine" in
  armv7l|armv6l|arm) profile=ARM32-scalar ;;
  x86_64|amd64) profile=x86-64-scalar ;;
  aarch64|arm64) profile=AArch64-scalar-with-optional-PMULL ;;
  *) profile=unqualified-port ;;
esac

echo "platform=$machine"
echo "profile=$profile"
echo "compiler=$($CC_BIN --version | sed -n '1p')"
echo "next=make check"
if [ "$profile" = ARM32-scalar ]; then
  echo "note=DIT and the PMULL fallback are unavailable; qualify the scalar binary on this target"
fi
