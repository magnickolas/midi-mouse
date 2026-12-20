// Turns a MIDI byte stream back into mouse events. No platform code. The protocol: docs/protocol.md.
// MIT License: see LICENSE.

/// One event of the MIDI mouse.
public enum MidiMouseEvent: Equatable, Sendable {
    /// Mouse counts, right and down positive.
    case motion(dx: Int, dy: Int)
    /// 0 left, 1 right, 2 middle, 3 back, 4 forward; higher numbers are extra buttons.
    case button(Int, down: Bool)
    /// Wheel detents: `x` right positive, `y` up positive.
    case scroll(x: Int, y: Int)
}

/// Reads events out of a MIDI byte stream, which may split or join messages anywhere. Other MIDI
/// traffic is skipped. Not thread-safe: one stream, one caller at a time.
public struct MidiMouseParser {
    private var message: [UInt8] = []
    private var inside = false
    private var nextSeq: UInt8?
    /// Messages the sequence numbers show as lost.
    public private(set) var lost = 0

    public init() { message.reserveCapacity(16) }

    /// The events in `bytes`, in order.
    public mutating func feed<Bytes: Sequence>(_ bytes: Bytes) -> [MidiMouseEvent] where Bytes.Element == UInt8 {
        var events: [MidiMouseEvent] = []
        for byte in bytes {
            switch byte {
            case 0xF0:
                inside = true
                message.removeAll(keepingCapacity: true)
            case 0xF7 where inside:
                inside = false
                if let event = decode() { events.append(event) }
            case 0xF8...0xFF:
                break // real-time bytes may sit inside any message
            case 0x80...0xFF:
                inside = false // another status byte ends an unfinished message
            default:
                if inside && message.count < 16 { message.append(byte) }
            }
        }
        return events
    }

    private mutating func decode() -> MidiMouseEvent? {
        let m = message
        guard m.count == 9, m[0] == 0x7D, m[1] == 0x48, m[2] == 0x4D else { return nil }
        let seq = m[3]
        if let expected = nextSeq { lost += Int((seq &- expected) & 0x7F) }
        nextSeq = (seq &+ 1) & 0x7F
        func value(_ lo: UInt8, _ hi: UInt8) -> Int { Int(lo) + (Int(hi) << 7) - 8192 }
        switch m[4] {
        case 0: return .motion(dx: value(m[5], m[6]), dy: value(m[7], m[8]))
        case 1: return .button(Int(m[5]), down: m[6] != 0)
        case 2: return .scroll(x: value(m[5], m[6]), y: value(m[7], m[8]))
        default: return nil // a later kind: ignored
        }
    }
}
