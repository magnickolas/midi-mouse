import XCTest
@testable import MidiMouse
#if canImport(CoreMIDI)
import CoreMIDI
#endif

final class MidiMouseParserTests: XCTestCase {
    func message(_ seq: UInt8, _ kind: UInt8, _ a: Int, _ b: Int) -> [UInt8] {
        let (a, b) = (a + 8192, b + 8192)
        return [0xF0, 0x7D, 0x48, 0x4D, seq, kind, UInt8(a & 0x7F), UInt8(a >> 7), UInt8(b & 0x7F), UInt8(b >> 7), 0xF7]
    }

    func testSplitAndJoinedPacketsKeepTheirOrder() {
        var stream = message(0, 0, -300, 7)
        stream += [0xF0, 0x7D, 0x48, 0x4D, 1, 1, 1, 1, 0, 0, 0xF7]
        stream += [0xF0, 0x7D, 0x48, 0x4D, 2, 1, 1, 0, 0, 0, 0xF7]
        stream += message(3, 2, 0, -2)
        var parser = MidiMouseParser()
        // In pieces that cut messages in two, with a real-time byte inside one.
        var events = parser.feed(stream[..<5])
        events += parser.feed([0xF8])
        events += parser.feed(stream[5..<30])
        events += parser.feed(stream[30...])
        XCTAssertEqual(events, [.motion(dx: -300, dy: 7), .button(1, down: true), .button(1, down: false), .scroll(x: 0, y: -2)])
        XCTAssertEqual(parser.lost, 0)
    }

    func testGapsCountAsLostAndOtherTrafficIsIgnored() {
        var parser = MidiMouseParser()
        var events = parser.feed(message(126, 0, 1, 1))
        events += parser.feed([0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7, 0x90, 60, 100]) // other SysEx, a note
        events += parser.feed(message(1, 0, 2, 2)) // 127 and 0 never arrive
        XCTAssertEqual(events.count, 2)
        XCTAssertEqual(parser.lost, 2)
    }

    func testCutShortTooLongAndUnknownKindsAreDropped() {
        var parser = MidiMouseParser()
        var events = parser.feed([0xF0, 0x7D, 0x48, 0x4D, 0, 0, 0x00,
                                  0xF0, 0x7D, 0x48, 0x4D, 1, 0, 0, 0x40, 0, 0x40, 0, 0xF7,
                                  0xF0, 0x7D, 0x48, 0x4D, 2, 9, 0, 0x40, 0, 0x40, 0xF7])
        events += parser.feed(message(3, 0, 5, -5))
        XCTAssertEqual(events, [.motion(dx: 5, dy: -5)])
    }

    func testTheProtocolsExamples() {
        var parser = MidiMouseParser()
        let events = parser.feed([0xF0, 0x7D, 0x48, 0x4D, 0x05, 0x00, 0x54, 0x3D, 0x07, 0x40, 0xF7,
                                  0xF0, 0x7D, 0x48, 0x4D, 0x7F, 0x01, 0x01, 0x01, 0x00, 0x00, 0xF7,
                                  0xF0, 0x7D, 0x48, 0x4D, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0xF7,
                                  0xF0, 0x7D, 0x48, 0x4D, 0x01, 0x02, 0x00, 0x40, 0x01, 0x40, 0xF7])
        XCTAssertEqual(events, [.motion(dx: -300, dy: 7), .button(1, down: true), .button(1, down: false), .scroll(x: 0, y: 1)])
        XCTAssertEqual(parser.lost, 121)
        var edges = MidiMouseParser()
        XCTAssertEqual(edges.feed([0xF0, 0x7D, 0x48, 0x4D, 0, 0, 0x7F, 0x3F, 0x01, 0x40, 0xF7,
                                   0xF0, 0x7D, 0x48, 0x4D, 1, 0, 0x00, 0x00, 0x7F, 0x7F, 0xF7]),
                       [.motion(dx: -1, dy: 1), .motion(dx: -8192, dy: 8191)])
    }
}

#if os(macOS)
/// The listener through CoreMIDI itself: a virtual source that appears after listening starts, as an
/// adapter plugged in later would.
final class MidiMouseListenerTests: XCTestCase {
    func testAVirtualSourceIsPickedUpAndDecoded() throws {
        let got = Box()
        let listener = MidiMouseListener(name: "listener test") { event in got.append(event) }
        try listener.start()

        var client = MIDIClientRef(), source = MIDIEndpointRef()
        XCTAssertEqual(MIDIClientCreate("sender" as CFString, nil, nil, &client), noErr)
        XCTAssertEqual(MIDISourceCreate(client, "Fake MIDI mouse" as CFString, &source), noErr)
        RunLoop.current.run(until: Date().addingTimeInterval(0.5))

        let down: [UInt8] = [0xF0, 0x7D, 0x48, 0x4D, 0x08, 0x01, 0x00, 0x01, 0x00, 0x00, 0xF7]
        for bytes in [[0xF0, 0x7D, 0x48, 0x4D, 0x05, 0x00, 0x54, 0x3D, 0x07, 0x40, 0xF7],
                      [0x90, 60, 100], Array(down[..<6]), Array(down[6...]),
                      [0xF0, 0x7D, 0x48, 0x4D, 0x09, 0x02, 0x00, 0x40, 0x01, 0x40, 0xF7]] as [[UInt8]] {
            send(source, bytes)
        }
        let deadline = Date().addingTimeInterval(2)
        while got.events.count < 3 && Date() < deadline {
            RunLoop.current.run(until: Date().addingTimeInterval(0.05))
        }
        XCTAssertEqual(got.events, [.motion(dx: -300, dy: 7), .button(0, down: true), .scroll(x: 0, y: 1)])
        XCTAssertEqual(listener.lost, 2)
        XCTAssertTrue(listener.seen)
        MIDIEndpointDispose(source)
        MIDIClientDispose(client)
    }

    private func send(_ source: MIDIEndpointRef, _ bytes: [UInt8]) {
        var buffer = [UInt8](repeating: 0, count: 256)
        buffer.withUnsafeMutableBytes { raw in
            let list = raw.baseAddress!.assumingMemoryBound(to: MIDIPacketList.self)
            let packet = MIDIPacketListInit(list)
            _ = MIDIPacketListAdd(list, 256, packet, 0, bytes.count, bytes)
            MIDIReceived(source, list)
        }
    }

    private final class Box: @unchecked Sendable {
        private let lock = NSLock()
        private var list: [MidiMouseEvent] = []
        func append(_ event: MidiMouseEvent) { lock.lock(); list.append(event); lock.unlock() }
        var events: [MidiMouseEvent] { lock.lock(); defer { lock.unlock() }; return list }
    }
}
#endif
