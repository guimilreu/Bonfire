import Foundation

/// The two CSVs that DXMT writes during a game session.
public struct SessionLog: Sendable {
    public let folder: URL

    public static let current = SessionLog(folder: URL.applicationSupportDirectory.appending(path: "Bonfire/sessions"))

    public var frames: URL { folder.appending(path: "frames.csv") }
    public var presents: URL { folder.appending(path: "presents.csv") }

    /// The frame log is opened on the Windows side of DXMT, which only understands paths with a drive letter.
    var windowsFramesPath: String {
        "Z:" + frames.path.replacingOccurrences(of: "/", with: "\\")
    }

    public func remove() {
        try? FileManager.default.removeItem(at: frames)
        try? FileManager.default.removeItem(at: presents)
    }

    public func summary() -> SessionSummary? {
        guard let framesText = try? String(contentsOf: frames, encoding: .utf8) else { return nil }
        let rows = Self.rows(framesText)
        // The first seconds are loading and window creation, not gameplay.
        let skip = min(120, rows.count / 4)
        let stamps = rows.dropFirst(skip).compactMap { Double($0["t_ns"] ?? "") }
        guard stamps.count > 60, let first = stamps.first, let last = stamps.last else { return nil }

        let frametimes = zip(stamps, stamps.dropFirst()).map { ($1 - $0) / 1e6 }.sorted()
        let mean = frametimes.reduce(0, +) / Double(frametimes.count)

        var delays: [Double] = []
        if let presentsText = try? String(contentsOf: presents, encoding: .utf8) {
            var shown: [Int: Double] = [:]
            for row in Self.rows(presentsText) {
                guard let seq = Int(row["seq"] ?? ""), let encoded = Double(row["encoded_s"] ?? ""),
                    let presented = Double(row["presented_s"] ?? ""), presented > 0
                else { continue }
                shown[seq] = (presented - encoded) * 1000
            }
            for row in rows.dropFirst(skip) {
                guard let frame = Int(row["frame"] ?? ""), let onGlass = shown[frame],
                    let toEncode = Double(row["present_to_encode_ns"] ?? "")
                else { continue }
                delays.append(toEncode / 1e6 + onGlass)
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

    private static func rows(_ text: String) -> [[String: String]] {
        // The frame log comes from the Windows side with \r\n, which is a single character in Swift.
        var lines = text.split(whereSeparator: \.isNewline)
        guard !lines.isEmpty else { return [] }
        let header = lines.removeFirst().split(separator: ",").map(String.init)
        return lines.map { line in
            Dictionary(zip(header, line.split(separator: ",").map(String.init)), uniquingKeysWith: { first, _ in first })
        }
    }

    private static func percentile(_ sorted: [Double], _ p: Double) -> Double {
        sorted[min(sorted.count - 1, Int((Double(sorted.count - 1) * p).rounded()))]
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
