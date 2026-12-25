import Foundation

/// Controls Steam for Windows and the games it opens.
public struct SteamClient: Sendable {
    public let engine: Engine
    public let library: SteamLibrary

    public init(engine: Engine, library: SteamLibrary = SteamLibrary()) {
        self.engine = engine
        self.library = library
    }

    /// Steam shows up with a Windows path or, right after we open it, with the macOS one.
    private static let steamFragments = [#"\Steam\steam.exe"#, "/Steam/steam.exe"]

    public var isRunning: Bool {
        !Self.processIDs(matching: Self.steamFragments).isEmpty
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
        for pid in Self.processIDs(matching: Self.steamFragments + ["steamwebhelper.exe", "steamservice.exe"]) {
            kill(pid, SIGTERM)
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
        return Self.processIDs(matching: [#"\steamapps\common\"# + folder + #"\"#])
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

    /// Wine processes carry the Windows path of the executable as their first argument.
    private static func processIDs(matching fragments: [String]) -> [pid_t] {
        let fragments = fragments.map { $0.lowercased() }
        return RunningProcesses.all().filter { process in
            let command = process.command.lowercased()
            return fragments.contains { command.contains($0) }
        }.map(\.id)
    }
}

/// The Windows programs of this user, read from the kernel. Starting `ps` instead takes a hundred times longer, and this
/// is asked again and again while a game runs.
enum RunningProcesses {
    static func all() -> [(id: pid_t, command: String)] {
        var ids = [pid_t](repeating: 0, count: Int(proc_listallpids(nil, 0)) + 64)
        let count = proc_listallpids(&ids, Int32(ids.count * MemoryLayout<pid_t>.size))
        var buffer = [UInt8](repeating: 0, count: Int(ARG_MAX))
        return ids.prefix(Int(max(count, 0))).compactMap { id in
            command(of: id, buffer: &buffer).map { (id, $0) }
        }
    }

    /// The arguments joined by spaces, as `ps` shows them; nil for a process of another user or one that runs no `.exe`.
    private static func command(of id: pid_t, buffer: inout [UInt8]) -> String? {
        var query = [CTL_KERN, KERN_PROCARGS2, id]
        var size = buffer.count
        guard sysctl(&query, 3, &buffer, &size, nil, 0) == 0, size > MemoryLayout<Int32>.size else { return nil }
        let argumentCount = buffer.withUnsafeBytes { $0.loadUnaligned(as: Int32.self) }
        // After the count come the path of the executable, padding, and the arguments, all ended by zeros.
        let text = buffer[MemoryLayout<Int32>.size..<size]
        // Most processes are not from Wine; reading their arguments would be the slowest part.
        let isWindows = text.withUnsafeBytes { bytes in ".exe".withCString { memmem(bytes.baseAddress!, bytes.count, $0, 4) } } != nil
        guard isWindows else { return nil }
        let afterPath = text.drop { $0 != 0 }.drop { $0 == 0 }
        return afterPath.split(separator: 0, maxSplits: Int(max(argumentCount, 1)), omittingEmptySubsequences: false)
            .prefix(Int(max(argumentCount, 1)))
            .map { String(decoding: $0, as: UTF8.self) }
            .joined(separator: " ")
    }
}
