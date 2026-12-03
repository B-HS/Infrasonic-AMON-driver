import CoreMIDI
import Foundation

final class AmonMIDIManager {
    private let channel = AmonControlChannel()
    private let lock = NSLock()
    private var pending: [UInt8] = []
    private var lastInSequence: UInt32 = 0

    private var client = MIDIClientRef()
    private var source = MIDIEndpointRef()
    private var destination = MIDIEndpointRef()
    private var flushTimer: Timer?
    private var pollTimer: Timer?
    private(set) var isRunning = false
    var onStatus: ((Bool, String?) -> Void)?

    func start() {
        guard !isRunning else { return }
        let clientStatus = MIDIClientCreate("AmonPanel" as CFString, nil, nil, &client)
        guard clientStatus == noErr else {
            onStatus?(false, "MIDIClientCreate \(clientStatus)")
            return
        }

        let destinationStatus = MIDIDestinationCreateWithBlock(
            client, "AMON MIDI In" as CFString, &destination
        ) { [weak self] packetList, _ in
            self?.enqueue(packetList)
        }
        guard destinationStatus == noErr else {
            MIDIClientDispose(client)
            client = 0
            onStatus?(false, "MIDIDestinationCreate \(destinationStatus)")
            return
        }

        let sourceStatus = MIDISourceCreateWithProtocol(
            client, "AMON MIDI Out" as CFString, ._1_0, &source
        )
        guard sourceStatus == noErr else {
            MIDIEndpointDispose(destination)
            destination = 0
            MIDIClientDispose(client)
            client = 0
            onStatus?(false, "MIDISourceCreate \(sourceStatus)")
            return
        }

        isRunning = true
        lastInSequence = channel.currentMIDIInSequence()
        onStatus?(true, nil)

        let flush = Timer(timeInterval: 1.0 / 60.0, repeats: true) { [weak self] _ in
            self?.flush()
        }
        let poll = Timer(timeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            self?.poll()
        }
        RunLoop.main.add(flush, forMode: .common)
        RunLoop.main.add(poll, forMode: .common)
        flushTimer = flush
        pollTimer = poll
    }

    func stop() {
        guard isRunning else { return }
        flushTimer?.invalidate()
        pollTimer?.invalidate()
        flushTimer = nil
        pollTimer = nil
        if source != 0 {
            MIDIEndpointDispose(source)
            source = 0
        }
        if destination != 0 {
            MIDIEndpointDispose(destination)
            destination = 0
        }
        if client != 0 {
            MIDIClientDispose(client)
            client = 0
        }
        isRunning = false
        lock.lock()
        pending.removeAll()
        lock.unlock()
    }

    private func enqueue(_ packetList: UnsafePointer<MIDIPacketList>) {
        var bytes: [UInt8] = []
        let count = packetList.pointee.numPackets
        let offset = MemoryLayout<MIDIPacketList>.offset(of: \MIDIPacketList.packet) ?? 4
        var packet = UnsafeMutableRawPointer(mutating: packetList)
            .advanced(by: offset)
            .assumingMemoryBound(to: MIDIPacket.self)
        for _ in 0..<count {
            let length = Int(packet.pointee.length)
            let data = withUnsafeBytes(of: packet.pointee.data) { raw in
                Array(raw.prefix(length))
            }
            bytes.append(contentsOf: data)
            packet = MIDIPacketNext(packet)
        }
        lock.lock()
        pending.append(contentsOf: bytes)
        if pending.count > 4096 {
            pending.removeFirst(pending.count - 4096)
        }
        lock.unlock()
    }

    private func flush() {
        lock.lock()
        let count = min(pending.count, 256)
        let bytes = Array(pending.prefix(count))
        if count > 0 {
            pending.removeFirst(count)
        }
        lock.unlock()
        if !bytes.isEmpty {
            channel.writeMIDIOut(bytes)
        }
    }

    private func poll() {
        guard let message = channel.loadMIDIIn(after: lastInSequence) else { return }
        lastInSequence = message.sequence
        guard !message.bytes.isEmpty else { return }
        var list = MIDIPacketList()
        var packet = MIDIPacketListInit(&list)
        packet = MIDIPacketListAdd(&list, MemoryLayout<MIDIPacketList>.size, packet, 0,
                                   message.bytes.count, message.bytes)
        MIDIReceived(source, &list)
    }
}
