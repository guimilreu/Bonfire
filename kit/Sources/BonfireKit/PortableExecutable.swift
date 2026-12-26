import Foundation

/// Reads what a Windows executable says about itself: its version information and its icon.
/// The file can be anything someone downloaded, so every offset in it is checked before it is used.
struct PortableExecutable {
    let is64Bit: Bool
    let isLibrary: Bool
    /// False for a program of the command line.
    let isWindowed: Bool

    private struct Section {
        let address: Int
        let size: Int
        let fileOffset: Int
    }

    private enum ResourceType {
        static let icon = 3
        static let iconGroup = 14
        static let version = 16
    }

    private let url: URL
    /// The section with the resources; nil when the file has none.
    private let resources: Section?
    /// Where the resource tree starts inside that section.
    private let treeOffset: Int

    /// Icons and version information take a few hundred KB; some games also put their data in the same section.
    private static let resourceLimit = 64 << 20

    /// nil for a file that is not a Windows program, which includes those of DOS and of 16-bit Windows.
    init?(_ url: URL) {
        guard let file = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? file.close() }
        guard let dos = Self.read(file, at: 0, count: 64), dos.uint16(0) == 0x5A4D, let headerOffset = dos.uint32(0x3C),
            // The signature, the file header, and the longest optional header that matters here.
            let header = Self.read(file, at: headerOffset, count: 24 + 136), header.uint32(0) == 0x4550,
            let sectionCount = header.uint16(6), let optionalSize = header.uint16(20), let flags = header.uint16(22),
            let magic = header.uint16(24), magic == 0x10B || magic == 0x20B, let subsystem = header.uint16(24 + 68)
        else { return nil }
        self.url = url
        is64Bit = magic == 0x20B
        isLibrary = flags & 0x2000 != 0
        isWindowed = subsystem == 2

        let directories = 24 + (is64Bit ? 112 : 96)
        let sectionTable = Self.read(file, at: headerOffset + 24 + optionalSize, count: min(sectionCount, 96) * 40) ?? Data()
        var found: (section: Section, offset: Int)?
        if let count = header.uint32(directories - 4), count > 2, let address = header.uint32(directories + 16), address > 0 {
            for start in stride(from: 0, to: sectionTable.count, by: 40) {
                guard let base = sectionTable.uint32(start + 12), let size = sectionTable.uint32(start + 16),
                    let offset = sectionTable.uint32(start + 20), address >= base, address - base < size
                else { continue }
                found = (Section(address: base, size: min(size, Self.resourceLimit), fileOffset: offset), address - base)
                break
            }
        }
        resources = found?.section
        treeOffset = found?.offset ?? 0
    }

    // MARK: Contents

    /// The version information, by key: "ProductName", "FileDescription", "Comments"…
    func versionStrings() -> [String: String] {
        guard let data = resourceData(), let version = resource(.init(type: ResourceType.version), in: data) else { return [:] }
        var strings: [String: String] = [:]
        Self.readVersionBlocks(version, range: 0..<version.count, depth: 0, into: &strings)
        return strings
    }

    /// The largest picture of the icon that Windows would show, as the contents of an `.ico` file.
    func icon() -> Data? {
        guard let data = resourceData(), let group = resource(.init(type: ResourceType.iconGroup), in: data),
            group.uint16(2) == 1, let count = group.uint16(4)
        else { return nil }
        // Each entry: width, height, colors, zero, planes, bits, size in bytes, and the number of the icon.
        // No real icon has more than a few sizes, and a made-up count would keep the search below busy for minutes.
        let entries = (0..<min(count, 64)).compactMap { index -> (side: Int, bits: Int, start: Int, id: Int)? in
            let start = 6 + index * 14
            guard let width = group.uint8(start), let bits = group.uint16(start + 6), let id = group.uint16(start + 12) else { return nil }
            // 256 does not fit in the byte and is written as 0.
            return (width == 0 ? 256 : width, bits, start, id)
        }
        for entry in entries.sorted(by: { ($0.side, $0.bits) > ($1.side, $1.bits) }) {
            guard let image = resource(.init(type: ResourceType.icon, id: entry.id), in: data), !image.isEmpty else { continue }
            var file = Data([0, 0, 1, 0, 1, 0])
            file.append(group.slice(entry.start, 8) ?? Data())
            for value in [UInt32(image.count), 22] {
                withUnsafeBytes(of: value.littleEndian) { file.append(contentsOf: $0) }
            }
            return file + image
        }
        return nil
    }

    // MARK: Resources

    private struct Query {
        let type: Int
        /// nil takes the first one, which is what Windows does for the icon of a program.
        var id: Int?
    }

    private static func read(_ file: FileHandle, at offset: Int, count: Int) -> Data? {
        guard count > 0, (try? file.seek(toOffset: UInt64(offset))) != nil, let data = try? file.read(upToCount: count),
            data.count == count
        else { return nil }
        return data
    }

    private func resourceData() -> Data? {
        guard let resources, let file = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? file.close() }
        // Shorter than promised is fine: whatever falls outside is not found later.
        guard (try? file.seek(toOffset: UInt64(resources.fileOffset))) != nil else { return nil }
        return try? file.read(upToCount: resources.size)
    }

    /// The tree has three levels: type, number or name, and language. Going down exactly three times also means that a
    /// tree that points back at itself ends.
    private func resource(_ query: Query, in data: Data) -> Data? {
        guard let type = child(of: 0, id: query.type, in: data), type.isFolder,
            let item = child(of: type.offset, id: query.id, in: data), item.isFolder,
            let language = child(of: item.offset, id: nil, in: data), !language.isFolder,
            let address = data.uint32(treeOffset + language.offset), let size = data.uint32(treeOffset + language.offset + 4),
            let resources, address >= resources.address
        else { return nil }
        return data.slice(address - resources.address, size)
    }

    /// Looks for a number among the children of a folder of the tree, or takes the first child.
    private func child(of folder: Int, id: Int?, in data: Data) -> (offset: Int, isFolder: Bool)? {
        let start = treeOffset + folder
        guard let named = data.uint16(start + 12), let numbered = data.uint16(start + 14) else { return nil }
        for index in 0..<(named + numbered) {
            guard let name = data.uint32(start + 16 + index * 8), let target = data.uint32(start + 20 + index * 8) else { return nil }
            if id == nil || name == id {
                return (target & 0x7FFF_FFFF, target & 0x8000_0000 != 0)
            }
        }
        return nil
    }

    // MARK: Version information

    /// Blocks inside blocks: the header, the languages, and in each language the pairs of key and text.
    private static func readVersionBlocks(_ data: Data, range: Range<Int>, depth: Int, into strings: inout [String: String]) {
        var offset = range.lowerBound
        while offset + 6 <= range.upperBound {
            guard let length = data.uint16(offset), length > 6, let valueLength = data.uint16(offset + 2),
                let isText = data.uint16(offset + 4)
            else { return }
            let end = min(offset + length, range.upperBound)
            guard let (key, afterKey) = data.utf16Text(at: offset + 6, end: end) else { return }
            let value = align(afterKey)
            if depth == 3 {
                // Some compilers count the text in bytes and others in characters, so it is read up to its zero.
                if value < end, let (text, _) = data.utf16Text(at: value, end: end) {
                    let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
                    if !trimmed.isEmpty, strings[key] == nil { strings[key] = trimmed }
                }
            } else if key == "VS_VERSION_INFO" || depth > 0, key != "VarFileInfo" {
                let children = align(value + (isText == 0 ? valueLength : 0))
                if children < end {
                    readVersionBlocks(data, range: children..<end, depth: depth + 1, into: &strings)
                }
            }
            offset = align(offset + length)
        }
    }

    private static func align(_ offset: Int) -> Int { (offset + 3) & ~3 }
}

/// Little-endian reads that answer nil outside the data. Offsets are at most a few sums of 32-bit numbers, so they
/// never overflow an Int.
extension Data {
    fileprivate func slice(_ offset: Int, _ count: Int) -> Data? {
        guard offset >= 0, count >= 0, offset <= self.count, count <= self.count - offset else { return nil }
        return Data(self[startIndex + offset..<startIndex + offset + count])
    }

    fileprivate func uint8(_ offset: Int) -> Int? {
        offset >= 0 && offset < count ? Int(self[startIndex + offset]) : nil
    }

    fileprivate func uint16(_ offset: Int) -> Int? {
        guard let low = uint8(offset), let high = uint8(offset + 1) else { return nil }
        return low | high << 8
    }

    fileprivate func uint32(_ offset: Int) -> Int? {
        guard let low = uint16(offset), let high = uint16(offset + 2) else { return nil }
        return low | high << 16
    }

    /// Text that ends in a zero, and the offset after it.
    fileprivate func utf16Text(at start: Int, end: Int) -> (text: String, next: Int)? {
        var units: [UInt16] = []
        var offset = start
        while offset + 2 <= end, let unit = uint16(offset) {
            offset += 2
            if unit == 0 { return (String(decoding: units, as: UTF16.self), offset) }
            units.append(UInt16(unit))
        }
        return nil
    }
}
