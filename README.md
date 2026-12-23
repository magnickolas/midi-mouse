# MIDI mouse

A real mouse for iPhone games, through USB MIDI.

An iPhone gives apps no mouse input unless AssistiveTouch is on. That includes Apple's own mouse API,
`GCMouse`. What an iPhone does pass to any app, with no driver, pairing or jailbreak, is a
class-compliant **USB MIDI** device.

So a small board sits between the mouse and the phone. It reads the mouse over USB and sends each
movement, click and scroll as one MIDI message. The app reads those messages through CoreMIDI and
gets the mouse's own counts, buttons and wheel at its full polling rate (1000 Hz mice included).

```
USB mouse ──USB-A──▶ [ RP2040 / RP2350 board ] ──USB-C──▶ iPhone ──CoreMIDI──▶ your app
```

**Apps have to add support for it.** The adapter does nothing in a game that doesn't read it. Adding
that takes [a few lines of code](#add-it-to-your-app).

## What's here

| Folder | What |
|---|---|
| [`firmware/`](firmware/) | The adapter's firmware (C, Pico SDK), for two ready-made boards |
| [`dropin/`](dropin/) | Code an app adds to read the adapter: [C/C++](dropin/c/), [Swift](dropin/swift/), [Rust](dropin/rust/) |
| [`docs/protocol.md`](docs/protocol.md) | The protocol: 11 bytes per event |
| [`tools/`](tools/) | `listen.py` checks an adapter on a computer; `midi_mouse_send.c` acts as one from a Mac |

## Build an adapter

**1. Get a board** that has both a USB-C port and a USB-A socket, so no wiring is needed:

| Board | Notes |
|---|---|
| [Adafruit Feather RP2040 with USB Type A Host](https://learn.adafruit.com/adafruit-feather-rp2040-with-usb-type-a-host) | Feeds the mouse through its own boost converter |
| [Waveshare RP2350-USB-A](https://www.waveshare.com/wiki/RP2350-USB-A) | Smaller; feeds the mouse straight from USB-C. See [its note](firmware/README.md) on unplugging the mouse |

Both work with USB-C iPhones, and with Lightning iPhones through a Lightning to USB adapter (often
sold as a "camera adapter" or "OTG adapter"). Tested on an iPhone 16 Pro Max (USB-C) and an
iPhone 13 Pro Max (Lightning).

**2. Download the firmware** for your board:

- Feather RP2040: [`midi_mouse_adapter_feather_rp2040.uf2`](https://github.com/magnickolas/midi-mouse/releases/latest/download/midi_mouse_adapter_feather_rp2040.uf2)
- Waveshare RP2350: [`midi_mouse_adapter_waveshare_rp2350.uf2`](https://github.com/magnickolas/midi-mouse/releases/latest/download/midi_mouse_adapter_waveshare_rp2350.uf2)

Or [build it yourself](firmware/README.md#build).

**3. Flash it.** Hold **BOOT**, press **RESET**, release **BOOT**. The board shows up as a drive
(`RPI-RP2`, or `RP2350` on the Waveshare). Copy the `.uf2` file onto it, and it restarts
as the adapter.

**4. Check it.** Plug a mouse into the A socket and the USB-C into a Mac. Audio MIDI Setup lists
**Mouse MIDI adapter**. The status light means:
- Fast blink (red on the Waveshare): no host has taken the adapter.
- Slow blink (amber): taken, but no mouse recognised.
- Steady (green): working.

To see the messages arrive, run `uv run --with python-rtmidi python tools/listen.py 10`. It counts
events and lost messages and shows the motion rate.

**5. Play.** Plug the adapter into the iPhone: directly or through a hub on USB-C, or through the
Lightning to USB adapter on Lightning. Turn AssistiveTouch off, then switch on the MIDI mouse setting
in an app that supports the adapter.

More detail on latency, building and debugging:
[`firmware/README.md`](firmware/README.md).

## Add it to your app

Any app on iOS (or macOS or tvOS) can read the adapter with a few lines. Pick a language in
[`dropin/`](dropin/):

- **C / C++**: `midi_mouse.h` is a header-only parser; `midi_mouse_coremidi.c` listens to CoreMIDI.
- **Swift**: add this repository as a Swift package and import `MidiMouse`.
- **Rust**: add the `midi-mouse` crate from this repository or a local checkout. Call
  `midi_mouse::events()` once per frame.

Each one listens to every MIDI source and picks up an adapter plugged in at any time. It hands you
`motion(dx, dy)`, `button(n, down)` and `scroll(x, y)` events in order.

For a touch-based game, use relative mouse motion to move an on-screen cursor. Feed the left
button press, movement while held, and release into the same game logic that handles a finger
tap or drag. This lets mouse and touchscreen input work side by side.

**No adapter yet?** `tools/midi_mouse_send.c` makes a Mac act as one over the cable. It can move in
a square, click, hold the right button and scroll. See [`dropin/README.md`](dropin/README.md#testing-without-an-adapter).

## License

[MIT](LICENSE). The firmware builds on the Pico SDK, TinyUSB and Pico-PIO-USB, which keep their
own licenses. The USB ID `1209:0001` is pid.codes' test ID; a product needs its own.

---

*Built with AI assistance.*
