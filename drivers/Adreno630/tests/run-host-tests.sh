#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
COMPONENT="$ROOT/drivers/Adreno630"
BUILD=${TMPDIR:-/tmp}/native-a630-host-tests.$$

trap 'rm -rf "$BUILD"' EXIT HUP INT TERM
mkdir -p "$BUILD"

: "${CXX:=c++}"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/tests/test_profile.c" \
    -o "$BUILD/test-profile"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Bringup.c" \
    "$COMPONENT/tests/test_bringup.c" -o "$BUILD/test-bringup"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Io.c" \
    "$COMPONENT/tests/test_io.c" -o "$BUILD/test-io"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Io.c" \
    "$COMPONENT/NativeA630Board.c" "$COMPONENT/tests/test_board.c" \
    -o "$BUILD/test-board"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Io.c" \
    "$COMPONENT/NativeA630Gmu.c" "$COMPONENT/tests/test_gmu.c" \
    -o "$BUILD/test-gmu"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Io.c" \
    "$COMPONENT/NativeA630Rsc.c" "$COMPONENT/tests/test_rsc.c" \
    -o "$BUILD/test-rsc"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Io.c" \
    "$COMPONENT/NativeA630Gmu.c" "$COMPONENT/NativeA630Rsc.c" \
    "$COMPONENT/NativeA630GmuBoot.c" "$COMPONENT/tests/test_gmuboot.c" \
    -o "$BUILD/test-gmuboot"
"$CXX" -std=c++17 -Wall -Wextra -Werror -I"$COMPONENT" \
    "$COMPONENT/NativeA630Profile.c" "$COMPONENT/NativeA630Io.c" \
    "$COMPONENT/NativeA630Board.c" "$COMPONENT/NativeA630Gmu.c" \
    "$COMPONENT/NativeA630Rsc.c" "$COMPONENT/NativeA630GmuBoot.c" \
    "$COMPONENT/NativeA630Bringup.c" "$COMPONENT/NativeA630Lifecycle.c" \
    "$COMPONENT/tests/test_lifecycle.c" -o "$BUILD/test-lifecycle"

"$BUILD/test-profile"
"$BUILD/test-bringup"
"$BUILD/test-io"
"$BUILD/test-board"
"$BUILD/test-gmu"
"$BUILD/test-rsc"
"$BUILD/test-gmuboot"
"$BUILD/test-lifecycle"
