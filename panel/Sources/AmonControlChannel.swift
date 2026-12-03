import Foundation

struct AmonSharedState {
    var magic: UInt32 = 0x414D4F4E
    var version: UInt32 = 3
    var volumeLeft: Float = 1
    var volumeRight: Float = 1
    var inputGain: Float = 1
    var outputMute: UInt32 = 0
    var inputMute: UInt32 = 0
    var inputSource: UInt32 = 0
    var monitor: UInt32 = 0
    var link: UInt32 = 0
    var sequence: UInt32 = 0
}

struct AmonSharedLevels {
    var magic: UInt32 = 0
    var sequence: UInt32 = 0
    var inputLeft: Float = 0
    var inputRight: Float = 0
    var outputLeft: Float = 0
    var outputRight: Float = 0
}

private struct AmonSharedMIDIHeader {
    var magic: UInt32 = 0x414D4F4E
    var version: UInt32 = 1
    var sequence: UInt32 = 0
    var length: UInt32 = 0
}

private let midiPayloadBytes = 256
private let midiMessageBytes = 16 + midiPayloadBytes

final class AmonControlChannel {
    static let statePath = "/tmp/com.amon.hal.state"
    static let levelsPath = "/tmp/com.amon.hal.levels"
    static let midiInPath = "/tmp/com.amon.hal.midi.in"
    static let midiOutPath = "/tmp/com.amon.hal.midi.out"
    static let magic: UInt32 = 0x414D4F4E
    static let version: UInt32 = 3
    static let midiVersion: UInt32 = 1

    private let queue = DispatchQueue(label: "com.amon.panel.channel")
    private var midiOutSequence: UInt32 = UInt32.random(in: 1...UInt32.max)

    private static func readMIDIHeader(at path: String) -> AmonSharedMIDIHeader? {
        guard let data = try? Data(contentsOf: URL(fileURLWithPath: path)),
              data.count >= midiMessageBytes else {
            return nil
        }
        var header = AmonSharedMIDIHeader()
        _ = withUnsafeMutableBytes(of: &header) {
            data.copyBytes(to: $0, count: MemoryLayout<AmonSharedMIDIHeader>.size)
        }
        guard header.magic == Self.magic, header.version == Self.midiVersion else { return nil }
        return header
    }

    func currentMIDIInSequence() -> UInt32 {
        Self.readMIDIHeader(at: Self.midiInPath)?.sequence ?? 0
    }

    func loadState() -> AmonSharedState? {
        guard let data = try? Data(contentsOf: URL(fileURLWithPath: Self.statePath)),
              data.count >= MemoryLayout<AmonSharedState>.size else {
            return nil
        }
        var state = AmonSharedState()
        _ = withUnsafeMutableBytes(of: &state) { data.copyBytes(to: $0) }
        guard state.magic == Self.magic, state.version == Self.version else { return nil }
        return state
    }

    func saveState(_ state: AmonSharedState) {
        var copy = state
        let data = withUnsafeBytes(of: &copy) { Data($0) }
        queue.async {
            try? data.write(to: URL(fileURLWithPath: Self.statePath), options: .atomic)
        }
    }

    func loadLevels() -> AmonSharedLevels? {
        guard let data = try? Data(contentsOf: URL(fileURLWithPath: Self.levelsPath)),
              data.count >= MemoryLayout<AmonSharedLevels>.size else {
            return nil
        }
        var levels = AmonSharedLevels()
        _ = withUnsafeMutableBytes(of: &levels) { data.copyBytes(to: $0) }
        guard levels.magic == Self.magic else { return nil }
        return levels
    }

    func writeMIDIOut(_ bytes: [UInt8]) {
        guard !bytes.isEmpty else { return }
        let chunk = Array(bytes.prefix(midiPayloadBytes))
        queue.async {
            self.midiOutSequence &+= 1
            var header = AmonSharedMIDIHeader()
            header.sequence = self.midiOutSequence
            header.length = UInt32(chunk.count)
            var data = withUnsafeBytes(of: &header) { Data($0) }
            data.append(contentsOf: chunk)
            if data.count < midiMessageBytes {
                data.append(contentsOf: [UInt8](repeating: 0, count: midiMessageBytes - data.count))
            }
            try? data.write(to: URL(fileURLWithPath: Self.midiOutPath), options: .atomic)
        }
    }

    func loadMIDIIn(after sequence: UInt32) -> (sequence: UInt32, bytes: [UInt8])? {
        guard let data = try? Data(contentsOf: URL(fileURLWithPath: Self.midiInPath)),
              data.count >= midiMessageBytes else {
            return nil
        }
        var header = AmonSharedMIDIHeader()
        _ = withUnsafeMutableBytes(of: &header) {
            data.copyBytes(to: $0, count: MemoryLayout<AmonSharedMIDIHeader>.size)
        }
        guard header.magic == Self.magic,
              header.version == Self.midiVersion,
              header.length > 0,
              header.length <= UInt32(midiPayloadBytes),
              header.sequence != sequence else {
            return nil
        }
        let start = MemoryLayout<AmonSharedMIDIHeader>.size
        let end = start + Int(header.length)
        return (header.sequence, Array(data[start..<end]))
    }
}
