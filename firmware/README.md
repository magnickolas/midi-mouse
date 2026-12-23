# MIDI mouse adapter

Firmware for a board with a USB-C port and a USB-A host socket. A USB mouse plugs into the A
socket; the USB-C port goes to the iPhone (or a hub on it), where it
is a class-compliant USB MIDI device that any app with a [receiver](../dropin/) can read. An iPhone
gives an app no mouse input without AssistiveTouch; MIDI it does give.

| Board | `PICO_BOARD` | State |
|---|---|---|
| [Adafruit Feather RP2040 with USB Type A Host](https://learn.adafruit.com/adafruit-feather-rp2040-with-usb-type-a-host) | `adafruit_feather_rp2040_usb_host` (default) | Works on an iPhone with a Glorious Model O |
| [Waveshare RP2350-USB-A](https://www.waveshare.com/wiki/RP2350-USB-A) | `waveshare_rp2350_usb_a` | Works on an iPhone |

The wiring of each is in `src/board.h`. The Feather feeds the mouse through a boost converter,
which the firmware switches on gradually; the Waveshare board feeds it straight from USB-C. The
report decoding and message bytes are tested on a computer (`test/`).

The Waveshare board's schematic has a 1.5 kΩ pull-up (R13) on the A socket's D+, so its host port
always reads "full-speed device attached": the firmware cannot see a mouse being unplugged there
(replug the adapter after replugging the mouse), and a low-speed mouse should not work unless R13
is removed.

## What it sends

One System Exclusive message per event, in the order the mouse reported them
([../docs/protocol.md](../docs/protocol.md)):

```
F0 7D 48 4D seq kind a_lo a_hi b_lo b_hi F7
```

| kind | a | b |
|---|---|---|
| 0 motion | dx | dy (down positive) |
| 1 button | `a_lo` = button (0 left, 1 right, 2 middle, 3 back, 4 forward), `a_hi` = 1 down | |
| 2 scroll | across | wheel detents (up positive) |

`seq` counts 0..127; motion and scroll values are 14 bits, offset by 8192.

## How it stays fast

- Core 1 only runs the USB host, core 0 only the MIDI device; neither sleeps or logs.
- The mouse stays in report protocol and its report descriptor is parsed, so 16-bit motion, side
  buttons and its own polling rate (`bInterval`, 1 ms for a 1000 Hz mouse) are kept. Boot protocol
  is the fallback.
- Interfaces that are not a mouse (its keyboard and media-key interfaces) are never polled.
- Reports are queued as soon as the mouse sends them. As the endpoint recovers from backpressure,
  consecutive motion can be merged. Button presses, releases and scrolls stay separate and in order.
- When the MIDI endpoint stalls for at least 20 ms, queued motion at least 20 ms old is discarded.
  A MIDI message that has already started sending finishes first. The next message signals the
  loss with a sequence gap. Newer motion and button and scroll events stay in order. When the
  adapter detects that the mouse was unplugged, it releases any held buttons.

## Build

Prebuilt firmware for both boards is on the [releases page](https://github.com/magnickolas/midi-mouse/releases/latest).

To build it, run this from the repository root. You need CMake, the [Arm GNU toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads)
(`arm-none-eabi`, with its C library; Homebrew's `arm-none-eabi-gcc` formula lacks it), the
[Pico SDK](https://github.com/raspberrypi/pico-sdk) 2.2 and [Pico-PIO-USB](https://github.com/sekigon-gonnoc/Pico-PIO-USB) 0.7.3:

```sh
git clone -b 2.2.0 https://github.com/raspberrypi/pico-sdk
git -C pico-sdk submodule update --init lib/tinyusb
git clone -b 0.7.3 https://github.com/sekigon-gonnoc/Pico-PIO-USB
export PICO_SDK_PATH=$PWD/pico-sdk PICO_PIO_USB_PATH=$PWD/Pico-PIO-USB

cd firmware
# Feather RP2040 (the default):
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
# or the Waveshare RP2350:
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPICO_BOARD=waveshare_rp2350_usb_a
cmake --build build -j8          # → build/midi_mouse_adapter.uf2
```

Add `-DPICO_TOOLCHAIN_PATH=/path/to/arm-gnu-toolchain` if the toolchain isn't on `PATH`.

`-DADAPTER_DEBUG=ON` builds a firmware that also reports what its USB host sees, through the MIDI
port (`../tools/listen.py` prints it).

The parser and encoder, on the computer:

```sh
cc -Wall -Wextra -I src test/test_mouse_hid.c src/mouse_hid.c -o /tmp/test_mouse_hid && /tmp/test_mouse_hid
```

## Flash

Hold **BOOT**, press **RESET**, release BOOT: the board appears as the drive `RPI-RP2` (`RP2350`
on the Waveshare board). Copy the board's `.uf2` onto it; it restarts as the adapter. Where
the drive does not mount: `picotool load build/midi_mouse_adapter.uf2 && picotool reboot`.

## Check

1. Mouse in the A socket, USB-C to a Mac: Audio MIDI Setup → MIDI Studio shows "Mouse MIDI adapter".
   The LED: fast blink, the host has not taken the adapter (or put it to sleep); slow blink,
   taken but no mouse recognised; lit, working. The Waveshare board's is coloured: red, amber, green.
2. Any MIDI monitor shows a SysEx starting `F0 7D 48 4D` per movement, click and scroll step.
   `uv run --with python-rtmidi python ../tools/listen.py 10` counts them, and shows lost messages and
   the motion rate. The messages: [docs/protocol.md](../docs/protocol.md).
3. On the phone: adapter into the phone (or a hub on it), the app's MIDI mouse setting on, AssistiveTouch off.

USB ID `1209:0001` is pid.codes' test ID; a product needs its own.
