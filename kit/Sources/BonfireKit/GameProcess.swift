import Foundation

public enum GameProcess {
    /// Variable with the identity of what Bonfire opened. Everything a program opens inherits it, so a game is found
    /// even when it was a launcher in another folder that opened it.
    static let tagVariable = "BONFIRE_GAME"
    /// Variable of our Wine with the executables that its own Direct3D 8 and 9 draw instead of DXVK, or "*" for all.
    static let safeRendererVariable = "BONFIRE_WINED3D"

    static func environment(engine: Engine, prefix: Prefix) -> [String: String] {
        var env = ProcessInfo.processInfo.environment
        env["WINEPREFIX"] = prefix.url.path
        // Wine opens FreeType by name, so the lib folder of the engine has to be in the search path.
        env["DYLD_FALLBACK_LIBRARY_PATH"] = "\(engine.libraryPath):/usr/local/lib:/usr/lib"
        if env["WINEDEBUG"] == nil {
            env["WINEDEBUG"] = "-all"
        }
        // Without these components in the engine, Wine opens a download dialog on every prefix update.
        // Mono comes from build-mono.sh; the engine does not include Gecko (embedded HTML).
        var disabled = ["mshtml"]
        if !FileManager.default.fileExists(atPath: engine.root.appending(path: "share/wine/mono").path) {
            disabled.append("mscoree")
        }
        let existing = env["WINEDLLOVERRIDES"].map { $0 + ";" } ?? ""
        env["WINEDLLOVERRIDES"] = existing + disabled.joined(separator: ",") + "=d"
        // Threads wait for each other inside the game instead of asking the wineserver. Every process of a prefix has
        // to agree on this. An engine without the msync patch ignores it.
        if env["WINEMSYNC"] == nil {
            env["WINEMSYNC"] = "1"
        }
        // Lowest latency profile by default. In the probe it cut the time from Present to the screen from 68 to 19 ms.
        env.merge(GraphicsProfile().configVariables) { current, _ in current }
        env["DXVK_LOG_LEVEL"] = env["DXVK_LOG_LEVEL"] ?? "none"
        return env
    }

    /// The environment for playing: also measures the session, remembers what the games draw with in `cache`, and shows
    /// the overlay when the user wants it.
    static func playEnvironment(engine: Engine, prefix: Prefix, cache: URL) throws -> [String: String] {
        var env = environment(engine: engine, prefix: prefix)
        let logs = SessionLog.current
        try FileManager.default.createDirectory(at: logs.folder, withIntermediateDirectories: true)
        env["DXMT_FRAME_LOG"] = Storage.windowsPath(logs.frames)
        env["DXMT_PRESENT_LOG"] = logs.presents.path
        // Neither of the two creates the folder.
        try FileManager.default.createDirectory(at: cache, withIntermediateDirectories: true)
        env["DXMT_PIPELINE_CACHE_PATH"] = Storage.windowsPath(cache)
        env["DXVK_STATE_CACHE_PATH"] = Storage.windowsPath(cache)
        if Preferences.load().showsPerformanceHUD {
            env["MTL_HUD_ENABLED"] = "1"
        }
        return env
    }

    /// Runs the executable until it exits and returns its exit code.
    public static func run(executable: URL, arguments: [String], engine: Engine, prefix: Prefix) throws -> Int32 {
        let process = try start(
            executable: executable, arguments: arguments, engine: engine, environment: environment(engine: engine, prefix: prefix)
        )
        process.waitUntilExit()
        return process.terminationStatus
    }

    /// Opens an added game and returns at once. It shares the prefix with Steam, so that both agree on how it is set up.
    @discardableResult
    public static func start(_ game: AddedGame, engine: Engine, profile: GraphicsProfile) throws -> Process {
        var env = try playEnvironment(engine: engine, prefix: SteamLibrary.prefix, cache: game.cacheFolder)
        // Straight to this process: a section of the shared file would also reach a Steam game whose executable has the
        // same name, and miss a game that is opened by its launcher.
        env.merge(profile.configVariables) { _, new in new }
        env[safeRendererVariable] = profile.oldDirect3D == .safe ? "*" : nil
        env[tagVariable] = String(game.id)
        return try start(
            executable: game.executable, arguments: AddedGame.split(game.arguments), engine: engine, environment: env, isQuiet: true
        )
    }

    private static func start(
        executable: URL, arguments: [String], engine: Engine, environment: [String: String], isQuiet: Bool = false
    ) throws -> Process {
        guard FileManager.default.fileExists(atPath: executable.path) else {
            throw BonfireError.fileNotFound(executable.path)
        }
        let process = Process()
        process.executableURL = engine.wine
        process.arguments = [executable.path] + arguments
        process.environment = environment
        // Many games load files relative to their own folder.
        process.currentDirectoryURL = executable.deletingLastPathComponent()
        if isQuiet {
            process.standardOutput = FileHandle.nullDevice
            process.standardError = FileHandle.nullDevice
        }
        try process.run()
        return process
    }

    // MARK: Installers

    private static let installerTag = "installer"

    /// Runs a setup program until its window closes, and returns the programs that it installed.
    public static func install(_ installer: URL, engine: Engine, prefix: Prefix = SteamLibrary.prefix) throws -> [GameFolder.Candidate] {
        let before = prefix.programs()
        var env = environment(engine: engine, prefix: prefix)
        env[tagVariable] = installerTag
        try start(executable: installer, arguments: [], engine: engine, environment: env, isQuiet: true).waitUntilExit()
        // Some installers unpack another one and leave it working alone.
        while !processIDs(tag: installerTag).isEmpty {
            Thread.sleep(forTimeInterval: 0.5)
        }
        // The date of the change also finds a game that was installed again over itself.
        let new = Set(prefix.programs().filter { before[$0.key] != $0.value }.keys)
        guard var folder = new.first?.deletingLastPathComponent() else { return [] }
        while !new.allSatisfy({ $0.path.hasPrefix(folder.path + "/") }) {
            folder.deleteLastPathComponent()
        }
        return GameFolder.candidates(in: folder) { new.contains($0) }
    }

    public static func stopInstaller() {
        stop(tag: installerTag)
    }

    // MARK: Running

    static func processIDs(tag: String) -> [pid_t] {
        RunningProcesses.all().filter { $0.value == tag && !isService($0.command) }.map(\.id)
    }

    /// The first program of a prefix also opens the services of Windows and of stores, which stay after it.
    static func isService(_ command: String) -> Bool {
        let command = command.lowercased()
        return command.hasPrefix(#"c:\windows\"#) && !command.contains("msiexec") || command.contains(#"\common files\"#)
    }

    static func stop(tag: String) {
        for pid in processIDs(tag: tag) {
            kill(pid, SIGTERM)
        }
    }
}
