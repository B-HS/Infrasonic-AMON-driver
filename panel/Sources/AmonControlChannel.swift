import Foundation

struct AmonSharedState {
    var magic: UInt32 = 0x414D4F4E
    var version: UInt32 = 1
    var volume: Float = 0.5
    var outputMute: UInt32 = 0
    var inputMute: UInt32 = 0
    var inputSource: UInt32 = 0
    var monitor: UInt32 = 0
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

final class AmonControlChannel {
    static let statePath = "/tmp/com.amon.hal.state"
    static let levelsPath = "/tmp/com.amon.hal.levels"
    static let magic: UInt32 = 0x414D4F4E
    static let version: UInt32 = 1

    private let queue = DispatchQueue(label: "com.amon.panel.channel")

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
}
