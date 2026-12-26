import AppKit
import Foundation
@testable import BonfireApp
@testable import BonfireKit

/// An invented library, with covers drawn here: tests and images never show the games of a real account.
@MainActor
enum Demo {
    static let folder: URL = {
        let folder = FileManager.default.temporaryDirectory.appending(path: "bonfire-tests-\(UUID().uuidString)")
        try! FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        // Preferences and measurements of the tests stay out of the real ones.
        setenv("BONFIRE_HOME", folder.path, 1)
        return folder
    }()

    private static let titles: [(name: String, back: UInt32, front: UInt32)] = [
        ("Ember Valley", 0x7A1F3D, 0xFFB45C), ("Low Orbit", 0x1B2A6B, 0x8FD3FF), ("Night Courier", 0x2B1650, 0xFF6FB5),
        ("Paper Kingdoms", 0xE9DFC8, 0xC8452F), ("Deepwater 9", 0x053B4A, 0x4DE0C2), ("Hollow Pines", 0x123524, 0xD8E27A),
        ("Rally '86", 0xF2C230, 0x1D2B53), ("Moth", 0x26262B, 0xF1E9DA), ("Stone Choir", 0x4B4E6D, 0xE8C1A0),
        ("Salt & Thunder", 0x0E4D92, 0xFFE06B), ("Tiny Harbor", 0xF28C7B, 0x20455C), ("The Last Lighthouse", 0x101C2C, 0xFFD27F),
    ]

    static let games: [Game] = titles.enumerated().map { index, title in
        Game(
            id: index + 1, name: title.name, isInstalled: index < 7 && index != 2, installFolder: index < 7 ? title.name : nil,
            downloadProgress: index == 2 ? 0.58 : nil, executables: ["game\(index).exe"],
            antiCheat: index == 6 ? "EasyAntiCheat" : nil, playtimeMinutes: [2_540, 610, 0, 45, 1_200, 0, 380][index % 7],
            lastPlayed: index % 7 == 2 || index % 7 == 5 ? nil : Date(timeIntervalSince1970: 1_797_000_000 - Double(index) * 400_000),
            hero: nil, cover: index == 7 ? nil : cover(index)
        )
    }

    static let summaries = [
        1: SessionSummary(duration: 5_400, framesPerSecond: 107, frametimeP99: 11, hitches: 14, presentToDisplay: 19)
    ]

    /// An hour and a half at 120 fps with heavier stretches, and hitches where new places come up.
    static func report(_ causes: [HitchCause] = [.pipelineCompilation, .shaderTranslation, .pipelineCompilation, .loading, .game]) -> SessionReport {
        let seconds = 5_400
        // In small steps, with their types written: the machine of the CI gives up on longer expressions.
        let rate = (0..<seconds).map { (second: Int) -> Int in
            let time = Double(second)
            let wave: Double = sin(time / 410) * sin(time / 97 + 1)
            let heavy: Double = max(0, wave) * 46
            let noise = Double(second * 7919 % 5)
            return Int(118 - heavy - noise)
        }
        let hitches = (0..<14).map { (index: Int) -> Hitch in
            let time: Int = index * index * 26 + 40
            let duration: Int = 60 + index * 37 % 90
            return Hitch(time: Double(time), duration: Double(duration), cause: causes[index % causes.count])
        }
        return SessionReport(hitches: hitches, framesPerSecond: rate)
    }

    /// An invented program with an icon.
    static func program(_ path: String) throws -> URL {
        let url = folder.appending(path: "programs/\(path)")
        try FakeProgram.write(url, icon: FakeProgram.icon())
        return url
    }

    private static func cover(_ index: Int) -> URL {
        let (name, back, front) = titles[index]
        func color(_ hex: UInt32, _ alpha: CGFloat = 1) -> CGColor {
            CGColor(
                srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255,
                alpha: alpha
            )
        }
        let size = CGSize(width: 600, height: 900)
        let context = CGContext(
            data: nil, width: 600, height: 900, bitsPerComponent: 8, bytesPerRow: 0,
            space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        )!
        context.setFillColor(color(back))
        context.fill(CGRect(origin: .zero, size: size))
        context.setFillColor(color(front))
        switch index % 4 {
        case 0:
            context.fillEllipse(in: CGRect(x: 170, y: 330, width: 260, height: 260))
            for hill in 0..<3 {
                context.setFillColor(color(hill == 1 ? front : back, hill == 1 ? 0.55 : 1))
                let base = 400 - CGFloat(hill) * 95
                context.move(to: .zero)
                context.addLine(to: CGPoint(x: 0, y: base))
                context.addCurve(
                    to: CGPoint(x: 600, y: base - 30), control1: CGPoint(x: 200, y: base + 170 - CGFloat(hill) * 260),
                    control2: CGPoint(x: 400, y: base - 160 + CGFloat(hill) * 240)
                )
                context.addLine(to: CGPoint(x: 600, y: 0))
                context.fillPath()
            }
        case 1:
            context.fillEllipse(in: CGRect(x: 120, y: 200, width: 360, height: 360))
            context.setStrokeColor(color(front, 0.6))
            context.setLineWidth(16)
            context.translateBy(x: 300, y: 380)
            context.rotate(by: 0.45)
            context.strokeEllipse(in: CGRect(x: -285, y: -75, width: 570, height: 150))
            context.rotate(by: -0.45)
            context.translateBy(x: -300, y: -380)
        case 2:
            for column in 0..<6 {
                let height = CGFloat([260, 420, 330, 520, 300, 390][(column + index) % 6])
                context.setFillColor(color(front, column.isMultiple(of: 2) ? 1 : 0.55))
                context.fill(CGRect(x: CGFloat(column) * 100, y: 0, width: 100, height: height))
            }
        default:
            for ring in 0..<5 {
                context.setFillColor(color(ring.isMultiple(of: 2) ? front : back))
                let side = 520 - CGFloat(ring) * 104
                context.saveGState()
                context.translateBy(x: 300, y: 350)
                context.rotate(by: .pi / 4)
                context.fill(CGRect(x: -side / 2.6, y: -side / 2.6, width: side / 1.3, height: side / 1.3))
                context.restoreGState()
            }
        }
        NSGraphicsContext.current = NSGraphicsContext(cgContext: context, flipped: false)
        let font = NSFont(descriptor: NSFont.systemFont(ofSize: 74, weight: .black).fontDescriptor, size: 74)!
        let style = NSMutableParagraphStyle()
        style.lineHeightMultiple = 0.88
        NSAttributedString(
            string: name, attributes: [.font: font, .foregroundColor: NSColor(cgColor: color(front))!, .paragraphStyle: style]
        ).draw(in: CGRect(x: 44, y: 610, width: 520, height: 250))
        NSGraphicsContext.current = nil
        let url = folder.appending(path: "cover-\(index).png")
        try! NSBitmapImageRep(cgImage: context.makeImage()!).representation(using: .png, properties: [:])!.write(to: url)
        return url
    }
}
