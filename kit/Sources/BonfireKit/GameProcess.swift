import Foundation

public enum GameProcess {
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
        if env["DXMT_CONFIG"] == nil {
            env["DXMT_CONFIG"] = GraphicsProfile().configLines.joined(separator: ";")
        }
        return env
    }

    /// Runs the executable until it exits and returns its exit code.
    public static func run(executable: URL, arguments: [String], engine: Engine, prefix: Prefix) throws -> Int32 {
        guard FileManager.default.fileExists(atPath: executable.path) else {
            throw BonfireError.fileNotFound(executable.path)
        }
        let process = Process()
        process.executableURL = engine.wine
        process.arguments = [executable.path] + arguments
        process.environment = environment(engine: engine, prefix: prefix)
        // Many games load files relative to their own folder.
        process.currentDirectoryURL = executable.deletingLastPathComponent()
        try process.run()
        process.waitUntilExit()
        return process.terminationStatus
    }
}
