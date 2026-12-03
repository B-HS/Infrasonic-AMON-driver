import SwiftUI
import Combine
import CoreAudio

@MainActor
final class PanelModel: ObservableObject {
    @Published var volume: Double = 0.5
    @Published var inputSource: Int = 0
    @Published var inputMute = false
    @Published var outputMute = false
    @Published var monitor = false
    @Published var link = true
    @Published var connected = false
    @Published var sampleRate: Double?
    @Published var inputLevels: (Float, Float) = (0, 0)
    @Published var outputLevels: (Float, Float) = (0, 0)

    private let channel = AmonControlChannel()
    private var state = AmonSharedState()
    private var timer: Timer?
    private var tick = 0

    init() {
        if let saved = channel.loadState() {
            state = saved
            volume = Double(saved.volume)
            inputSource = Int(saved.inputSource)
            inputMute = saved.inputMute != 0
            outputMute = saved.outputMute != 0
            monitor = saved.monitor != 0
        } else {
            state.sequence = 1
            channel.saveState(state)
        }
        refreshDevice()
        timer = Timer.scheduledTimer(withTimeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.onTick() }
        }
        if let timer {
            RunLoop.main.add(timer, forMode: .common)
        }
    }

    deinit {
        timer?.invalidate()
    }

    func setInputSource(_ source: Int) {
        inputSource = source
        push()
    }

    func toggleInputMute() {
        inputMute.toggle()
        push()
    }

    func toggleOutputMute() {
        outputMute.toggle()
        push()
    }

    func toggleMonitor() {
        monitor.toggle()
        push()
    }

    func setVolume(_ value: Double) {
        volume = min(max(value, 0), 1)
        push()
    }

    private func push() {
        state.volume = Float(volume)
        state.inputSource = UInt32(inputSource)
        state.inputMute = inputMute ? 1 : 0
        state.outputMute = outputMute ? 1 : 0
        state.monitor = monitor ? 1 : 0
        state.sequence &+= 1
        channel.saveState(state)
    }

    private func onTick() {
        if let levels = channel.loadLevels() {
            inputLevels = (levels.inputLeft, levels.inputRight)
            outputLevels = (levels.outputLeft, levels.outputRight)
        }
        tick += 1
        if tick % 60 == 0 {
            refreshDevice()
        }
    }

    private func refreshDevice() {
        guard let device = AmonAudioDevice.find() else {
            connected = false
            sampleRate = nil
            return
        }
        connected = true
        sampleRate = AmonAudioDevice.sampleRate(of: device)
    }

    var sampleRateText: String {
        guard let sampleRate else { return "—" }
        return String(format: "%.1f kHz", sampleRate / 1000.0)
    }
}

struct ContentView: View {
    @StateObject private var model = PanelModel()

    private let accent = Color(red: 0.96, green: 0.66, blue: 0.28)
    private let panel = Color(red: 0.12, green: 0.12, blue: 0.14)
    private let panelLight = Color(red: 0.17, green: 0.17, blue: 0.19)

    var body: some View {
        VStack(spacing: 14) {
            header
            inputSection
            outputSection
            monitorSection
            levelSection
            footer
        }
        .padding(20)
        .background(
            LinearGradient(colors: [Color(red: 0.07, green: 0.07, blue: 0.08),
                                    Color(red: 0.04, green: 0.04, blue: 0.05)],
                           startPoint: .topLeading,
                           endPoint: .bottomTrailing)
        )
        .preferredColorScheme(.dark)
    }

    private var header: some View {
        HStack(alignment: .firstTextBaseline) {
            VStack(alignment: .leading, spacing: 2) {
                Text("INFRASONIC")
                    .font(.system(size: 11, weight: .semibold, design: .rounded))
                    .foregroundStyle(.secondary)
                    .tracking(3)
                Text("AMON")
                    .font(.system(size: 34, weight: .light, design: .rounded))
                    .foregroundStyle(.white)
                    .tracking(6)
            }
            Spacer()
            VStack(alignment: .trailing, spacing: 4) {
                HStack(spacing: 6) {
                    Circle()
                        .fill(model.connected ? Color.green : Color.red)
                        .frame(width: 8, height: 8)
                    Text(model.connected ? "CONNECTED" : "NOT FOUND")
                        .font(.system(size: 10, weight: .semibold, design: .rounded))
                        .foregroundStyle(.secondary)
                        .tracking(1)
                }
                Text(model.sampleRateText)
                    .font(.system(size: 10, design: .monospaced))
                    .foregroundStyle(.secondary)
            }
        }
    }

    private var inputSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            sectionTitle("INPUT")
            HStack(spacing: 8) {
                sourceButton("LINE", tag: 0)
                sourceButton("MIC", tag: 1)
                Spacer()
                toggleButton(model.inputMute ? "MUTED" : "MUTE", active: model.inputMute) {
                    model.toggleInputMute()
                }
            }
        }
        .padding(14)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    private var outputSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                sectionTitle("OUTPUT")
                Spacer()
                Text(String(format: "%d%%", Int(model.volume * 100)))
                    .font(.system(size: 12, weight: .semibold, design: .monospaced))
                    .foregroundStyle(accent)
            }
            HStack(spacing: 12) {
                Slider(value: Binding(get: { model.volume },
                                      set: { model.setVolume($0) }), in: 0...1)
                    .tint(accent)
                toggleButton(model.outputMute ? "MUTED" : "MUTE", active: model.outputMute) {
                    model.toggleOutputMute()
                }
            }
        }
        .padding(14)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    private var monitorSection: some View {
        HStack(spacing: 8) {
            toggleButton(model.monitor ? "MONITOR ON" : "MONITOR", active: model.monitor) {
                model.toggleMonitor()
            }
            toggleButton(model.link ? "LINK ON" : "LINK", active: model.link) {
                model.link.toggle()
            }
            Spacer()
            Text("DIRECT HARDWARE MONITORING")
                .font(.system(size: 9, weight: .medium, design: .rounded))
                .foregroundStyle(.secondary)
                .tracking(1)
        }
        .padding(12)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    private var levelSection: some View {
        VStack(alignment: .leading, spacing: 8) {
            sectionTitle("LEVELS")
            levelRow("IN L", value: model.inputLevels.0)
            levelRow("IN R", value: model.inputLevels.1)
            levelRow("OUT L", value: model.outputLevels.0)
            levelRow("OUT R", value: model.outputLevels.1)
        }
        .padding(14)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    private var footer: some View {
        HStack {
            Text("AmonHAL 0.1")
                .font(.system(size: 9, design: .monospaced))
                .foregroundStyle(.secondary)
            Spacer()
            Text("24-bit / 44.1–96 kHz")
                .font(.system(size: 9, design: .monospaced))
                .foregroundStyle(.secondary)
        }
    }

    private func sectionTitle(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 10, weight: .bold, design: .rounded))
            .foregroundStyle(.secondary)
            .tracking(2)
    }

    private func sourceButton(_ title: String, tag: Int) -> some View {
        Button {
            model.setInputSource(tag)
        } label: {
            Text(title)
                .font(.system(size: 12, weight: .semibold, design: .rounded))
                .frame(width: 74, height: 30)
                .background(model.inputSource == tag ? accent : panelLight)
                .foregroundStyle(model.inputSource == tag ? Color.black : Color.white.opacity(0.8))
                .clipShape(RoundedRectangle(cornerRadius: 8))
        }
        .buttonStyle(.plain)
    }

    private func toggleButton(_ title: String, active: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Text(title)
                .font(.system(size: 11, weight: .semibold, design: .rounded))
                .padding(.horizontal, 12)
                .frame(height: 30)
                .background(active ? accent.opacity(0.9) : panelLight)
                .foregroundStyle(active ? Color.black : Color.white.opacity(0.75))
                .clipShape(RoundedRectangle(cornerRadius: 8))
        }
        .buttonStyle(.plain)
    }

    private func levelRow(_ label: String, value: Float) -> some View {
        HStack(spacing: 8) {
            Text(label)
                .font(.system(size: 9, weight: .semibold, design: .monospaced))
                .foregroundStyle(.secondary)
                .frame(width: 38, alignment: .leading)
            GeometryReader { proxy in
                ZStack(alignment: .leading) {
                    RoundedRectangle(cornerRadius: 3)
                        .fill(Color.white.opacity(0.06))
                    RoundedRectangle(cornerRadius: 3)
                        .fill(
                            LinearGradient(colors: [Color.green.opacity(0.9),
                                                    Color.yellow.opacity(0.95),
                                                    Color.red.opacity(0.95)],
                                           startPoint: .leading,
                                           endPoint: .trailing)
                        )
                        .frame(width: proxy.size.width * CGFloat(min(max(value, 0), 1)))
                }
                .frame(height: 8)
            }
            .frame(height: 8)
        }
    }
}
