#!/bin/sh
# Runs every test that needs no hardware: the receivers (with CoreMIDI loopbacks on a Mac) and the
# firmware's report decoding and MIDI queue. The firmware itself builds with the Pico SDK.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

echo "== C / C++"
cc -std=c99 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined dropin/c/test/midi_mouse_test.c -o "$out/c" && "$out/c"
c++ -x c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined dropin/c/test/midi_mouse_test.c -o "$out/cpp" && "$out/cpp"
if [ "$(uname)" = Darwin ]; then
  cc -Wall -Wextra -Werror dropin/c/midi_mouse_coremidi.c dropin/c/test/coremidi_loopback.c \
    -framework CoreMIDI -framework CoreFoundation -o "$out/loop" && "$out/loop"
fi

echo "== firmware: report decoding"
cc -Wall -Wextra -I firmware/src firmware/test/test_mouse_hid.c firmware/src/mouse_hid.c -o "$out/hid" && "$out/hid"
echo "== firmware: MIDI stall recovery"
cc -std=c99 -Wall -Wextra -Werror -I firmware/src firmware/test/test_midi_bridge.c \
  firmware/src/midi_bridge.c firmware/src/mouse_hid.c -o "$out/bridge" && "$out/bridge"

echo "== Swift"
if command -v swift >/dev/null; then
  swift test --scratch-path "$out/swift" > "$out/swift.log" 2>&1 || {
    cat "$out/swift.log"
    exit 1
  }
  grep -E "Executed [0-9]+ tests" "$out/swift.log" | tail -1
fi

echo "== Rust"
if command -v cargo >/dev/null; then (cd dropin/rust && CARGO_TARGET_DIR="$out/rust" cargo test -q 2>&1 | grep "test result"); fi
