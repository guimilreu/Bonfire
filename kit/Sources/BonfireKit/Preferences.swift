import Foundation

/// How the engine draws and presents the frames of a game.
public struct GraphicsProfile: Codable, Equatable, Sendable {
    public enum Latency: String, Codable, CaseIterable, Sendable {
        /// A queue of 1 frame, 2 drawables, and Present held until a drawable is free.
        case lowest
        /// A queue of 2 frames: a little more delay in exchange for slack when the GPU is under pressure.
        case balanced
        /// The original behavior of the translators, for games that misbehave with the other two.
        case compatible
    }

    /// What draws the games of Direct3D 8 and 9.
    public enum OldDirect3D: String, Codable, CaseIterable, Sendable {
        /// DXVK: about twice as fast.
        case fast
        /// The renderer of Wine: shorter stalls for a new effect, and right in some games where DXVK is not.
        case safe
    }

    public var latency: Latency = .lowest
    /// Frames per second; 0 means no limit.
    public var frameLimit = 0
    public var oldDirect3D: OldDirect3D = .fast
    /// Shows the game an NVIDIA card, so that it offers DLSS, which MetalFX then does.
    public var usesMetalFX = false

    public init() {}

    // Tolerant like Preferences: a profile saved before a setting existed keeps the rest.
    public init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        latency = try values.decodeIfPresent(Latency.self, forKey: .latency) ?? .lowest
        frameLimit = try values.decodeIfPresent(Int.self, forKey: .frameLimit) ?? 0
        oldDirect3D = try values.decodeIfPresent(OldDirect3D.self, forKey: .oldDirect3D) ?? .fast
        usesMetalFX = try values.decodeIfPresent(Bool.self, forKey: .usesMetalFX) ?? false
    }

    /// For the file: DXMT and DXVK read the same format, and each skips the names of the other.
    public var configLines: [String] { dxmtLines + dxvkLines }

    /// The same for one program, as variables. Each translator only gets its own options, because both ignore a variable
    /// of 260 characters or more.
    var configVariables: [String: String] {
        ["DXMT_CONFIG": dxmtLines.joined(separator: ";"), "DXVK_CONFIG": dxvkLines.joined(separator: ";")]
    }

    /// Direct3D 11 and 12.
    private var dxmtLines: [String] {
        let (queue, waits, drawables) =
            switch latency {
            case .lowest: (1, "True", 2)
            case .balanced: (2, "False", 3)
            case .compatible: (3, "False", 3)
            }
        return [
            "d3d11.maxFrameLatency=\(queue)", "d3d11.waitForDrawable=\(waits)", "d3d11.maxDrawableCount=\(drawables)",
            "d3d11.preferredMaxFrameRate=\(frameLimit)",
            "d3d12.maxFrameLatency=\(queue)", "d3d12.waitForDrawable=\(waits)", "d3d12.preferredMaxFrameRate=\(frameLimit)",
            "dxgi.enableNvext=\(usesMetalFX ? "True" : "False")",
        ]
    }

    /// Direct3D 8 and 9.
    private var dxvkLines: [String] {
        let (queue, waits, drawables) =
            switch latency {
            case .lowest: (1, "True", 2)
            case .balanced: (2, "False", 3)
            // Zero is what the game asks for.
            case .compatible: (0, "False", 0)
            }
        return [
            "d3d9.maxFrameLatency=\(queue)", "d3d9.numBackBuffers=\(drawables)", "d3d9.waitForDrawable=\(waits)",
            "d3d9.maxFrameRate=\(frameLimit)",
        ]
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
    public var usesNativePlayStationController = false

    private static var url: URL { Storage.root.appending(path: "preferences.json") }
    /// DXMT and DXVK read this file; games find it through the variables of Steam.
    static var graphicsConfigURL: URL { Storage.root.appending(path: "dxmt.conf") }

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
        usesNativePlayStationController = try values.decodeIfPresent(Bool.self, forKey: .usesNativePlayStationController) ?? false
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

    /// The executables of Steam games that the renderer of Wine draws, in the format of BONFIRE_WINED3D.
    func safeRendererList(games: [Game]) -> String {
        games.filter { $0.added == nil && profile(for: $0).oldDirect3D == .safe }.flatMap(\.executables).sorted().joined(separator: ";")
    }

    /// Rewrites the file of options: the default profile at the top, and a section for each executable of an adjusted game.
    public func writeGraphicsConfig(games: [Game]) {
        var lines = GraphicsProfile().configLines
        // An added game gets its profile when it opens.
        for game in games where game.added == nil {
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
