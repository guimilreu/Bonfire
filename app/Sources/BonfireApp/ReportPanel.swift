import BonfireKit
import SwiftUI

/// The last session of a game: its frame rate drawn in the dots of the panel, which burn where it stalled, and what was
/// behind most of the stalls.
struct ReportPanel: View {
    let model: LibraryModel
    let game: Game
    let report: SessionReport

    var body: some View {
        let story = SessionStory(report)
        VStack(alignment: .leading, spacing: 0) {
            Text(story.title)
                .font(.wide(30, .heavy))
                .lineLimit(2)
                .minimumScaleFactor(0.6)
                .accessibilityAddTraits(.isHeader)
            Text(story.detail)
                .font(.system(size: 15, weight: .medium))
                .lineSpacing(3)
                .foregroundStyle(.white.opacity(0.7))
                .fixedSize(horizontal: false, vertical: true)
                .padding(.top, 12)
            SessionDots(report: report)
                .padding(.top, 48)
            HStack(spacing: 8) {
                Text(game.name)
                Spacer()
                if !report.hitches.isEmpty {
                    Circle().fill(Palette.hot).frame(width: 9, height: 9)
                    Text("Hitch").padding(.trailing, 14)
                }
                Text(Self.length(report.framesPerSecond.count))
            }
            .font(.system(size: 13, weight: .medium))
            .foregroundStyle(.white.opacity(0.65))
            .padding(.top, 14)
        }
        .frame(maxWidth: 1000, maxHeight: 620, alignment: .topLeading)
        .padding(48)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .overlay(alignment: .topTrailing) {
            Button(action: model.closePanel) { Image(systemName: "xmark") }
                .buttonStyle(Pill(tone: .ghost, isRound: true))
                .padding(26)
                .help("Close")
                .accessibilityLabel("Close the last session")
        }
    }

    private static func length(_ seconds: Int) -> String {
        seconds < 60 ? "\(seconds) s" : seconds < 3600 ? "\(seconds / 60) min" : "\(seconds / 3600) h \(seconds % 3600 / 60) min"
    }
}

/// What to say about a session: what was behind most of its hitches, and what can be done about it.
struct SessionStory: Equatable {
    let title: String
    let detail: String

    init(_ report: SessionReport) {
        let total = report.hitches.count
        guard total > 0 else {
            title = "No hitches"
            detail = "No frame took more than twice its usual time."
            return
        }
        // The two kinds of compiling are the same thing for who plays.
        var counts = report.hitchesByCause
        counts[.pipelineCompilation, default: 0] += counts.removeValue(forKey: .shaderTranslation) ?? 0
        let known = counts.filter { $0.key != .unknown && $0.value > 0 }
        // Between equals, always the same one.
        guard let (cause, count) = known.max(by: { ($0.value, $1.key.rawValue) < ($1.value, $0.key.rawValue) }) else {
            title = total == 1 ? "1 hitch" : "\(total) hitches"
            detail = "What caused \(total == 1 ? "it" : "them") was not measured. From now on, sessions say it."
            return
        }
        let (what, why) = Self.words(cause)
        title = total == 1 ? "The hitch came from \(what)" : "\(count == total ? "All \(total)" : "\(count) of \(total)") hitches came from \(what)"
        detail = why
    }

    private static func words(_ cause: HitchCause) -> (what: String, why: String) {
        switch cause {
        case .shaderTranslation, .pipelineCompilation:
            ("new effects", "The first time an effect appears, it has to be built for the Mac. Bonfire keeps them, so the next session has them from the start.")
        case .gpu:
            ("the graphics chip", "It needed longer than usual to draw. A lower resolution or lower graphics settings in the game give it room.")
        case .display:
            ("waiting for the screen", "The screen was not ready for the next frame. This also happens when another window covers the game. If the game was in front, try the Balanced latency.")
        case .resources:
            ("new textures and objects", "The game was handing them to the graphics chip while you played. A lower texture quality in the game makes this shorter.")
        case .translationLayer:
            ("Bonfire itself", "Translating the game for the Mac took too long, and no setting changes that. If it happens often in this game, tell us in an issue on GitHub.")
        case .game:
            ("the game’s own work", "The processor needed longer for what happens in the game. Fewer characters, less physics, or a shorter view distance help, when the game has those settings.")
        case .loading:
            ("reading from the disk", "The game was loading while you played. If it is on an external disk, moving it to the disk of the Mac helps.")
        case .gameWaiting:
            ("the game waiting", "It was waiting for something of its own, such as the network or a loading screen. There is nothing to change in Bonfire.")
        case .unknown:
            ("an unknown cause", "")
        }
    }
}

/// The frame rate over time, a column of dots for each moment.
private struct SessionDots: View {
    let report: SessionReport

    private static let step = 12.5

    var body: some View {
        let top = max(report.framesPerSecond.max() ?? 0, 1)
        Canvas { context, size in
            let columns = Int(size.width / Self.step)
            let rows = Int(size.height / Self.step)
            guard columns > 0, rows > 1 else { return }
            var cold = Path(), body = Path(), line = Path(), hot = Path()
            for (index, moment) in report.moments(columns).enumerated() {
                let last = max(Int((moment.framesPerSecond / Double(top) * Double(rows)).rounded()), 1) - 1
                for row in 0..<rows {
                    // The last dot is the frame rate; the ones below it only carry it.
                    let radius = row > last ? 1.2 : row == last ? 4.4 : 2
                    let center = CGPoint(x: (Double(index) + 0.5) * Self.step, y: size.height - (Double(row) + 0.5) * Self.step)
                    let dot = CGRect(x: center.x - radius, y: center.y - radius, width: radius * 2, height: radius * 2)
                    if row > last {
                        cold.addEllipse(in: dot)
                    } else if moment.hasHitch {
                        hot.addEllipse(in: dot)
                    } else if row == last {
                        line.addEllipse(in: dot)
                    } else {
                        body.addEllipse(in: dot)
                    }
                }
            }
            context.fill(cold, with: .color(.white.opacity(0.2)))
            context.fill(body, with: .color(.white.opacity(0.32)))
            context.fill(line, with: .color(.white))
            context.fill(hot, with: .color(Palette.hot))
        }
        .overlay(alignment: .topLeading) {
            Text("\(top) fps")
                .font(.system(size: 13, weight: .medium))
                .foregroundStyle(.white.opacity(0.65))
                .offset(y: -22)
        }
        .accessibilityElement()
        .accessibilityLabel("Frame rate during the session, up to \(top) frames per second")
    }
}

extension SessionReport {
    struct Moment: Equatable {
        var framesPerSecond: Double
        var hasHitch: Bool
    }

    /// The session in a number of equal parts. A short one repeats its seconds.
    func moments(_ count: Int) -> [Moment] {
        let seconds = framesPerSecond.count
        guard seconds > 0, count > 0 else { return [] }
        var moments = (0..<count).map { index in
            let first = index * seconds / count
            let part = framesPerSecond[first..<max(first + 1, (index + 1) * seconds / count)]
            return Moment(framesPerSecond: Double(part.reduce(0, +)) / Double(part.count), hasHitch: false)
        }
        for hitch in hitches {
            moments[min(max(Int(hitch.time / Double(seconds) * Double(count)), 0), count - 1)].hasHitch = true
        }
        return moments
    }
}
