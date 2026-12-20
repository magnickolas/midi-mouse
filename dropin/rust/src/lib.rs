//! Mouse input on an iPhone through a USB MIDI adapter. An iPhone hands an app no mouse input unless
//! AssistiveTouch is on, but it does hand over class-compliant USB MIDI. The adapter sends each
//! mouse event as one System Exclusive message (docs/protocol.md).
//!
//! - [`Parser`] turns MIDI bytes back into [`MouseEvent`]s on any platform.
//! - On iOS and macOS, [`events`] listens to every CoreMIDI source and returns what arrived:
//!
//! ```no_run
//! // Once per frame, on the main thread:
//! for event in midi_mouse::events() {
//!     match event {
//!         midi_mouse::MouseEvent::Motion { dx, dy } => { /* turn the camera */ }
//!         midi_mouse::MouseEvent::Button { button, down } => { /* press or release */ }
//!         midi_mouse::MouseEvent::Scroll { x, y } => { /* scroll */ }
//!     }
//! }
//! ```
//!
//! MIT License: see LICENSE.

/// One event of the MIDI mouse.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MouseEvent {
    /// Mouse counts, right and down positive.
    Motion { dx: i32, dy: i32 },
    /// 0 left, 1 right, 2 middle, 3 back, 4 forward; higher numbers are extra buttons.
    Button { button: u8, down: bool },
    /// Wheel detents: `x` right positive, `y` up positive.
    Scroll { x: i32, y: i32 },
}

/// Reads the events out of a MIDI byte stream, which may split or join messages anywhere. Other
/// MIDI traffic is skipped.
#[derive(Debug, Default)]
pub struct Parser {
    message: [u8; 16],
    length: usize,
    inside: bool,
    next_seq: Option<u8>,
    lost: u32,
}

impl Parser {
    pub const fn new() -> Self {
        Self { message: [0; 16], length: 0, inside: false, next_seq: None, lost: 0 }
    }

    /// Appends the events in `bytes` to `events`, in order.
    pub fn feed(&mut self, bytes: &[u8], events: &mut Vec<MouseEvent>) {
        for &byte in bytes {
            match byte {
                0xF0 => {
                    self.inside = true;
                    self.length = 0;
                }
                0xF7 if self.inside => {
                    self.inside = false;
                    if let Some(event) = self.decode() {
                        events.push(event);
                    }
                }
                // Real-time bytes may sit inside any message.
                0xF8..=0xFF => {}
                // Another status byte ends an unfinished message.
                0x80..=0xFF => self.inside = false,
                _ if self.inside => {
                    if self.length < self.message.len() {
                        self.message[self.length] = byte;
                    }
                    self.length += 1;
                }
                _ => {}
            }
        }
    }

    /// Messages the sequence numbers show as lost.
    pub fn lost(&self) -> u32 {
        self.lost
    }

    fn decode(&mut self) -> Option<MouseEvent> {
        if self.length != 9 {
            return None;
        }
        let [0x7D, 0x48, 0x4D, seq, kind, a_lo, a_hi, b_lo, b_hi, ..] = self.message else {
            return None;
        };
        if let Some(expected) = self.next_seq {
            self.lost += u32::from(seq.wrapping_sub(expected) & 0x7F);
        }
        self.next_seq = Some((seq + 1) & 0x7F);
        let value = |lo: u8, hi: u8| i32::from(lo) + (i32::from(hi) << 7) - 8192;
        match kind {
            0 => Some(MouseEvent::Motion { dx: value(a_lo, a_hi), dy: value(b_lo, b_hi) }),
            1 => Some(MouseEvent::Button { button: a_lo, down: a_hi != 0 }),
            2 => Some(MouseEvent::Scroll { x: value(a_lo, a_hi), y: value(b_lo, b_hi) }),
            _ => None, // a later kind: ignored
        }
    }
}

/// The events since the last call, in order. The first call starts listening; sources are looked
/// for again at most once a second, so an adapter plugged in later is picked up. Call it on the
/// main thread. Empty on platforms without CoreMIDI.
pub fn events() -> Vec<MouseEvent> {
    #[cfg(any(target_os = "ios", target_os = "macos", target_os = "tvos"))]
    return apple::events();
    #[cfg(not(any(target_os = "ios", target_os = "macos", target_os = "tvos")))]
    Vec::new()
}

/// Whether a MIDI mouse has sent anything in this run.
pub fn seen() -> bool {
    #[cfg(any(target_os = "ios", target_os = "macos", target_os = "tvos"))]
    return apple::seen();
    #[cfg(not(any(target_os = "ios", target_os = "macos", target_os = "tvos")))]
    false
}

/// Messages the sequence numbers show as lost in this run.
pub fn lost() -> u32 {
    #[cfg(any(target_os = "ios", target_os = "macos", target_os = "tvos"))]
    return apple::lost();
    #[cfg(not(any(target_os = "ios", target_os = "macos", target_os = "tvos")))]
    0
}

#[cfg(any(target_os = "ios", target_os = "macos", target_os = "tvos"))]
mod apple {
    use super::{MouseEvent, Parser};
    use std::ffi::{c_char, c_void};
    use std::sync::atomic::{AtomicBool, Ordering};
    use std::sync::{Mutex, PoisonError};
    use std::time::{Duration, Instant};

    #[link(name = "CoreMIDI", kind = "framework")]
    unsafe extern "C" {
        fn MIDIClientCreate(name: *const c_void, notify: *const c_void, context: *mut c_void, client: *mut u32) -> i32;
        fn MIDIInputPortCreate(
            client: u32,
            name: *const c_void,
            read: unsafe extern "C" fn(*const u8, *mut c_void, *mut c_void),
            context: *mut c_void,
            port: *mut u32,
        ) -> i32;
        fn MIDIGetNumberOfSources() -> usize;
        fn MIDIGetSource(index: usize) -> u32;
        fn MIDIPortConnectSource(port: u32, source: u32, context: *mut c_void) -> i32;
    }

    #[link(name = "CoreFoundation", kind = "framework")]
    unsafe extern "C" {
        fn CFStringCreateWithCString(allocator: *const c_void, text: *const c_char, encoding: u32) -> *const c_void;
    }

    struct State {
        parser: Parser,
        events: Vec<MouseEvent>,
    }

    static STATE: Mutex<State> = Mutex::new(State { parser: Parser::new(), events: Vec::new() });
    static SEEN: AtomicBool = AtomicBool::new(false);
    /// The input port, the sources connected to it, and when sources were last looked for.
    static PORT: Mutex<(Option<u32>, Vec<u32>, Option<Instant>)> = Mutex::new((None, Vec::new(), None));

    /// CoreMIDI's read callback, on its own thread. A `MIDIPacketList` is a packet count and then
    /// packets of a 64-bit time, a 16-bit length and that many bytes, each starting on a 4-byte
    /// boundary on ARM.
    unsafe extern "C" fn read(list: *const u8, _: *mut c_void, _: *mut c_void) {
        let mut state = STATE.lock().unwrap_or_else(PoisonError::into_inner);
        let State { parser, events } = &mut *state;
        let before = events.len();
        // SAFETY: CoreMIDI hands a valid packet list for the length of this call.
        unsafe {
            let count = list.cast::<u32>().read_unaligned();
            let mut packet = list.add(4);
            for _ in 0..count {
                let length = usize::from(packet.add(8).cast::<u16>().read_unaligned());
                let data = packet.add(10);
                parser.feed(std::slice::from_raw_parts(data, length), events);
                packet = data.add(length);
                if cfg!(target_arch = "aarch64") {
                    packet = packet.map_addr(|a| (a + 3) & !3);
                }
            }
        }
        if events.len() > before {
            SEEN.store(true, Ordering::Relaxed);
        }
    }

    fn connect() {
        let mut port = PORT.lock().unwrap_or_else(PoisonError::into_inner);
        let now = Instant::now();
        if port.2.is_some_and(|last| now.duration_since(last) < Duration::from_secs(1)) {
            return;
        }
        port.2 = Some(now);
        // SAFETY: CoreMIDI's C calls with out-pointers to locals and names that outlive the calls.
        unsafe {
            if port.0.is_none() {
                let name = CFStringCreateWithCString(std::ptr::null(), c"MIDI mouse".as_ptr(), 0x0800_0100);
                let (mut client, mut input) = (0u32, 0u32);
                if MIDIClientCreate(name, std::ptr::null(), std::ptr::null_mut(), &mut client) != 0
                    || MIDIInputPortCreate(client, name, read, std::ptr::null_mut(), &mut input) != 0
                {
                    return;
                }
                port.0 = Some(input);
            }
            let Some(input) = port.0 else { return };
            let sources: Vec<u32> = (0..MIDIGetNumberOfSources()).map(|i| MIDIGetSource(i)).collect();
            for &source in &sources {
                if !port.1.contains(&source) {
                    MIDIPortConnectSource(input, source, std::ptr::null_mut());
                }
            }
            port.1 = sources;
        }
    }

    pub(super) fn events() -> Vec<MouseEvent> {
        connect();
        std::mem::take(&mut STATE.lock().unwrap_or_else(PoisonError::into_inner).events)
    }

    pub(super) fn seen() -> bool {
        SEEN.load(Ordering::Relaxed)
    }

    pub(super) fn lost() -> u32 {
        STATE.lock().unwrap_or_else(PoisonError::into_inner).parser.lost
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn message(seq: u8, kind: u8, a: i32, b: i32) -> Vec<u8> {
        let (a, b) = (a + 8192, b + 8192);
        vec![0xF0, 0x7D, 0x48, 0x4D, seq, kind, (a & 0x7F) as u8, (a >> 7) as u8, (b & 0x7F) as u8, (b >> 7) as u8, 0xF7]
    }

    #[test]
    fn events_keep_their_order_across_split_and_joined_packets() {
        let mut stream = message(0, 0, -300, 7);
        stream.extend([0xF0, 0x7D, 0x48, 0x4D, 1, 1, 1, 1, 0, 0, 0xF7]);
        stream.extend([0xF0, 0x7D, 0x48, 0x4D, 2, 1, 1, 0, 0, 0, 0xF7]);
        stream.extend(message(3, 2, 0, -2));
        let (mut parser, mut events) = (Parser::new(), Vec::new());
        // In pieces that cut messages in two, with a real-time byte inside one.
        parser.feed(&stream[..5], &mut events);
        parser.feed(&[0xF8], &mut events);
        parser.feed(&stream[5..30], &mut events);
        parser.feed(&stream[30..], &mut events);
        assert_eq!(
            events,
            [
                MouseEvent::Motion { dx: -300, dy: 7 },
                MouseEvent::Button { button: 1, down: true },
                MouseEvent::Button { button: 1, down: false },
                MouseEvent::Scroll { x: 0, y: -2 },
            ]
        );
        assert_eq!(parser.lost(), 0);
    }

    #[test]
    fn gaps_count_as_lost_and_other_traffic_is_ignored() {
        let (mut parser, mut events) = (Parser::new(), Vec::new());
        parser.feed(&message(126, 0, 1, 1), &mut events);
        parser.feed(&[0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7, 0x90, 60, 100], &mut events);
        parser.feed(&message(1, 0, 2, 2), &mut events); // 127 and 0 never arrive
        assert_eq!(events.len(), 2);
        assert_eq!(parser.lost(), 2);
    }

    #[test]
    fn cut_short_too_long_and_unknown_kinds_are_dropped() {
        let (mut parser, mut events) = (Parser::new(), Vec::new());
        parser.feed(
            &[
                0xF0, 0x7D, 0x48, 0x4D, 0, 0, 0x00, // cut short by the next F0
                0xF0, 0x7D, 0x48, 0x4D, 1, 0, 0, 0x40, 0, 0x40, 0, 0xF7, // a byte too many
                0xF0, 0x7D, 0x48, 0x4D, 2, 9, 0, 0x40, 0, 0x40, 0xF7, // unknown kind
            ],
            &mut events,
        );
        parser.feed(&message(3, 0, 5, -5), &mut events);
        assert_eq!(events, [MouseEvent::Motion { dx: 5, dy: -5 }]);
    }

    #[test]
    fn the_protocols_examples() {
        let (mut parser, mut events) = (Parser::new(), Vec::new());
        parser.feed(
            &[
                0xF0, 0x7D, 0x48, 0x4D, 0x05, 0x00, 0x54, 0x3D, 0x07, 0x40, 0xF7, //
                0xF0, 0x7D, 0x48, 0x4D, 0x7F, 0x01, 0x01, 0x01, 0x00, 0x00, 0xF7, //
                0xF0, 0x7D, 0x48, 0x4D, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0xF7, //
                0xF0, 0x7D, 0x48, 0x4D, 0x01, 0x02, 0x00, 0x40, 0x01, 0x40, 0xF7,
            ],
            &mut events,
        );
        assert_eq!(
            events,
            [
                MouseEvent::Motion { dx: -300, dy: 7 },
                MouseEvent::Button { button: 1, down: true },
                MouseEvent::Button { button: 1, down: false },
                MouseEvent::Scroll { x: 0, y: 1 },
            ]
        );
        assert_eq!(parser.lost(), 121);
        let (mut edges, mut events) = (Parser::new(), Vec::new());
        edges.feed(
            &[
                0xF0, 0x7D, 0x48, 0x4D, 0, 0, 0x7F, 0x3F, 0x01, 0x40, 0xF7, //
                0xF0, 0x7D, 0x48, 0x4D, 1, 0, 0x00, 0x00, 0x7F, 0x7F, 0xF7,
            ],
            &mut events,
        );
        assert_eq!(events, [MouseEvent::Motion { dx: -1, dy: 1 }, MouseEvent::Motion { dx: -8192, dy: 8191 }]);
    }
}
