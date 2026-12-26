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
    public func start() async throws {
        guard !isRunning else { return }
        try applyControllerChoice(Preferences.load())
        try launch(arguments: [])
    }

    // MARK: Settings that are read once

    /// True when Steam has to start again for this game to get what its settings say: games inherit the environment that
    /// Steam started with, and Windows reads how to treat controllers when it starts.
    public func needsRestart(for game: Game, preferences: Preferences, games: [Game]) -> Bool {
        let steam = RunningProcesses.all(reading: GameProcess.safeRendererVariable).first(where: Self.isSteam)
        guard let steam else { return false }
        if preferences.usesNativePlayStationController != SteamLibrary.prefix.usesNativePlayStationController { return true }
        return game.added == nil && Self.differs(steam.value ?? "", preferences.safeRendererList(games: games), for: game)
    }

    /// Only what this game gets matters: a change for another game does not have to interrupt anything now.
    static func differs(_ current: String, _ wanted: String, for game: Game) -> Bool {
        func mine(_ list: String) -> Set<String> {
            Set(list.lowercased().split(separator: ";").map(String.init)).intersection(game.executables.map { $0.lowercased() })
        }
        return mine(current) != mine(wanted)
    }

    /// Closes Steam when `needsRestart` says so. A Steam game brings it back, and for the others it comes back here.
    public func applySettings(for game: Game, preferences: Preferences, games: [Game]) async throws {
        guard needsRestart(for: game, preferences: preferences, games: games) else {
            try applyControllerChoice(preferences)
            return
        }
        await stopSteam()
        try applyControllerChoice(preferences)
        if game.added != nil { try await start() }
    }

    private func applyControllerChoice(_ preferences: Preferences) throws {
        let prefix = SteamLibrary.prefix
        guard prefix.exists, prefix.usesNativePlayStationController != preferences.usesNativePlayStationController,
            // Windows closes to read it again, and a game or an installer would close with it.
            !RunningProcesses.all().contains(where: { process in
                process.value != nil && !GameProcess.isService(process.command)
                    || process.command.lowercased().contains(#"\steamapps\common\"#)
            })
        else { return }
        try prefix.setNativePlayStationController(preferences.usesNativePlayStationController, engine: engine)
    }

    // MARK: Games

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
        if let added = game.added { return GameProcess.processIDs(tag: String(added.id)) }
        guard let folder = game.installFolder else { return [] }
        return Self.processIDs(matching: [#"\steamapps\common\"# + folder + #"\"#])
    }

    /// With Steam already running, a second `steam.exe` only hands it the argument and exits.
    private func launch(arguments: [String]) throws {
        let process = Process()
        process.executableURL = engine.wine
        process.arguments = [library.executable.path] + arguments
        // Games inherit the environment of Steam, so everything they need is set here.
        var env = try GameProcess.playEnvironment(engine: engine, prefix: SteamLibrary.prefix, cache: SteamLibrary.cacheFolder)
        // The profile of each game comes from the file; the one-line variables would apply to all of them and win over it.
        env["DXMT_CONFIG"] = nil
        env["DXVK_CONFIG"] = nil
        env["DXMT_CONFIG_FILE"] = Storage.windowsPath(Preferences.graphicsConfigURL)
        env["DXVK_CONFIG_FILE"] = Storage.windowsPath(Preferences.graphicsConfigURL)
        let safe = Preferences.load().safeRendererList(games: library.games())
        env[GameProcess.safeRendererVariable] = safe.isEmpty ? nil : safe
        process.environment = env
        process.currentDirectoryURL = library.root
        process.standardOutput = FileHandle.nullDevice
        process.standardError = FileHandle.nullDevice
        try process.run()
    }

    private static func isSteam(_ process: RunningProcesses.Program) -> Bool {
        let command = process.command.lowercased()
        return steamFragments.contains { command.contains($0.lowercased()) }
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
    /// `value` is that of one variable in the environment of the process.
    typealias Program = (id: pid_t, command: String, value: String?)

    static func all(reading variable: String = GameProcess.tagVariable) -> [Program] {
        var ids = [pid_t](repeating: 0, count: Int(proc_listallpids(nil, 0)) + 64)
        let count = proc_listallpids(&ids, Int32(ids.count * MemoryLayout<pid_t>.size))
        var buffer = [UInt8](repeating: 0, count: Int(ARG_MAX))
        return ids.prefix(Int(max(count, 0))).compactMap { id in
            arguments(of: id, reading: variable, buffer: &buffer).map { (id, $0.command, $0.value) }
        }
    }

    private static func arguments(of id: pid_t, reading variable: String, buffer: inout [UInt8]) -> (command: String, value: String?)? {
        var query = [CTL_KERN, KERN_PROCARGS2, id]
        var size = buffer.count
        guard sysctl(&query, 3, &buffer, &size, nil, 0) == 0 else { return nil }
        return read(buffer[..<min(size, buffer.count)], variable)
    }

    /// The arguments joined by spaces, as `ps` shows them; nil for a process that runs no `.exe`.
    static func read(_ bytes: ArraySlice<UInt8>, _ variable: String) -> (command: String, value: String?)? {
        guard bytes.count > MemoryLayout<Int32>.size else { return nil }
        let argumentCount = Int(max(bytes.withUnsafeBytes { $0.loadUnaligned(as: Int32.self) }, 1))
        // After the count come the path of the executable, padding, the arguments, and the environment, all ended by zeros.
        let text = bytes.dropFirst(MemoryLayout<Int32>.size)
        // Most processes are not from Wine; reading their arguments would be the slowest part.
        let isWindows = text.withUnsafeBytes { bytes in ".exe".withCString { memmem(bytes.baseAddress!, bytes.count, $0, 4) } } != nil
        guard isWindows else { return nil }
        let afterPath = text.drop { $0 != 0 }.drop { $0 == 0 }
        let command = afterPath.split(separator: 0, maxSplits: argumentCount, omittingEmptySubsequences: false)
            .prefix(argumentCount)
            .map { String(decoding: $0, as: UTF8.self) }
            .joined(separator: " ")
        // Wine moves the arguments of its processes, so where the environment starts is not certain.
        let marker = Array("\(variable)=".utf8)
        let found = afterPath.split(separator: 0).first { $0.starts(with: marker) }
        return (command, found.map { String(decoding: $0.dropFirst(marker.count), as: UTF8.self) })
    }
}
