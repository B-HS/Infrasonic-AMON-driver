import SwiftUI
import AppKit
import Combine
import CoreAudio

private let accent = Color(red: 0.96, green: 0.67, blue: 0.28)
private let panel = Color(red: 0.105, green: 0.108, blue: 0.125)
private let panelLight = Color(red: 0.17, green: 0.175, blue: 0.20)
private let trackColor = Color.white.opacity(0.07)

private func faderDB(_ raw: Double) -> Double {
    (raw - 255.0) * 0.5
}

private func faderGain(_ raw: Double) -> Float {
    Float(pow(10.0, faderDB(raw) / 20.0))
}

private func levelDB(_ value: Float) -> String {
    let db = 20.0 * log10(max(Double(value), 0.00001))
    return String(format: "%.0f", db)
}

@MainActor
final class PanelModel: ObservableObject {
    @Published var volumeLeft: Double = 255
    @Published var volumeRight: Double = 255
    @Published var inputGain: Double = 255
    @Published var link = true
    @Published var inputMute = false
    @Published var outputMute = false
    @Published var monitor = false
    @Published var inputSource = 0
    @Published var connected = false
    @Published var sampleRate: Double = 48000
    @Published var bufferFrames: UInt32 = 512
    @Published var inputLevels: (Float, Float) = (0, 0)
    @Published var outputLevels: (Float, Float) = (0, 0)
    @Published var midiReady = false
    @Published var midiStatus: String?
    @Published var ioStatus: String?
    @Published var alwaysOnTop = false

    private let channel = AmonControlChannel()
    private let midi = AmonMIDIManager()
    private var state = AmonSharedState()
    private var timer: Timer?
    private var tick = 0
    private var keepAlive: AudioDeviceIOProcID?
    private var keepAliveDevice: AudioDeviceID?
    private var lastIOAttempt = Date.distantPast
    private var defaults = UserDefaults.standard
    private lazy var legacyDefaults = UserDefaults(suiteName: "com.yourcompany.AmonPanel")

    init() {
        loadDefaults()
        state.sequence = 1
        push()
        midi.onStatus = { [weak self] ready, message in
            Task { @MainActor in
                self?.midiReady = ready
                self?.midiStatus = message
            }
        }
        midi.start()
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
        if let device = keepAliveDevice {
            AmonAudioDevice.stop(device, keepAlive)
        }
        midi.stop()
    }

    private func loadDefaults() {
        volumeLeft = Double(storedObject("KeyVolume0") as? Int ?? 255)
        volumeRight = Double(storedObject("KeyVolume1") as? Int ?? 255)
        inputGain = Double(storedObject("keyInputGain") as? Int ?? 255)
        link = boolValue("keyLink", fallback: true)
        inputMute = boolValue("keyMute0", fallback: false)
        outputMute = boolValue("keyMute1", fallback: false)
        monitor = boolValue("keyMonitor", fallback: false)
        inputSource = storedObject("keyInputSource") as? Int ?? 0
        alwaysOnTop = storedObject("keyAlwaysOnTop") as? Bool ?? false
        sampleRate = storedObject("keySampleRate") as? Double ?? 48000
        bufferFrames = UInt32(storedObject("keyBufferFrames") as? Int ?? 512)
        if inputSource < 0 || inputSource > 2 { inputSource = 0 }
    }

    private func storedObject(_ key: String) -> Any? {
        if let value = defaults.object(forKey: key) { return value }
        return legacyDefaults?.object(forKey: key)
    }

    private func boolValue(_ key: String, fallback: Bool) -> Bool {
        if let value = storedObject(key) as? Bool { return value }
        if let value = storedObject(key) as? Int { return value != 0 }
        return fallback
    }

    func saveNow() {
        persist()
        push()
    }

    func setVolumeLeft(_ value: Double) {
        volumeLeft = clampFader(value)
        if link { volumeRight = volumeLeft }
        push()
    }

    func setVolumeRight(_ value: Double) {
        volumeRight = clampFader(value)
        if link { volumeLeft = volumeRight }
        push()
    }

    func setInputGain(_ value: Double) {
        inputGain = min(max(value, 0), 255)
        push()
    }

    func toggleLink() {
        link.toggle()
        push()
    }

    func setInputSource(_ source: Int) {
        guard source >= 0 && source <= 2 else { return }
        inputSource = source
        push()
    }

    func toggleInputMute() {
        inputMute.toggle()
        if inputMute {
            monitor = false
        }
        push()
    }

    func toggleOutputMute() {
        outputMute.toggle()
        push()
    }

    func toggleMonitor() {
        guard !inputMute else { return }
        monitor.toggle()
        push()
    }

    func restoreDefaults() {
        volumeLeft = 255
        volumeRight = 255
        inputGain = 255
        link = true
        inputMute = false
        outputMute = false
        monitor = false
        inputSource = 0
        push()
    }

    func setSampleRate(_ rate: Double) {
        guard connected else { return }
        guard let device = AmonAudioDevice.find() else { return }
        guard abs(rate - sampleRate) > 0.5 else { return }
        stopKeepAlive()
        let status = AmonAudioDevice.setSampleRate(rate, on: device)
        guard status == noErr else {
            ioStatus = "sample rate failed (\(status))"
            return
        }
        sampleRate = rate
        defaults.set(rate, forKey: "keySampleRate")
        ioStatus = nil
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.45) { [weak self] in
            guard let self else { return }
            self.refreshDevice()
            self.startKeepAliveIfNeeded()
        }
    }

    func setAlwaysOnTop(_ enabled: Bool) {
        alwaysOnTop = enabled
        defaults.set(enabled, forKey: "keyAlwaysOnTop")
        applyWindowLevel()
    }

    func applyWindowLevel() {
        guard let window = NSApp.windows.first(where: { $0.isVisible }) else { return }
        window.level = alwaysOnTop ? .floating : .normal
    }

    var sampleRateText: String {
        String(format: "%.1f kHz", sampleRate / 1000.0)
    }

    var bufferText: String {
        "\(bufferFrames) frames"
    }

    var sourceName: String {
        switch inputSource {
        case 1: return "MIC"
        case 2: return "AUX"
        default: return "LINE"
        }
    }

    var volumeLeftDB: String { String(format: "%.1f", faderDB(volumeLeft)) }
    var volumeRightDB: String { String(format: "%.1f", faderDB(volumeRight)) }
    var inputGainDB: String { String(format: "%.1f", faderDB(inputGain)) }

    var sampleRateOptions: [Double] {
        var values: [Double] = [44100, 48000, 88200, 96000]
        if !values.contains(where: { abs($0 - sampleRate) < 0.5 }) {
            values.append(sampleRate)
            values.sort()
        }
        return values
    }

    private func clampFader(_ value: Double) -> Double {
        min(max(value, 127), 255)
    }

    private func push() {
        state.volumeLeft = faderGain(volumeLeft)
        state.volumeRight = faderGain(volumeRight)
        state.inputGain = faderGain(inputGain)
        state.outputMute = outputMute ? 1 : 0
        state.inputMute = inputMute ? 1 : 0
        state.inputSource = UInt32(inputSource)
        state.monitor = monitor ? 1 : 0
        state.link = link ? 1 : 0
        state.sequence &+= 1
        channel.saveState(state)
        persist()
    }

    private func persist() {
        defaults.set(Int(volumeLeft.rounded()), forKey: "KeyVolume0")
        defaults.set(Int(volumeRight.rounded()), forKey: "KeyVolume1")
        defaults.set(Int(inputGain.rounded()), forKey: "keyInputGain")
        defaults.set(link ? 1 : 0, forKey: "keyLink")
        defaults.set(inputMute ? 1 : 0, forKey: "keyMute0")
        defaults.set(outputMute ? 1 : 0, forKey: "keyMute1")
        defaults.set(monitor ? 1 : 0, forKey: "keyMonitor")
        defaults.set(inputSource, forKey: "keyInputSource")
        defaults.set(alwaysOnTop, forKey: "keyAlwaysOnTop")
        defaults.set(Int(bufferFrames), forKey: "keyBufferFrames")
    }

    private func onTick() {
        if let levels = channel.loadLevels() {
            inputLevels = (levels.inputLeft, levels.inputRight)
            outputLevels = (levels.outputLeft, levels.outputRight)
        }
        tick += 1
        if tick % 30 == 0 {
            refreshDevice()
            if connected {
                if let rate = AmonAudioDevice.sampleRate(of: keepAliveDevice ?? 0) {
                    if abs(rate - sampleRate) > 0.5 { sampleRate = rate }
                }
                if let device = keepAliveDevice,
                   let frames = AmonAudioDevice.bufferFrameSize(of: device) {
                    bufferFrames = frames
                }
            }
        }
    }

    private func refreshDevice() {
        guard let device = AmonAudioDevice.find() else {
            if connected {
                saveNow()
            }
            connected = false
            stopKeepAlive()
            ioStatus = nil
            return
        }
        connected = true
        if let rate = AmonAudioDevice.sampleRate(of: device) {
            sampleRate = rate
        }
        if let frames = AmonAudioDevice.bufferFrameSize(of: device) {
            bufferFrames = frames
        }
        if keepAliveDevice != device {
            stopKeepAlive()
        }
        startKeepAliveIfNeeded()
    }

    private func startKeepAliveIfNeeded() {
        guard connected else { return }
        if keepAlive != nil { return }
        guard Date().timeIntervalSince(lastIOAttempt) > 2 else { return }
        lastIOAttempt = Date()
        guard let device = AmonAudioDevice.find() else { return }
        if let proc = AmonAudioDevice.start(device) {
            keepAlive = proc
            keepAliveDevice = device
            ioStatus = nil
        } else {
            ioStatus = "audio IO start failed"
        }
    }

    private func stopKeepAlive() {
        if let device = keepAliveDevice {
            AmonAudioDevice.stop(device, keepAlive)
        }
        keepAlive = nil
        keepAliveDevice = nil
    }
}

struct ContentView: View {
    @StateObject private var model = PanelModel()

    var body: some View {
        VStack(spacing: 12) {
            header
            HStack(alignment: .top, spacing: 12) {
                inputCard
                outputCard
            }
            .frame(height: 410)
            monitorCard
            advancedCard
            footer
        }
        .padding(18)
        .frame(minWidth: 640, minHeight: 700)
        .background(
            LinearGradient(colors: [Color(red: 0.07, green: 0.07, blue: 0.085),
                                    Color(red: 0.035, green: 0.035, blue: 0.045)],
                           startPoint: .topLeading,
                           endPoint: .bottomTrailing)
        )
        .preferredColorScheme(.dark)
        .onAppear { model.applyWindowLevel() }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
            model.saveNow()
        }
    }

    private var header: some View {
        HStack(alignment: .center) {
            VStack(alignment: .leading, spacing: 1) {
                Text("INFRASONIC")
                    .font(.system(size: 10, weight: .semibold, design: .rounded))
                    .foregroundStyle(.secondary)
                    .tracking(3)
                Text("AMON")
                    .font(.system(size: 32, weight: .light, design: .rounded))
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
                Text("\(model.sampleRateText)  ·  \(model.bufferText)")
                    .font(.system(size: 10, design: .monospaced))
                    .foregroundStyle(.secondary)
            }
        }
    }

    private var inputCard: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                sectionTitle("INPUT")
                Spacer()
                Text(model.sourceName)
                    .font(.system(size: 9, weight: .semibold, design: .monospaced))
                    .foregroundStyle(accent)
            }
            HStack(spacing: 6) {
                sourceButton("LINE", tag: 0)
                sourceButton("MIC", tag: 1)
                sourceButton("AUX", tag: 2)
            }
            HStack(spacing: 8) {
                toggleButton(model.inputMute ? "INPUT MUTED" : "INPUT MUTE", active: model.inputMute) {
                    model.toggleInputMute()
                }
                Spacer()
                Text(model.inputGainDB + " dB")
                    .font(.system(size: 10, weight: .semibold, design: .monospaced))
                    .foregroundStyle(.secondary)
            }
            VStack(alignment: .leading, spacing: 4) {
                HStack {
                    Text("INPUT GAIN")
                        .font(.system(size: 9, weight: .semibold, design: .rounded))
                        .foregroundStyle(.secondary)
                        .tracking(1)
                    Spacer()
                    Text("ADC 0x0E/0x0F")
                        .font(.system(size: 8, design: .monospaced))
                        .foregroundStyle(.secondary)
                }
                Slider(value: Binding(get: { model.inputGain },
                                      set: { model.setInputGain($0) }), in: 0...255)
                    .tint(accent)
            }
            meterPair(title: "IN", levels: model.inputLevels)
            Spacer(minLength: 0)
            Divider().overlay(Color.white.opacity(0.06))
            HStack(spacing: 10) {
                codecChip("MUX", "0x15")
                codecChip("GAIN", "0x0E/0x0F")
                codecChip("MUTE", "0x100")
                Spacer()
            }
        }
        .padding(14)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
        .disabled(!model.connected)
        .opacity(model.connected ? 1 : 0.55)
    }

    private var outputCard: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                sectionTitle("OUTPUT")
                Spacer()
                toggleButton(model.outputMute ? "MUTED" : "MUTE", active: model.outputMute) {
                    model.toggleOutputMute()
                }
            }
            HStack(alignment: .top, spacing: 18) {
                faderColumn(title: "L", value: Binding(get: { model.volumeLeft },
                                                       set: { model.setVolumeLeft($0) }),
                            readout: model.volumeLeftDB)
                faderColumn(title: "R", value: Binding(get: { model.volumeRight },
                                                       set: { model.setVolumeRight($0) }),
                            readout: model.volumeRightDB)
                VStack(alignment: .leading, spacing: 12) {
                    toggleButton(model.link ? "LINK ON" : "LINK", active: model.link) {
                        model.toggleLink()
                    }
                    VStack(alignment: .leading, spacing: 6) {
                        Text("DAC")
                            .font(.system(size: 9, weight: .semibold, design: .rounded))
                            .foregroundStyle(.secondary)
                            .tracking(1)
                        Text("0x03 / 0x04")
                            .font(.system(size: 9, design: .monospaced))
                            .foregroundStyle(.secondary)
                    }
                    Spacer(minLength: 0)
                    meterPair(title: "OUT", levels: model.outputLevels)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .padding(14)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
        .disabled(!model.connected)
        .opacity(model.connected ? 1 : 0.55)
    }

    private var monitorCard: some View {
        HStack(spacing: 10) {
            toggleButton(model.monitor ? "MONITOR ON" : "MONITOR", active: model.monitor) {
                model.toggleMonitor()
            }
            Text(model.inputMute ? "monitor is disabled while input is muted" : "direct hardware monitoring")
                .font(.system(size: 9, weight: .medium, design: .rounded))
                .foregroundStyle(.secondary)
            Spacer()
            Text(model.link ? "LINKED" : "UNLINKED")
                .font(.system(size: 9, weight: .semibold, design: .monospaced))
                .foregroundStyle(model.link ? accent : .secondary)
        }
        .padding(12)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
        .disabled(!model.connected)
        .opacity(model.connected ? 1 : 0.55)
    }

    private var advancedCard: some View {
        VStack(alignment: .leading, spacing: 10) {
            sectionTitle("DEVICE")
            HStack(spacing: 14) {
                VStack(alignment: .leading, spacing: 4) {
                    fieldLabel("SAMPLE RATE")
                    Picker("", selection: Binding(get: { model.sampleRate },
                                                  set: { model.setSampleRate($0) })) {
                        ForEach(model.sampleRateOptions, id: \.self) { rate in
                            Text(rateLabel(rate)).tag(rate)
                        }
                    }
                    .labelsHidden()
                    .pickerStyle(.menu)
                    .frame(width: 118)
                    .disabled(!model.connected)
                }
                VStack(alignment: .leading, spacing: 4) {
                    fieldLabel("BUFFER (HOST)")
                    Text(model.bufferText)
                        .font(.system(size: 10, design: .monospaced))
                        .foregroundStyle(.secondary)
                        .frame(height: 24, alignment: .center)
                }
                VStack(alignment: .leading, spacing: 4) {
                    fieldLabel("MIDI")
                    HStack(spacing: 5) {
                        Circle()
                            .fill(model.midiReady ? Color.green : Color.orange)
                            .frame(width: 6, height: 6)
                        Text(model.midiReady ? "READY" : (model.midiStatus ?? "OFF"))
                            .font(.system(size: 9, weight: .semibold, design: .monospaced))
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                    .frame(height: 24)
                }
                Spacer()
                VStack(alignment: .trailing, spacing: 4) {
                    fieldLabel("RESET")
                    Button("Restore Defaults") {
                        model.restoreDefaults()
                    }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                    .disabled(!model.connected)
                }
            }
        }
        .padding(14)
        .background(panel)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    private var footer: some View {
        HStack(spacing: 10) {
            Text("AmonHAL 0.2  ·  24-bit / 44.1–96 kHz")
                .font(.system(size: 9, design: .monospaced))
                .foregroundStyle(.secondary)
            if let ioStatus = model.ioStatus {
                Text(ioStatus)
                    .font(.system(size: 9, design: .monospaced))
                    .foregroundStyle(.orange)
                    .lineLimit(1)
            }
            Spacer()
            Toggle("Always on Top", isOn: Binding(get: { model.alwaysOnTop },
                                                  set: { model.setAlwaysOnTop($0) }))
                .toggleStyle(.switch)
                .controlSize(.mini)
                .font(.system(size: 9))
        }
    }

    private func faderColumn(title: String, value: Binding<Double>, readout: String) -> some View {
        VStack(spacing: 6) {
            Text(title)
                .font(.system(size: 10, weight: .bold, design: .monospaced))
                .foregroundStyle(.secondary)
            VerticalFader(value: value, range: 127...255)
                .frame(width: 44, height: 190)
            Text(readout)
                .font(.system(size: 10, weight: .semibold, design: .monospaced))
                .foregroundStyle(accent)
            Text("dB")
                .font(.system(size: 8, design: .monospaced))
                .foregroundStyle(.secondary)
        }
        .frame(width: 64)
    }

    private func meterPair(title: String, levels: (Float, Float)) -> some View {
        VStack(alignment: .leading, spacing: 5) {
            HStack {
                Text(title)
                    .font(.system(size: 9, weight: .semibold, design: .rounded))
                    .foregroundStyle(.secondary)
                    .tracking(1)
                Spacer()
                Text("\(levelDB(levels.0)) / \(levelDB(levels.1)) dB")
                    .font(.system(size: 8, design: .monospaced))
                    .foregroundStyle(.secondary)
            }
            meterBar(levels.0)
            meterBar(levels.1)
        }
    }

    private func meterBar(_ value: Float) -> some View {
        GeometryReader { proxy in
            ZStack(alignment: .leading) {
                RoundedRectangle(cornerRadius: 3)
                    .fill(trackColor)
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
            .frame(height: 7)
        }
        .frame(height: 7)
    }

    private func sourceButton(_ title: String, tag: Int) -> some View {
        Button {
            model.setInputSource(tag)
        } label: {
            Text(title)
                .font(.system(size: 11, weight: .semibold, design: .rounded))
                .frame(maxWidth: .infinity)
                .frame(height: 28)
                .background(model.inputSource == tag ? accent : panelLight)
                .foregroundStyle(model.inputSource == tag ? Color.black : Color.white.opacity(0.82))
                .clipShape(RoundedRectangle(cornerRadius: 7))
        }
        .buttonStyle(.plain)
    }

    private func toggleButton(_ title: String, active: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Text(title)
                .font(.system(size: 10, weight: .semibold, design: .rounded))
                .padding(.horizontal, 10)
                .frame(height: 28)
                .background(active ? accent.opacity(0.92) : panelLight)
                .foregroundStyle(active ? Color.black : Color.white.opacity(0.78))
                .clipShape(RoundedRectangle(cornerRadius: 7))
        }
        .buttonStyle(.plain)
    }

    private func sectionTitle(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 10, weight: .bold, design: .rounded))
            .foregroundStyle(.secondary)
            .tracking(2)
    }

    private func fieldLabel(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 8, weight: .semibold, design: .rounded))
            .foregroundStyle(.secondary)
            .tracking(1)
    }

    private func codecChip(_ name: String, _ value: String) -> some View {
        VStack(alignment: .leading, spacing: 1) {
            Text(name)
                .font(.system(size: 7, weight: .semibold, design: .rounded))
                .foregroundStyle(.secondary)
            Text(value)
                .font(.system(size: 8, design: .monospaced))
                .foregroundStyle(.secondary)
        }
    }

    private func rateLabel(_ rate: Double) -> String {
        if rate >= 1000 {
            let khz = rate / 1000.0
            return khz.truncatingRemainder(dividingBy: 1) == 0
                ? String(format: "%.0f kHz", khz)
                : String(format: "%.1f kHz", khz)
        }
        return String(format: "%.0f Hz", rate)
    }
}

private struct VerticalFader: View {
    @Binding var value: Double
    let range: ClosedRange<Double>

    var body: some View {
        GeometryReader { proxy in
            let height = proxy.size.height
            let fraction = CGFloat((value - range.lowerBound) / (range.upperBound - range.lowerBound))
            let clamped = min(max(fraction, 0), 1)
            ZStack {
                RoundedRectangle(cornerRadius: 4)
                    .fill(trackColor)
                    .frame(width: 8, height: height)
                    .position(x: proxy.size.width / 2, y: height / 2)
                RoundedRectangle(cornerRadius: 4)
                    .fill(accent.opacity(0.82))
                    .frame(width: 8, height: max(4, height * clamped))
                    .position(x: proxy.size.width / 2,
                              y: height - max(4, height * clamped) / 2)
                RoundedRectangle(cornerRadius: 3)
                    .fill(Color(red: 0.88, green: 0.88, blue: 0.90))
                    .frame(width: 32, height: 11)
                    .shadow(color: .black.opacity(0.5), radius: 2, y: 1)
                    .position(x: proxy.size.width / 2,
                              y: min(max(height * (1 - clamped), 5.5), height - 5.5))
            }
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0).onChanged { gesture in
                    let raw = 1 - min(max(gesture.location.y / height, 0), 1)
                    value = range.lowerBound + Double(raw) * (range.upperBound - range.lowerBound)
                }
            )
        }
        .frame(width: 44, height: 190)
    }
}
