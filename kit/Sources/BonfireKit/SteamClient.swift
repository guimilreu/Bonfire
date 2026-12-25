import Foundation

/// Controls Steam for Windows and the games it opens.
public struct SteamClient: Sendable {
    public let engine: Engine
    public let library: SteamLibrary

    public init(engine: Engine, library: SteamLibrary = SteamLibrary()) {
        self.engine = engine
        self.library = library
    }

    /// Steam shows up in `ps` with a Windows path or, right after we open it, with the macOS one.
    private static let steamFragments = [#"\Steam\steam.exe"#, "/Steam/steam.exe"]

    public var isRunning: Bool {
        Self.steamFragments.contains { !Self.processIDs(matching: $0).isEmpty }
    }

    /// Starts Steam if it is not running yet. Does not wait for sign-in.
    public func start() throws {
        guard !isRunning else { return }
        try launch(arguments: [])
    }

    public func play(_ game: Game) throws {
        try launch(arguments: ["steam://rungameid/\(game.id)"])
    }

    /// Opens the Steam install dialog; the user confirms there.
    public func install(_ game: Game) throws {
        try launch(arguments: ["steam://install/\(game.id)"])
    }

    /// Opens the Steam uninstall confirmation; Steam is what deletes the files.
    public func uninstall(_ game: Game) throws {
        try launch(arguments: ["steam://uninstall/\(game.id)"])
    }

    /// Asks Steam to close and, if it does not, ends its processes.
    public func stopSteam() async {
        guard isRunning else { return }
        try? launch(arguments: ["-shutdown"])
        for _ in 0..<20 where isRunning {
            try? await Task.sleep(for: .seconds(1))
        }
        for fragment in Self.steamFragments + ["steamwebhelper.exe", "steamservice.exe"] {
            for pid in Self.processIDs(matching: fragment) {
                kill(pid, SIGTERM)
            }
        }
    }

    public func isRunning(_ game: Game) -> Bool {
        !processIDs(of: game).isEmpty
    }

    public func stop(_ game: Game) {
        for pid in processIDs(of: game) {
            kill(pid, SIGTERM)
        }
    }

    private func processIDs(of game: Game) -> [pid_t] {
        guard let folder = game.installFolder else { return [] }
        return Self.processIDs(matching: #"\steamapps\common\"# + folder + #"\"#)
    }

    /// With Steam already running, a second `steam.exe` only hands it the argument and exits.
    private func launch(arguments: [String]) throws {
        let process = Process()
        process.executableURL = engine.wine
        process.arguments = [library.executable.path] + arguments
        var env = GameProcess.environment(engine: engine, prefix: SteamLibrary.prefix)
        // Games inherit the environment of Steam, so session measurement is turned on here.
        let logs = SessionLog.current
        try FileManager.default.createDirectory(at: logs.folder, withIntermediateDirectories: true)
        env["DXMT_FRAME_LOG"] = logs.windowsFramesPath
        env["DXMT_PRESENT_LOG"] = logs.presents.path
        // The profile of each game comes from the file; the one-line variable would apply to all of them and win over it.
        env["DXMT_CONFIG"] = nil
        env["DXMT_CONFIG_FILE"] = "Z:" + Preferences.graphicsConfigURL.path.replacingOccurrences(of: "/", with: "\\")
        if Preferences.load().showsPerformanceHUD {
            env["MTL_HUD_ENABLED"] = "1"
        }
        process.environment = env
        process.currentDirectoryURL = library.root
        process.standardOutput = FileHandle.nullDevice
        process.standardError = FileHandle.nullDevice
        try process.run()
    }

    /// Wine processes show up in `ps` with the Windows path of the executable.
    private static func processIDs(matching fragment: String) -> [pid_t] {
        let ps = Process()
        ps.executableURL = URL(fileURLWithPath: "/bin/ps")
        ps.arguments = ["-axo", "pid=,command="]
        let pipe = Pipe()
        ps.standardOutput = pipe
        guard (try? ps.run()) != nil else { return [] }
        let output = String(decoding: pipe.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
        ps.waitUntilExit()
        return output.split(separator: "\n").compactMap { line in
            guard line.localizedCaseInsensitiveContains(fragment) else { return nil }
            return pid_t(line.trimmingCharacters(in: .whitespaces).prefix { $0.isNumber })
        }
    }
}
