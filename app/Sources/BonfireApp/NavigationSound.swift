import AVFoundation

/// Two short taps generated in code: one when the focus moves, another on confirm.
@MainActor
final class NavigationSound {
    private let engine = AVAudioEngine()
    private let player = AVAudioPlayerNode()
    private let format = AVAudioFormat(standardFormatWithSampleRate: 44_100, channels: 1)!
    private lazy var moveTone = tone(frequency: 1_320, duration: 0.035)
    private lazy var confirmTone = tone(frequency: 880, duration: 0.07)
    private var isReady = false

    func move(enabled: Bool) {
        play(moveTone, enabled: enabled)
    }

    func confirm(enabled: Bool) {
        play(confirmTone, enabled: enabled)
    }

    private func play(_ buffer: AVAudioPCMBuffer?, enabled: Bool) {
        guard enabled, let buffer else { return }
        if !isReady {
            engine.attach(player)
            engine.connect(player, to: engine.mainMixerNode, format: format)
            // Without an audio output the engine does not start; the launcher stays silent instead of failing.
            guard (try? engine.start()) != nil else { return }
            player.play()
            isReady = true
        }
        player.scheduleBuffer(buffer, at: nil, options: .interrupts)
    }

    /// A sine wave with exponential decay: it sounds like a tap, not a beep.
    private func tone(frequency: Double, duration: Double) -> AVAudioPCMBuffer? {
        let frames = AVAudioFrameCount(format.sampleRate * duration)
        guard let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: frames),
            let samples = buffer.floatChannelData?[0]
        else { return nil }
        buffer.frameLength = frames
        for frame in 0..<Int(frames) {
            let time = Double(frame) / format.sampleRate
            let envelope = exp(-time / (duration / 4))
            samples[frame] = Float(sin(2 * .pi * frequency * time) * envelope * 0.12)
        }
        return buffer
    }
}
