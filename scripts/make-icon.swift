// Draws the app icon: a fire of dots over two crossed logs.
// Usage: swift scripts/make-icon.swift app/AppIcon.icns [docs/images/icon.png]
import AppKit

func draw(_ pixels: Int) -> Data {
    let context = CGContext(data: nil, width: pixels, height: pixels, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    let k = CGFloat(pixels) / 1024
    context.scaleBy(x: k, y: k)
    func color(_ hex: UInt32, _ alpha: CGFloat = 1) -> CGColor {
        CGColor(red: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: alpha)
    }
    let shape = CGPath(roundedRect: CGRect(x: 100, y: 100, width: 824, height: 824), cornerWidth: 186, cornerHeight: 186, transform: nil)
    context.saveGState()
    context.setShadow(offset: CGSize(width: 0, height: -12 * k), blur: 28 * k, color: color(0, 0.32))
    context.addPath(shape)
    context.setFillColor(color(0x15181F))
    context.fillPath()
    context.restoreGState()
    context.addPath(shape)
    context.clip()
    let gradient = CGGradient(colorsSpace: nil, colors: [color(0x353E4C), color(0x15181F)] as CFArray, locations: nil)!
    context.drawLinearGradient(gradient, start: CGPoint(x: 512, y: 924), end: CGPoint(x: 512, y: 100), options: [])

    // The flame from tip to base; each digit is the heat of a dot. Small sizes get fewer and bigger dots.
    let flame = pixels <= 32 ? [".1.", "131", "242"]
        : pixels <= 64 ? ["...1...", "..12...", ".12321.", ".13431.", "..343.."]
        : ["....0....", "....10...", "...121...", "0..1221..", "..12321.0", ".1233321.", ".1234321.", "..23432.."]
    let step: CGFloat = pixels <= 32 ? 170 : 480 / CGFloat(flame.count)
    let ramp: [UInt32] = [0xBE2864, 0xF03E30, 0xFF841C, 0xFFD054, 0xFFF6D2]
    for (row, dots) in flame.enumerated() {
        for (column, dot) in dots.enumerated() {
            guard let heat = dot.wholeNumberValue else { continue }
            let radius = pixels <= 32 ? step * 0.4 : step * (0.2 + 0.065 * CGFloat(heat))
            let x = 512 + (CGFloat(column) - CGFloat(dots.count - 1) / 2) * step
            let y = (pixels <= 32 ? 470 : 365) + CGFloat(flame.count - 1 - row) * step
            context.setFillColor(color(ramp[heat]))
            context.fillEllipse(in: CGRect(x: x - radius, y: y - radius, width: radius * 2, height: radius * 2))
        }
    }

    // The logs, each with a dark rim that keeps it apart from what is behind.
    let length: CGFloat = 520, thickness: CGFloat = pixels <= 32 ? 72 : 80, rim: CGFloat = 20
    for angle in pixels <= 32 ? [CGFloat(-0.36), 0.36] : [-0.24, 0.24] {
        context.saveGState()
        context.translateBy(x: 512, y: 282)
        context.rotate(by: angle)
        for (grow, fill) in [(rim, UInt32(0x1B1F27)), (0, 0xFFFFFF)] {
            let log = CGRect(x: -length / 2, y: -thickness / 2, width: length, height: thickness).insetBy(dx: -grow, dy: -grow)
            context.addPath(CGPath(roundedRect: log, cornerWidth: log.height / 2, cornerHeight: log.height / 2, transform: nil))
            context.setFillColor(color(fill))
            context.fillPath()
        }
        context.restoreGState()
    }
    return NSBitmapImageRep(cgImage: context.makeImage()!).representation(using: .png, properties: [:])!
}

let output = URL(fileURLWithPath: CommandLine.arguments[1])
if CommandLine.arguments.count > 2 { try draw(256).write(to: URL(fileURLWithPath: CommandLine.arguments[2])) }
let set = FileManager.default.temporaryDirectory.appending(path: "\(UUID().uuidString).iconset")
try FileManager.default.createDirectory(at: set, withIntermediateDirectories: true)
for size in [16, 32, 128, 256, 512] {
    try draw(size).write(to: set.appending(path: "icon_\(size)x\(size).png"))
    try draw(size * 2).write(to: set.appending(path: "icon_\(size)x\(size)@2x.png"))
}
let tool = Process()
tool.executableURL = URL(fileURLWithPath: "/usr/bin/iconutil")
tool.arguments = ["-c", "icns", set.path, "-o", output.path]
try tool.run()
tool.waitUntilExit()
try FileManager.default.removeItem(at: set)
exit(tool.terminationStatus)
