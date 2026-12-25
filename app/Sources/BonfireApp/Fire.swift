import SwiftUI

/// The fire that burns in the dots of the panel.
enum Fire {
    /// Heat from 0 to 1 at a point of the flame: `x` from -1 to 1 across it, `y` from 0 at its base to 1 at its tip.
    static func heat(x: Double, y: Double, time: Double) -> Double {
        guard (0...1).contains(y) else { return 0 }
        let sway = 0.07 * sin(y * 4.2 + 0.5) + 0.1 * y * sin(time * 3.1 + y * 5) + 0.05 * y * sin(time * 7.3 + y * 9)
        let width = pow(1 - y, 0.9) * (0.5 + 1.9 * y)
        let distance = abs(x - sway) / max(width, 0.001)
        guard distance < 1 else { return 0 }
        return min(1, (1 - distance * distance) * (1.12 - 0.72 * y))
    }
}

/// The dots of the panel. They warm up under the pointer, and a fire can burn in them.
struct Dots: View {
    /// Center of the base of the fire and its half width, from the size of the panel.
    let hearth: (CGSize) -> (center: CGPoint, reach: Double)
    /// Height of the fire as a part of the panel; 0 puts it out.
    let power: Double
    /// A moving fire costs battery and GPU, so it only moves while there is something to wait for.
    let isMoving: Bool

    @State private var pointer: CGPoint?
    @State private var warmth = 0.0
    @Environment(\.accessibilityReduceMotion) private var reducesMotion

    var body: some View {
        TimelineView(.animation(minimumInterval: 1 / 30, paused: !isMoving || reducesMotion)) { context in
            let time = context.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 10_000)
            Mesh(
                hearth: hearth, time: isMoving && !reducesMotion ? time : 0, pointer: pointer ?? .zero, warmth: warmth,
                power: power
            )
        }
        .animation(.spring(duration: 0.9, bounce: 0.2), value: power)
        .onContinuousHover { phase in
            switch phase {
            case .active(let point):
                if pointer == nil { pointer = point }
                withAnimation(.spring(duration: 0.3, bounce: 0.2)) {
                    pointer = point
                    warmth = 1
                }
            case .ended:
                withAnimation(.easeOut(duration: 0.6)) { warmth = 0 }
            }
        }
        .accessibilityHidden(true)
    }
}

private struct Mesh: View, @MainActor Animatable {
    let hearth: (CGSize) -> (center: CGPoint, reach: Double)
    let time: Double
    var pointer: CGPoint
    var warmth: Double
    var power: Double

    var animatableData: AnimatablePair<CGPoint.AnimatableData, AnimatablePair<Double, Double>> {
        get { .init(pointer.animatableData, .init(warmth, power)) }
        set { (pointer.animatableData, warmth, power) = (newValue.first, newValue.second.first, newValue.second.second) }
    }

    var body: some View {
        Canvas { context, size in
            let step = 25.0
            let columns = Int((size.width - 30) / step)
            let rows = Int((size.height - 30) / step)
            guard columns > 0, rows > 0 else { return }
            let left = (size.width - Double(columns - 1) * step) / 2
            let top = (size.height - Double(rows - 1) * step) / 2
            let fire = hearth(size)
            let height = max(size.height * power, 1)
            // One path for each color: filling a thousand dots one by one is several times slower.
            var cold = Path()
            var hot = Array(repeating: Path(), count: Palette.heat.count)
            for row in 0..<rows {
                for column in 0..<columns {
                    let x = left + Double(column) * step
                    let y = top + Double(row) * step
                    var heat = power > 0
                        ? Fire.heat(x: (x - fire.center.x) / fire.reach, y: (fire.center.y - y) / height, time: time) : 0
                    if warmth > 0 {
                        let distance = hypot(x - pointer.x, y - pointer.y)
                        heat = max(heat, warmth * exp(-distance * distance / 5000) * 0.8)
                    }
                    let isHot = heat > 0.12
                    let radius = isHot ? 2.5 + min(heat, 1) * 8 : 1.4
                    let dot = CGRect(x: x - radius, y: y - radius, width: radius * 2, height: radius * 2)
                    if isHot {
                        hot[min(4, Int(heat * 5))].addEllipse(in: dot)
                    } else {
                        cold.addEllipse(in: dot)
                    }
                }
            }
            context.fill(cold, with: .color(.white.opacity(0.2)))
            for (path, color) in zip(hot, Palette.heat) {
                context.fill(path, with: .color(color))
            }
        }
    }
}

/// Two crossed logs, the solid part of the mark.
struct Logs: View {
    let color: Color
    /// What is behind the logs: a gap in this color keeps one apart from the other.
    let rim: Color

    var body: some View {
        GeometryReader { proxy in
            let thickness = proxy.size.width * 0.145
            ZStack {
                log(thickness).rotationEffect(.radians(0.24))
                log(thickness)
                    .padding(thickness * 0.24)
                    .background(rim, in: .capsule(style: .circular))
                    .rotationEffect(.radians(-0.24))
            }
            .frame(width: proxy.size.width, height: proxy.size.height)
        }
        .accessibilityHidden(true)
    }

    private func log(_ thickness: CGFloat) -> some View {
        Capsule(style: .circular).fill(color).frame(width: thickness * 6.7, height: thickness)
    }
}

/// The mark of Bonfire: a fire of dots over two logs.
struct Mark: View {
    /// The flame of the icon at a small size, from tip to base; each digit is the heat of a dot.
    private static let flame = ["...1...", "..12...", ".12321.", ".13431.", "..343.."].map { row in row.map(\.wholeNumberValue) }

    var body: some View {
        GeometryReader { proxy in
            let side = min(proxy.size.width, proxy.size.height)
            let step = side * 0.145
            ZStack {
                ForEach(Array(Self.flame.enumerated()), id: \.offset) { row, dots in
                    ForEach(Array(dots.enumerated()), id: \.offset) { column, heat in
                        if let heat {
                            Circle()
                                .fill(Palette.heat[heat])
                                .frame(width: step * (0.5 + 0.12 * Double(heat)))
                                .position(x: side / 2 + (Double(column) - 3) * step, y: side * 0.06 + Double(row) * step)
                        }
                    }
                }
                Logs(color: Palette.ink, rim: Palette.back)
                    .frame(width: side, height: side * 0.4)
                    .position(x: side / 2, y: side * 0.84)
            }
        }
        .aspectRatio(1, contentMode: .fit)
        .accessibilityHidden(true)
    }
}
