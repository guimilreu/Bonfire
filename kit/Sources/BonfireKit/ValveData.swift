import Foundation

/// Readers for the two data formats that Steam writes to disk.
enum ValveData {
    /// Node of the text format (`.vdf`, `.acf`): either a value or a block of keys.
    indirect enum Node {
        case value(String)
        case block([String: Node])

        subscript(key: String) -> Node? {
            guard case .block(let children) = self else { return nil }
            // Steam is not consistent with case between files ("apps" and "Apps").
            return children[key] ?? children.first { $0.key.caseInsensitiveCompare(key) == .orderedSame }?.value
        }

        var string: String? {
            guard case .value(let value) = self else { return nil }
            return value
        }

        var children: [String: Node] {
            guard case .block(let children) = self else { return [:] }
            return children
        }
    }

    static func parseText(_ text: String) -> Node {
        var tokens = TextTokens(text)
        return .block(parseBlock(&tokens))
    }

    private static func parseBlock(_ tokens: inout TextTokens) -> [String: Node] {
        var result: [String: Node] = [:]
        while let token = tokens.next() {
            guard case .string(let key) = token else { return result }
            switch tokens.next() {
            case .string(let value): result[key] = .value(value)
            case .open: result[key] = .block(parseBlock(&tokens))
            default: return result
            }
        }
        return result
    }

    private enum TextToken {
        case string(String)
        case open
        case close
    }

    private struct TextTokens {
        private let bytes: [UInt8]
        private var index = 0

        init(_ text: String) {
            bytes = Array(text.utf8)
        }

        mutating func next() -> TextToken? {
            while index < bytes.count {
                let byte = bytes[index]
                index += 1
                switch byte {
                case UInt8(ascii: "{"): return .open
                case UInt8(ascii: "}"): return .close
                case UInt8(ascii: "\""):
                    var value: [UInt8] = []
                    while index < bytes.count, bytes[index] != UInt8(ascii: "\"") {
                        if bytes[index] == UInt8(ascii: "\\"), index + 1 < bytes.count {
                            index += 1
                        }
                        value.append(bytes[index])
                        index += 1
                    }
                    index += 1
                    return .string(String(decoding: value, as: UTF8.self))
                default: continue
                }
            }
            return nil
        }
    }

    struct AppInfo {
        let name: String
        let type: String
        /// Names of the executables that Steam can open for this app, without the folder.
        let executables: [String]
    }

    /// Reads the name and type of each app from the binary `appinfo.vdf`, in the format with a string table
    /// that Steam has used since 2024. Any other format returns nothing instead of a guess.
    static func parseAppInfo(_ data: Data) -> [Int: AppInfo] {
        var reader = BinaryReader(data)
        guard reader.uint32() == 0x0756_4429 else { return [:] }
        _ = reader.uint32()
        let tableOffset = Int(reader.uint64())
        guard tableOffset < data.count else { return [:] }

        var tableReader = BinaryReader(data, at: tableOffset)
        let count = Int(tableReader.uint32())
        var strings: [String] = []
        strings.reserveCapacity(count)
        for _ in 0..<count {
            strings.append(tableReader.cString())
        }

        var apps: [Int: AppInfo] = [:]
        while reader.offset < tableOffset {
            let appID = Int(reader.uint32())
            if appID == 0 { break }
            let size = Int(reader.uint32())
            let entryEnd = reader.offset + size
            // State, date, token, text hash, change number, and binary hash.
            reader.skip(4 + 4 + 8 + 20 + 4 + 20)
            var fields: [String: String] = [:]
            readBinaryBlock(&reader, strings: strings, path: "", into: &fields, limit: entryEnd)
            if let name = fields["appinfo.common.name"] {
                let executables = fields.filter { $0.key.hasSuffix(".executable") }.values
                    .compactMap { $0.split(whereSeparator: { $0 == "\\" || $0 == "/" }).last.map(String.init) }
                    .filter { $0.lowercased().hasSuffix(".exe") }
                apps[appID] = AppInfo(
                    name: name, type: fields["appinfo.common.type"] ?? "", executables: Array(Set(executables)).sorted()
                )
            }
            reader.offset = entryEnd
        }
        return apps
    }

    /// Reads the apps of each package from `packageinfo.vdf`. Steam only keeps the packages of the account here,
    /// so it is the local record of what was bought, even if never installed or played.
    static func parsePackageInfo(_ data: Data) -> [Int: [Int]] {
        var reader = BinaryReader(data)
        let magic = reader.uint32()
        guard magic == 0x0656_5528 || magic == 0x0656_5527 else { return [:] }
        _ = reader.uint32()
        var packages: [Int: [Int]] = [:]
        while reader.offset < data.count {
            let packageID = reader.uint32()
            if packageID == 0xFFFF_FFFF { break }
            // Hash and change number; the newest format also has an 8-byte token.
            reader.skip(20 + 4 + (magic == 0x0656_5528 ? 8 : 0))
            var apps: [Int] = []
            readPackageBlock(&reader, path: "", apps: &apps, limit: data.count)
            packages[Int(packageID)] = apps
        }
        return packages
    }

    /// Same binary format as the old appinfo: the key is written in each field, not in a table.
    private static func readPackageBlock(_ reader: inout BinaryReader, path: String, apps: inout [Int], limit: Int) {
        while reader.offset < limit {
            let type = reader.uint8()
            if type == 0x08 { return }
            let key = reader.cString()
            switch type {
            case 0x00: readPackageBlock(&reader, path: path + "/" + key, apps: &apps, limit: limit)
            case 0x01: _ = reader.cString()
            case 0x02:
                let value = reader.uint32()
                if path.hasSuffix("/appids") {
                    apps.append(Int(value))
                }
            case 0x03, 0x04, 0x06: reader.skip(4)
            case 0x07, 0x0A: reader.skip(8)
            default:
                reader.offset = limit
            }
        }
    }

    private static func readBinaryBlock(
        _ reader: inout BinaryReader, strings: [String], path: String, into fields: inout [String: String], limit: Int
    ) {
        while reader.offset < limit {
            let type = reader.uint8()
            if type == 0x08 { return }
            let keyIndex = Int(reader.uint32())
            let key = keyIndex < strings.count ? strings[keyIndex] : ""
            let fullPath = path.isEmpty ? key : path + "." + key
            switch type {
            case 0x00: readBinaryBlock(&reader, strings: strings, path: fullPath, into: &fields, limit: limit)
            case 0x01:
                let value = reader.cString()
                // Only what the library uses; keeping everything would cost tens of MB.
                if fullPath == "appinfo.common.name" || fullPath == "appinfo.common.type"
                    || (fullPath.hasPrefix("appinfo.config.launch.") && fullPath.hasSuffix(".executable"))
                {
                    fields[fullPath] = value
                }
            case 0x02, 0x03, 0x04, 0x06: reader.skip(4)
            case 0x07, 0x0A: reader.skip(8)
            default:
                // Unknown type: its size cannot be known, so the rest of the entry is dropped.
                reader.offset = limit
            }
        }
    }

    private struct BinaryReader {
        let data: Data
        var offset: Int

        init(_ data: Data, at offset: Int = 0) {
            self.data = data
            self.offset = offset
        }

        mutating func skip(_ count: Int) {
            offset += count
        }

        mutating func uint8() -> UInt8 {
            guard offset < data.count else { return 0x08 }
            defer { offset += 1 }
            return data[data.startIndex + offset]
        }

        mutating func uint32() -> UInt32 {
            guard offset + 4 <= data.count else {
                offset = data.count
                return 0
            }
            defer { offset += 4 }
            return data.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: offset, as: UInt32.self) }
        }

        mutating func uint64() -> UInt64 {
            guard offset + 8 <= data.count else {
                offset = data.count
                return 0
            }
            defer { offset += 8 }
            return data.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: offset, as: UInt64.self) }
        }

        mutating func cString() -> String {
            let start = data.startIndex + offset
            let end = data[start...].firstIndex(of: 0) ?? data.endIndex
            offset = end - data.startIndex + 1
            return String(decoding: data[start..<end], as: UTF8.self)
        }
    }
}
