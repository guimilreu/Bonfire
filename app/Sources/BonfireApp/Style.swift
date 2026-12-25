import SwiftUI

/// A clean background, one dark shape, and heat only on what is chosen or running.
enum Palette {
    static let back = pair(0xFFFFFF, 0x0C0E13)
    static let ink = pair(0x15181F, 0xF3F4F7)
    static let onInk = pair(0xFFFFFF, 0x15181F)
    static let soft = pair(0x59606D, 0xA0A7B4)
    static let mist = pair(0xF1F2F5, 0x1A1D25)
    static let mistHover = pair(0xE6E8ED, 0x262A34)
    static let panel = pair(0x15181F, 0x1A1D25)
    static let hot = solid(0xFF8A3D)
    static let onHot = solid(0x15181F)
    static let run = solid(0x1FBF75)
    static let off = solid(0xA7ADB8)
    /// A cover without art, or before it is read.
    static let blank = solid(0x353E4C)
    /// From cool to hot.
    static let heat: [Color] = [0xBE2864, 0xF03E30, 0xFF841C, 0xFFD054, 0xFFF6D2].map { solid($0) }

    private static func pair(_ light: UInt32, _ dark: UInt32) -> Color {
        Color(nsColor: NSColor(name: nil) { native($0.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua ? dark : light) })
    }

    private static func solid(_ hex: UInt32) -> Color { Color(nsColor: native(hex)) }

    private static func native(_ hex: UInt32) -> NSColor {
        NSColor(
            srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255,
            alpha: 1
        )
    }
}

extension Font {
    static func wide(_ size: CGFloat, _ weight: Weight = .bold) -> Font {
        .system(size: size, weight: weight).width(.expanded)
    }
}

extension Animation {
    static let liquid = Animation.spring(duration: 0.42, bounce: 0.3)
}

/// The button of the app: a full pill. With only an icon, a circle.
struct Pill: ButtonStyle {
    enum Tone { case hot, mist, ghost }

    var tone = Tone.mist
    var isRound = false
    var isLarge = false
    /// Reached with the keyboard or the controller.
    var isFocused = false

    @State private var isHovered = false
    @Environment(\.isEnabled) private var isEnabled

    private var colors: (back: Color, front: Color) {
        switch tone {
        case .hot: (Palette.hot, Palette.onHot)
        case .mist: (isHovered ? Palette.mistHover : Palette.mist, Palette.ink)
        case .ghost: (.white.opacity(isHovered ? 0.2 : 0.11), .white)
        }
    }

    func makeBody(configuration: Configuration) -> some View {
        let height: CGFloat = isLarge ? 46 : 36
        configuration.label
            .font(.system(size: isLarge ? 15 : 13, weight: .semibold))
            .lineLimit(1)
            .padding(.horizontal, isRound ? 0 : isLarge ? 24 : 15)
            .frame(width: isRound ? height : nil, height: height)
            .foregroundStyle(colors.front)
            .background(colors.back, in: .capsule(style: .circular))
            .contentShape(.capsule)
            .focusRing(isFocused, color: tone == .mist ? Palette.hot : .white)
            .opacity(isEnabled ? 1 : 0.45)
            .scaleEffect(configuration.isPressed ? 0.95 : 1)
            .animation(.liquid, value: configuration.isPressed)
            .onHover { isHovered = $0 }
    }
}

extension View {
    func focusRing(_ isFocused: Bool, color: Color) -> some View {
        overlay {
            if isFocused {
                Capsule(style: .circular).stroke(color, lineWidth: 3).padding(-4.5)
            }
        }
    }
}
