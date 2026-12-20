# MIDI mouse protocol

How a mouse reaches an app on an iPhone as MIDI. An iPhone gives an app no mouse input unless
AssistiveTouch is on, and then only as a pointer, without the raw relative motion a game's camera
needs. It does hand over class-compliant USB MIDI. An adapter between the mouse and the phone turns
each mouse event into one MIDI message, and the app reads them through CoreMIDI.

- A reference adapter: [`firmware/`](../firmware/).
- Receivers: [`dropin/`](../dropin/) (C/C++, Swift, Rust).

## Transport

- Any CoreMIDI source: the app connects to every source the phone lists and looks for new ones
  once a second. A class-compliant USB MIDI device needs no driver and no pairing.
- Only the adapter-to-phone direction is used. The app sends nothing.
- The device's name, vendor and product IDs don't matter; messages are recognised by their content.
- Messages may be split or joined anywhere by the transport. The app reads a byte stream.

## Message

One event is one System Exclusive message of 11 bytes:

```
F0 7D 48 4D seq kind a_lo a_hi b_lo b_hi F7
```

| Byte | Value | Meaning |
|---|---|---|
| 0 | `F0` | System Exclusive start |
| 1 | `7D` | MIDI's manufacturer ID for non-commercial use |
| 2–3 | `48 4D` | "HM": marks the mouse (it began in the game Horizon) |
| 4 | `seq` | 0–127, one more than the message before, wrapping to 0 |
| 5 | `kind` | 0 motion, 1 button, 2 scroll |
| 6–7 | `a_lo a_hi` | first value |
| 8–9 | `b_lo b_hi` | second value |
| 10 | `F7` | System Exclusive end |

Every byte between `F0` and `F7` has its top bit clear, as MIDI requires.

### Values

Motion and scroll carry two signed numbers, each as 14 bits offset by 8192:

```
encoded = value + 8192          (value from -8192 to 8191)
lo = encoded & 0x7F
hi = encoded >> 7
value = lo + (hi << 7) - 8192
```

So `00 40` is 0, `01 40` is +1 and `7F 3F` is −1.

### Kinds

| `kind` | `a` | `b` |
|---|---|---|
| 0 motion | `dx` in mouse counts, right positive | `dy` in mouse counts, **down** positive |
| 1 button | `a_lo` = button number, `a_hi` = 1 pressed, 0 released | unused, send `00 00` |
| 2 scroll | across, in wheel detents, right positive | wheel, in detents, **up** positive |

Button numbers: 0 left, 1 right, 2 middle, 3 back, 4 forward. Higher numbers are extra buttons.

### Examples

| Event | Bytes |
|---|---|
| Move 300 left and 7 down, `seq` 5 | `F0 7D 48 4D 05 00 54 3D 07 40 F7` |
| Right button down, `seq` 127 | `F0 7D 48 4D 7F 01 01 01 00 00 F7` |
| Right button up, `seq` 0 | `F0 7D 48 4D 00 01 01 00 00 00 F7` |
| Wheel one detent up, `seq` 1 | `F0 7D 48 4D 01 02 00 40 01 40 F7` |

Over USB MIDI one message is four 4-byte packets on cable 0:

```
04 F0 7D 48   04 4D seq kind   04 a_lo a_hi b_lo   06 b_hi F7 00
```

## Rules for a sender

- **One message per event, in the order they happened.** A press and its release are two messages,
  however close together; a button change is never folded into a motion message.
- **Motion is relative and unbounded.** Send the mouse's counts as they come. A move larger than
  ±8191 on an axis goes out as several motion messages.
- **Send buttons as changes, not as state.** A button that is still held when the mouse goes away
  should be released with a button-up message.
- **Merging is allowed for motion only.** If the link can't keep up, consecutive motion messages
  may be added together into one. Buttons and scrolls are never merged or reordered.
- **Check each message’s `seq`.** A gap signals missing input. The adapter can use one skipped
  number to signal a batch of stale motion it discarded before sending.
- A message is whole or absent. One cut short is discarded: the parser starts over at the next `F0`.

## What a receiver should do

- Take the events in order, for example once per frame. Consecutive motion messages may be added
  up before use; buttons and scrolls are applied one by one, so a click inside one frame is still a
  press and a release.
- Use motion as relative mouse movement (a camera, aiming). An iPhone has no system pointer, so a
  menu that needs one has to draw its own cursor.
- Use `seq` only to count losses; a gap changes nothing else.
- Ignore any other MIDI traffic: other System Exclusive messages, channel messages and real-time
  bytes, including real-time bytes that arrive inside a mouse message.
- Ignore unknown `kind` values, so later kinds can be added without breaking older receivers.
- Listen to every source, and look for new ones while running, so the adapter can be plugged in at
  any time.

## The manufacturer ID

`7D` is the ID MIDI sets aside for non-commercial, educational and development use; no one owns it.
That suits a hobby protocol. A commercial product should get its own ID from the MIDI Association
and still accept `7D 48 4D`, so existing apps keep working.

## Measured

Through a cable from a Mac standing in for the adapter (the phone as the USB device, so the roles
were reversed), at 125, 250, 500 and 1000 messages a second over ten seconds each: no message lost
or reordered, and a round trip of about 1 ms (measured with Horizon). The first traffic after a port opens can be held back
by a few hundred milliseconds, once.
