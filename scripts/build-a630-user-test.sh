#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
SDK=${A630_USER_SDK:-$(xcrun --sdk iphoneos --show-sdk-path)}
OUT=${1:-"$ROOT/build/a630-user/a630-user-test"}

mkdir -p "$(dirname "$OUT")"
xcrun --sdk iphoneos clang \
    -target arm64-apple-ios17.0 \
    -isysroot "$SDK" \
    -O2 -Wall -Wextra -Werror \
    -framework CoreFoundation \
    -framework IOKit \
    -o "$OUT" \
    "$ROOT/package/tests/a630-user-test.c"

codesign --force --sign - "$OUT"
printf '%s\n' "$OUT"
