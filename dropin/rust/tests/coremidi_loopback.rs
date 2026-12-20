//! The listener through CoreMIDI on a Mac, without hardware: listening starts first, then a
//! virtual source appears (as an adapter plugged in later would) and sends events, other MIDI
//! traffic and a gap in the sequence numbers.
#![cfg(target_os = "macos")]

use midi_mouse::MouseEvent;
use std::ffi::{c_char, c_void};
use std::time::{Duration, Instant};

#[link(name = "CoreMIDI", kind = "framework")]
unsafe extern "C" {
    fn MIDIClientCreate(name: *const c_void, notify: *const c_void, context: *mut c_void, client: *mut u32) -> i32;
    fn MIDISourceCreate(client: u32, name: *const c_void, source: *mut u32) -> i32;
    fn MIDIPacketListInit(list: *mut u8) -> *mut u8;
    fn MIDIPacketListAdd(list: *mut u8, size: usize, current: *mut u8, time: u64, length: usize, data: *const u8) -> *mut u8;
    fn MIDIReceived(source: u32, list: *const u8) -> i32;
}

#[link(name = "CoreFoundation", kind = "framework")]
unsafe extern "C" {
    fn CFStringCreateWithCString(allocator: *const c_void, text: *const c_char, encoding: u32) -> *const c_void;
    fn CFRunLoopRunInMode(mode: *const c_void, seconds: f64, return_after_source: u8) -> i32;
    static kCFRunLoopDefaultMode: *const c_void;
}

fn run_loop_for(seconds: f64) {
    // SAFETY: runs the current thread's run loop for a while.
    unsafe { CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, 0) };
}

fn send(source: u32, bytes: &[u8]) {
    let mut buffer = [0u8; 256];
    // SAFETY: a packet list in a local buffer of the size given.
    unsafe {
        let list = buffer.as_mut_ptr();
        let packet = MIDIPacketListInit(list);
        MIDIPacketListAdd(list, buffer.len(), packet, 0, bytes.len(), bytes.as_ptr());
        MIDIReceived(source, list);
    }
}

#[test]
fn a_source_plugged_in_later_is_picked_up_and_decoded() {
    assert!(midi_mouse::events().is_empty()); // starts listening
    let (mut client, mut source) = (0u32, 0u32);
    // SAFETY: CoreMIDI calls with out-pointers to locals.
    unsafe {
        let name = CFStringCreateWithCString(std::ptr::null(), c"Fake MIDI mouse".as_ptr(), 0x0800_0100);
        assert_eq!(MIDIClientCreate(name, std::ptr::null(), std::ptr::null_mut(), &mut client), 0);
        assert_eq!(MIDISourceCreate(client, name, &mut source), 0);
    }
    // Sources are looked for at most once a second.
    let deadline = Instant::now() + Duration::from_millis(1500);
    while Instant::now() < deadline {
        run_loop_for(0.1);
        midi_mouse::events();
    }
    let down = [0xF0, 0x7D, 0x48, 0x4D, 0x08, 0x01, 0x00, 0x01, 0x00, 0x00, 0xF7];
    send(source, &[0xF0, 0x7D, 0x48, 0x4D, 0x05, 0x00, 0x54, 0x3D, 0x07, 0x40, 0xF7]);
    send(source, &[0x90, 60, 100]);
    send(source, &down[..6]);
    send(source, &down[6..]);
    send(source, &[0xF0, 0x7D, 0x48, 0x4D, 0x09, 0x02, 0x00, 0x40, 0x01, 0x40, 0xF7]);
    let mut events = Vec::new();
    let deadline = Instant::now() + Duration::from_secs(2);
    while events.len() < 3 && Instant::now() < deadline {
        run_loop_for(0.05);
        events.extend(midi_mouse::events());
    }
    assert_eq!(
        events,
        [
            MouseEvent::Motion { dx: -300, dy: 7 },
            MouseEvent::Button { button: 0, down: true },
            MouseEvent::Scroll { x: 0, y: 1 },
        ]
    );
    assert_eq!(midi_mouse::lost(), 2);
    assert!(midi_mouse::seen());
}
