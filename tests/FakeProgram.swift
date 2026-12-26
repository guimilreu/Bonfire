import AppKit
import Foundation

/// Writes small Windows executables with an icon and version information, valid down to the resource tree.
enum FakeProgram {
    static func data(strings: [String: String] = [:], icon: Data? = nil, isLibrary: Bool = false) -> Data {
        var resources: [(type: Int, id: Int, data: Data)] = []
        if let icon {
            resources.append((3, 7, icon))
            // One picture: its size (0 is 256), colors, zero, planes, bits, bytes, and number.
            resources.append((14, 1, le16(0, 1, 1) + Data([0, 0, 0, 0]) + le16(1, 32) + le32(icon.count) + le16(7)))
        }
        if !strings.isEmpty { resources.append((16, 1, version(strings))) }

        let section = tree(resources, address: 0x1000)
        var file = Data(count: 0x400)
        file.replaceSubrange(0..<2, with: Data("MZ".utf8))
        file.replaceSubrange(0x3C..<0x40, with: le32(64))
        file.replaceSubrange(64..<68, with: Data("PE\0\0".utf8))
        file.replaceSubrange(68..<72, with: le16(0x8664, 1))
        file.replaceSubrange(84..<88, with: le16(240, isLibrary ? 0x2022 : 0x22))
        file.replaceSubrange(88..<90, with: le16(0x20B))
        file.replaceSubrange(156..<158, with: le16(2))
        file.replaceSubrange(196..<200, with: le32(16))
        file.replaceSubrange(216..<224, with: le32(0x1000, section.count))
        file.replaceSubrange(328..<333, with: Data(".rsrc".utf8))
        file.replaceSubrange(336..<352, with: le32(section.count, 0x1000, section.count, 0x400))
        return file + section
    }

    static func write(_ url: URL, strings: [String: String] = [:], icon: Data? = nil, isLibrary: Bool = false) throws {
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        try data(strings: strings, icon: icon, isLibrary: isLibrary).write(to: url)
    }

    /// A picture like the ones inside modern executables.
    static func icon(back: NSColor = .systemTeal, side: Int = 256) -> Data {
        let image = NSBitmapImageRep(
            bitmapDataPlanes: nil, pixelsWide: side, pixelsHigh: side, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
            isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0
        )!
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: image)
        let size = CGFloat(side)
        back.setFill()
        NSBezierPath(roundedRect: NSRect(x: 0, y: 0, width: size, height: size), xRadius: size * 0.2, yRadius: size * 0.2).fill()
        NSColor.white.setFill()
        let ship = NSBezierPath()
        ship.move(to: NSPoint(x: size * 0.5, y: size * 0.82))
        ship.line(to: NSPoint(x: size * 0.78, y: size * 0.2))
        ship.line(to: NSPoint(x: size * 0.5, y: size * 0.34))
        ship.line(to: NSPoint(x: size * 0.22, y: size * 0.2))
        ship.fill()
        NSGraphicsContext.current = nil
        return image.representation(using: .png, properties: [:])!
    }

    // MARK: Layout

    static func le16(_ values: Int...) -> Data { Data(values.flatMap { [UInt8($0 & 255), UInt8($0 >> 8 & 255)] }) }
    static func le32(_ values: Int...) -> Data { Data(values.flatMap { value in (0..<4).map { UInt8(value >> ($0 * 8) & 255) } }) }

    /// Types, then ids, then one language each, then where each piece of data is, then the data.
    private static func tree(_ resources: [(type: Int, id: Int, data: Data)], address: Int) -> Data {
        let count = resources.count
        let ids = 16 + count * 8
        let languages = ids + count * 24
        let entries = languages + count * 24
        var offset = entries + count * 16
        var (types, idTable, languageTable, entryTable, contents) = (Data(count: 12) + le16(0, count), Data(), Data(), Data(), Data())
        for (index, resource) in resources.enumerated() {
            types += le32(resource.type, (ids + index * 24) | 0x8000_0000)
            idTable += Data(count: 12) + le16(0, 1) + le32(resource.id, (languages + index * 24) | 0x8000_0000)
            languageTable += Data(count: 12) + le16(0, 1) + le32(1033, entries + index * 16)
            entryTable += le32(address + offset, resource.data.count, 0, 0)
            let padded = resource.data + Data(count: (4 - resource.data.count % 4) % 4)
            contents += padded
            offset += padded.count
        }
        return types + idTable + languageTable + entryTable + contents
    }

    private static func version(_ strings: [String: String]) -> Data {
        let pairs = strings.sorted { $0.key < $1.key }.map { block($0.key, value: utf16($0.value), isText: true) }
        let table = block("040904b0", children: pairs)
        return block("VS_VERSION_INFO", value: Data(count: 52), isText: false, children: [block("StringFileInfo", children: [table])])
    }

    private static func block(_ key: String, value: Data = Data(), isText: Bool = true, children: [Data] = []) -> Data {
        var body = padded(le16(0, isText ? value.count / 2 : value.count, isText ? 1 : 0) + utf16(key)) + value
        for child in children { body = padded(body) + child }
        return le16(body.count) + body.dropFirst(2)
    }

    private static func utf16(_ text: String) -> Data { Data((Array(text.utf16) + [0]).flatMap { [UInt8($0 & 255), UInt8($0 >> 8)] }) }
    private static func padded(_ data: Data) -> Data { data + Data(count: (4 - data.count % 4) % 4) }
}
