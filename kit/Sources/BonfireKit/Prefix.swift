import Foundation

/// A Wine prefix directory (the "C: drive" of a game).
public struct Prefix: Sendable {
    public let url: URL

    public init(name: String) {
        url = URL.applicationSupportDirectory.appending(path: "Bonfire/prefixes/\(name)")
    }

    public var exists: Bool {
        FileManager.default.fileExists(atPath: url.appending(path: "system.reg").path)
    }

    public func create(using engine: Engine) throws {
        try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        let env = GameProcess.environment(engine: engine, prefix: self)

        let boot = Process()
        boot.executableURL = engine.wine
        boot.arguments = ["wineboot", "--init"]
        boot.environment = env
        try boot.run()
        boot.waitUntilExit()
        guard boot.terminationStatus == 0 else { throw BonfireError.prefixSetupFailed(boot.terminationStatus) }

        // wineboot returns before wineserver writes the registry to disk.
        let wait = Process()
        wait.executableURL = engine.wineserver
        wait.arguments = ["-w"]
        wait.environment = env
        try wait.run()
        wait.waitUntilExit()
    }
}
