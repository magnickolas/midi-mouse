// Listens to every CoreMIDI source and hands over MIDI mouse events. MIT License: see LICENSE.
#if canImport(CoreMIDI)
import CoreMIDI
import Foundation

/// Listens to every MIDI source, now and plugged in later, and calls `onEvent` for each mouse event.
///
/// ```swift
/// let mouse = MidiMouseListener { event in
///     // CoreMIDI's thread: hand the event to your game thread
/// }
/// try mouse.start()  // on the main thread, which hears about adapters coming and going
/// ```
public final class MidiMouseListener: @unchecked Sendable {
    public typealias Handler = (MidiMouseEvent) -> Void

    private let name: String
    private let onEvent: Handler
    private let lock = NSLock()
    private var parser = MidiMouseParser()
    private var seenEvents = false
    private var client = MIDIClientRef()
    private var port = MIDIPortRef()
    private var connected: Set<MIDIEndpointRef> = []

    /// - Parameters:
    ///   - name: the MIDI client's name, as other MIDI apps see it.
    ///   - onEvent: called once per event, in order, on CoreMIDI's own thread.
    public init(name: String = "MIDI mouse", onEvent: @escaping Handler) {
        self.name = name
        self.onEvent = onEvent
    }

    /// Messages the sequence numbers show as lost.
    public var lost: Int { locked { parser.lost } }

    /// Whether any mouse event has arrived.
    public var seen: Bool { locked { seenEvents } }

    /// Starts listening. A second call does nothing.
    public func start() throws {
        guard port == 0 else { return }
        var status = MIDIClientCreateWithBlock(name as CFString, &client) { [weak self] message in
            switch message.pointee.messageID {
            case .msgObjectRemoved:
                let removed = UnsafeRawPointer(message)
                    .assumingMemoryBound(to: MIDIObjectAddRemoveNotification.self).pointee
                self?.connected.remove(removed.child)
            case .msgSetupChanged, .msgObjectAdded:
                self?.connectSources()
            default:
                break
            }
        }
        if status == noErr {
            // MIDI 1.0 as Universal MIDI Packets: System Exclusive arrives in 7-bit SysEx packets.
            status = MIDIInputPortCreateWithProtocol(client, name as CFString, ._1_0, &port) { [weak self] list, _ in
                self?.receive(list)
            }
        }
        guard status == noErr else {
            port = 0
            throw NSError(domain: NSOSStatusErrorDomain, code: Int(status))
        }
        connectSources()
    }

    /// Connects every source not connected yet.
    private func connectSources() {
        for index in 0..<MIDIGetNumberOfSources() {
            let source = MIDIGetSource(index)
            if source != 0, !connected.contains(source), MIDIPortConnectSource(port, source, nil) == noErr {
                connected.insert(source)
            }
        }
    }

    /// Words per Universal MIDI Packet message, by its type (the top four bits).
    private static let wordsByType: [Int] = [1, 1, 1, 2, 2, 4, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4]

    /// Rebuilds the plain MIDI 1.0 SysEx bytes (F0 ... F7) out of the packets' 7-bit SysEx messages
    /// and feeds them to the parser. Everything else is skipped.
    private func receive(_ list: UnsafePointer<MIDIEventList>) {
        var bytes: [UInt8] = []
        let wordsOffset = MemoryLayout<MIDIEventPacket>.offset(of: \MIDIEventPacket.words)!
        for packet in list.unsafeSequence() {
            let count = Int(packet.pointee.wordCount)
            let words = (UnsafeRawPointer(packet) + wordsOffset).assumingMemoryBound(to: UInt32.self)
            var i = 0
            while i < count {
                let word = words[i]
                let type = Int(word >> 28)
                if type == 3, i + 1 < count {
                    let status = (word >> 20) & 0xF // 0 whole, 1 start, 2 continue, 3 end
                    let length = min(Int((word >> 16) & 0xF), 6)
                    let data = [UInt8((word >> 8) & 0x7F), UInt8(word & 0x7F),
                                UInt8(words[i + 1] >> 24 & 0x7F), UInt8(words[i + 1] >> 16 & 0x7F),
                                UInt8(words[i + 1] >> 8 & 0x7F), UInt8(words[i + 1] & 0x7F)]
                    if status == 0 || status == 1 { bytes.append(0xF0) }
                    bytes.append(contentsOf: data[0..<length])
                    if status == 0 || status == 3 { bytes.append(0xF7) }
                }
                i += Self.wordsByType[type]
            }
        }
        guard !bytes.isEmpty else { return }
        let events: [MidiMouseEvent] = locked {
            let events = parser.feed(bytes)
            if !events.isEmpty { seenEvents = true }
            return events
        }
        events.forEach(onEvent)
    }

    private func locked<T>(_ body: () -> T) -> T {
        lock.lock()
        defer { lock.unlock() }
        return body()
    }

    deinit {
        if port != 0 { MIDIPortDispose(port) }
        if client != 0 { MIDIClientDispose(client) }
    }
}
#endif
