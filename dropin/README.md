# Drop-in receivers

Each one does the same thing:
- Listens to every CoreMIDI source and picks up adapters plugged in later.
- Turns the bytes back into events, in order: **motion** `dx, dy` in mouse counts (right and down
  positive), **button** `n, down` (0 left, 1 right, 2 middle, 3 back, 4 forward) and **scroll**
  `x, y` in wheel detents (up positive).
- Counts lost messages.

The parsers have no platform code, so they also work on other systems or with your own MIDI input.

In the app, give the player a switch for it (off by default is fine), and tell them to turn
AssistiveTouch off.

## C / C++ (`c/`)

Copy `midi_mouse.h`, plus `midi_mouse_coremidi.c` and `midi_mouse_coremidi.h` for the listener. Link
`CoreMIDI` and `CoreFoundation`.

```c
#include "midi_mouse_coremidi.h"

// On CoreMIDI's thread: queue the events for your game thread.
static void on_event(const midi_mouse_event *e, void *context) {
  switch (e->kind) {
    case MIDI_MOUSE_MOTION: /* e->a = dx, e->b = dy */ break;
    case MIDI_MOUSE_BUTTON: /* e->button, e->down */ break;
    case MIDI_MOUSE_SCROLL: /* e->a = x, e->b = y */ break;
  }
}

midi_mouse_coremidi_start("My Game", on_event, NULL);  // main thread, once
```

In an **SDL3** app, the callback can turn each event into an `SDL_EVENT_MOUSE_MOTION`,
`SDL_EVENT_MOUSE_BUTTON_DOWN/UP` or `SDL_EVENT_MOUSE_WHEEL` with `SDL_PushEvent` (it is thread-safe).
The game then can't tell it from a real mouse.

Only the parser, with your own MIDI input:

```c
midi_mouse_parser p;
midi_mouse_init(&p);
midi_mouse_feed(&p, bytes, length, on_event, context);  // for every chunk, in order
```

## Swift (`swift/`)

In Xcode, use **File → Add Package Dependencies** with
`https://github.com/magnickolas/midi-mouse.git`, select version `0.1.0` or later, and add the
`MidiMouse` product. You can also add the repository root as a local package. The library
supports iOS 15, macOS 11 and tvOS 15.

```swift
import MidiMouse

let mouse = MidiMouseListener(name: "My Game") { event in
    // CoreMIDI's thread: hand the event to your game loop
    switch event {
    case let .motion(dx, dy): break
    case let .button(button, down): break
    case let .scroll(x, y): break
    }
}
try mouse.start()  // on the main thread
```

`mouse.lost` and `mouse.seen` report lost messages and whether anything has arrived.
`MidiMouseParser` is the parser on its own.

## Rust (`rust/`)

Add the crate to your app’s `Cargo.toml`:

```toml
[dependencies]
midi-mouse = { git = "https://github.com/magnickolas/midi-mouse.git", tag = "0.1.0" }
```

For a local checkout, use `midi-mouse = { path = "../midi-mouse/dropin/rust" }` and adjust the
path relative to your app’s manifest.

```rust
// Once per frame, on the main thread (the first call starts listening):
for event in midi_mouse::events() {
    match event {
        midi_mouse::MouseEvent::Motion { dx, dy } => {}
        midi_mouse::MouseEvent::Button { button, down } => {}
        midi_mouse::MouseEvent::Scroll { x, y } => {}
    }
}
```

`midi_mouse::lost()` and `midi_mouse::seen()` report lost messages and whether anything has arrived.
`midi_mouse::Parser` is the parser on its own. On platforms without CoreMIDI, `events()` is always
empty.

## Testing without an adapter

A Mac can stand in for the adapter over the iPhone's cable:

1. Connect the iPhone. In **Audio MIDI Setup**, choose **Window › Show Audio Window**, select the
   iPhone and click **Enable**. The phone now appears as a MIDI device.
2. From the repository root, build and run the sender, with your app running on the phone:

```sh
cc -O2 tools/midi_mouse_send.c -framework CoreMIDI -framework CoreFoundation -o midi_mouse_send
./midi_mouse_send list          # find the iPhone's number
./midi_mouse_send N square      # move in a square for 4 s
./midi_mouse_send N click       # left click
./midi_mouse_send N rclick      # hold the right button for 1 s
./midi_mouse_send N wheel       # one wheel detent up
```

## Tests

`../test.sh` runs every receiver's tests. Each includes a loopback through CoreMIDI on a Mac: a
virtual MIDI source appears after listening has started and sends events, other MIDI traffic and a
gap in the sequence numbers.
