import Foundation

/// How DXMT presents the frames of a game.
public struct GraphicsProfile: Codable, Equatable, Sendable {
    public enum Latency: String, Codable, CaseIterable, Sendable {
        /// A queue of 1 frame, 2 drawables, and Present held until a drawable is free.
        case lowest
        /// A queue of 2 frames: a little more delay in exchange for slack when the GPU is under pressure.
        case balanced
        /// The original behavior of DXMT, for games that misbehave with the other two.
        case compatible
    }

    public var latency: Latency = .lowest
    /// Frames per second; 0 means no limit.
    public var frameLimit = 0

    public init() {}

    // Tolerant like Preferences: a profile saved before a setting existed keeps the rest.
    public init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        latency = try values.decodeIfPresent(Latency.self, forKey: .latency) ?? .lowest
        frameLimit = try values.decodeIfPresent(Int.self, forKey: .frameLimit) ?? 0
    }

    /// Lines in the format of the DXMT configuration file.
    public var configLines: [String] {
        var lines: [String]
        switch latency {
        case .lowest:
            lines = ["d3d11.maxFrameLatency=1", "d3d11.waitForDrawable=True", "d3d11.maxDrawableCount=2"]
        case .balanced:
            lines = ["d3d11.maxFrameLatency=2", "d3d11.waitForDrawable=False", "d3d11.maxDrawableCount=3"]
        case .compatible:
            lines = ["d3d11.maxFrameLatency=3", "d3d11.waitForDrawable=False", "d3d11.maxDrawableCount=3"]
        }
        lines.append("d3d11.preferredMaxFrameRate=\(frameLimit)")
        return lines
    }
}

public enum Look: String, Codable, Sendable {
    case system, light, dark
}

/// Everything the user chose in the launcher, kept in a single file.
public struct Preferences: Codable, Equatable, Sendable {
    public var favorites: Set<Int> = []
    public var hidden: Set<Int> = []
    public var profiles: [Int: GraphicsProfile] = [:]
    public var opensFullScreen = true
    public var showsPerformanceHUD = false
    public var playsSounds = true
    public var look = Look.system

    private static let url = Storage.root.appending(path: "preferences.json")
    /// DXMT reads this file; games find it through the DXMT_CONFIG_FILE variable of Steam.
    static let graphicsConfigURL = Storage.root.appending(path: "dxmt.conf")

    public init() {}

    // Tolerant decoding: a new preference missing from an old file takes its default instead of resetting everything.
    public init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        favorites = try values.decodeIfPresent(Set<Int>.self, forKey: .favorites) ?? []
        hidden = try values.decodeIfPresent(Set<Int>.self, forKey: .hidden) ?? []
        profiles = try values.decodeIfPresent([Int: GraphicsProfile].self, forKey: .profiles) ?? [:]
        opensFullScreen = try values.decodeIfPresent(Bool.self, forKey: .opensFullScreen) ?? true
        showsPerformanceHUD = try values.decodeIfPresent(Bool.self, forKey: .showsPerformanceHUD) ?? false
        playsSounds = try values.decodeIfPresent(Bool.self, forKey: .playsSounds) ?? true
        look = try values.decodeIfPresent(Look.self, forKey: .look) ?? .system
    }

    public static func load() -> Preferences {
        guard let data = try? Data(contentsOf: url), let saved = try? JSONDecoder().decode(Preferences.self, from: data)
        else { return Preferences() }
        return saved
    }

    public func save() {
        try? FileManager.default.createDirectory(at: Self.url.deletingLastPathComponent(), withIntermediateDirectories: true)
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        try? encoder.encode(self).write(to: Self.url, options: .atomic)
    }

    public func profile(for game: Game) -> GraphicsProfile {
        profiles[game.id] ?? GraphicsProfile()
    }

    /// Rewrites the DXMT file: the default profile at the top, and a section for each executable of an adjusted game.
    public func writeGraphicsConfig(games: [Game]) {
        var lines = GraphicsProfile().configLines
        for game in games {
            guard let profile = profiles[game.id], profile != GraphicsProfile() else { continue }
            for executable in game.executables {
                lines.append("")
                lines.append("[\(executable)]")
                lines += profile.configLines
            }
        }
        try? FileManager.default.createDirectory(
            at: Self.graphicsConfigURL.deletingLastPathComponent(), withIntermediateDirectories: true
        )
        try? (lines.joined(separator: "\n") + "\n").write(to: Self.graphicsConfigURL, atomically: true, encoding: .utf8)
    }
}
