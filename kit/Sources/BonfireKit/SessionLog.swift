import Foundation

/// The two CSVs that DXMT writes during a game session.
public struct SessionLog: Sendable {
    public let folder: URL

    public static let current = SessionLog(folder: Storage.root.appending(path: "sessions"))

    public var frames: URL { folder.appending(path: "frames.csv") }
    public var presents: URL { folder.appending(path: "presents.csv") }

    public func remove() {
        try? FileManager.default.removeItem(at: frames)
        try? FileManager.default.removeItem(at: presents)
    }

    public func summary() -> SessionSummary? {
        gameplay().flatMap(summary)
    }

    public func report() -> SessionReport? {
        gameplay().flatMap(SessionReport.init)
    }

    /// Both at once: reading the log of a long session is most of the work.
    public func results() -> (summary: SessionSummary, report: SessionReport)? {
        guard let table = gameplay(), let summary = summary(of: table), let report = SessionReport(table) else { return nil }
        return (summary, report)
    }

    /// The frames without the first seconds, which are loading and window creation.
    private func gameplay() -> CSVTable? {
        guard var table = CSVTable(frames) else { return nil }
        table.removeFirst(min(120, table.count / 4))
        return table
    }

    private func summary(of table: CSVTable) -> SessionSummary? {
        guard let stamps = table["t_ns"], stamps.count > 60, let first = stamps.first, let last = stamps.last else { return nil }

        let frametimes = zip(stamps, stamps.dropFirst()).map { ($1 - $0) / 1e6 }.sorted()
        let mean = frametimes.reduce(0, +) / Double(frametimes.count)

        var delays: [Double] = []
        if let shown = CSVTable(presents), let numbers = shown["seq"], let encoded = shown["encoded_s"], let presented = shown["presented_s"],
            let ids = table["frame"], let toEncode = table["present_to_encode_ns"]
        {
            var onGlass: [Double: Double] = [:]
            onGlass.reserveCapacity(numbers.count)
            for index in numbers.indices where presented[index] > 0 {
                onGlass[numbers[index]] = (presented[index] - encoded[index]) * 1000
            }
            for index in ids.indices {
                guard let delay = onGlass[ids[index]] else { continue }
                delays.append(toEncode[index] / 1e6 + delay)
            }
            delays.sort()
        }

        return SessionSummary(
            duration: (last - first) / 1e9,
            framesPerSecond: Double(frametimes.count) / ((last - first) / 1e9),
            frametimeP99: Self.percentile(frametimes, 0.99),
            hitches: frametimes.count { $0 > 2 * mean },
            presentToDisplay: delays.isEmpty ? nil : Self.percentile(delays, 0.5)
        )
    }

    private static func percentile(_ sorted: [Double], _ p: Double) -> Double {
        sorted[min(sorted.count - 1, Int((Double(sorted.count - 1) * p).rounded()))]
    }
}

/// Numbers by column. An evening of play is a million rows, so they are never kept as text or as one dictionary each.
struct CSVTable {
    private let names: [String: Int]
    private var columns: [[Double]]

    var count: Int { columns.first?.count ?? 0 }

    subscript(name: String) -> [Double]? { names[name].map { columns[$0] } }

    /// The last line is left out when it is incomplete, which is how a game that was ended leaves the file.
    init?(_ url: URL) {
        guard let data = try? Data(contentsOf: url, options: .mappedIfSafe),
            let end = data.firstIndex(of: UInt8(ascii: "\n"))
        else { return nil }
        // The frame log comes from the Windows side, with \r\n.
        let header = String(decoding: data[..<end], as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
            .split(separator: ",").map(String.init)
        names = Dictionary(header.enumerated().map { ($1, $0) }, uniquingKeysWith: { first, _ in first })
        let width = header.count
        var columns = [[Double]](repeating: [], count: width)
        var row = [Double](repeating: 0, count: width)
        data[(end + 1)...].withUnsafeBytes { bytes in
            var column = 0
            var whole = 0.0, scale = 0.0, isNegative = false
            for byte in bytes {
                switch byte {
                case UInt8(ascii: "0")...UInt8(ascii: "9"):
                    whole = whole * 10 + Double(byte - UInt8(ascii: "0"))
                    scale *= 10
                case UInt8(ascii: "."): scale = 1
                case UInt8(ascii: "-"): isNegative = true
                case UInt8(ascii: ","), UInt8(ascii: "\n"):
                    if column < width { row[column] = (isNegative ? -whole : whole) / (scale > 0 ? scale : 1) }
                    column += 1
                    (whole, scale, isNegative) = (0, 0, false)
                    guard byte == UInt8(ascii: "\n") else { continue }
                    if column == width {
                        for index in 0..<width { columns[index].append(row[index]) }
                    }
                    column = 0
                default: break
                }
            }
        }
        self.columns = columns
    }

    mutating func removeFirst(_ count: Int) {
        for index in columns.indices { columns[index].removeFirst(count) }
    }
}

public struct SessionSummary: Sendable, Codable, Equatable {
    /// Seconds measured.
    public let duration: Double
    public let framesPerSecond: Double
    /// Milliseconds.
    public let frametimeP99: Double
    /// Frames that took more than twice the average.
    public let hitches: Int
    /// Median, in milliseconds, from the game handing over the frame to it appearing on the screen.
    public let presentToDisplay: Double?
}
