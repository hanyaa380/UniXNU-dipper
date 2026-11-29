#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
SDK=${A630_USER_SDK:-$(xcrun --sdk iphoneos --show-sdk-path)}
OUT=${1:-"$ROOT/build/a630-user/a630-user-test"}
ENTITLEMENTS="$ROOT/payload-a630-user/a630-user-test-entitlements.plist"

mkdir -p "$(dirname "$OUT")"
xcrun --sdk iphoneos clang \
    -target arm64-apple-ios17.0 \
    -isysroot "$SDK" \
    -O2 -Wall -Wextra -Werror \
    -framework CoreFoundation \
    -framework IOKit \
    -o "$OUT" \
    "$ROOT/package/tests/a630-user-test.c"

codesign --force --sign - --pagesize 4096 \
    --identifier org.blu-sharky.a630-user-test \
    --entitlements "$ENTITLEMENTS" "$OUT"
codesign --verify --strict "$OUT"
printf '%s\n' "$OUT"
