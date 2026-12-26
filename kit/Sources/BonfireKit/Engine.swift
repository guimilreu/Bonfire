import Foundation

public enum BonfireError: Error, CustomStringConvertible {
    case engineNotFound
    case rosettaMissing
    case fileNotFound(String)
    case prefixSetupFailed(Int32)
    case steamInstallFailed(Int32)

    public var description: String {
        switch self {
        case .engineNotFound:
            "Engine not found. Run runtime/scripts/build-all.sh or set BONFIRE_ENGINE to the path of the engine."
        case .rosettaMissing:
            "Bonfire needs Rosetta. Open Terminal, run softwareupdate --install-rosetta, and open Bonfire again."
        case .fileNotFound(let path):
            "File not found: \(path)"
        case .prefixSetupFailed(let code):
            "Creating the prefix failed (code \(code))."
        case .steamInstallFailed(let code):
            "Installing Steam failed (code \(code))."
        }
    }
}

/// A Wine installation with DXMT built in.
public struct Engine: Sendable {
    public let root: URL

    public var wine: URL { root.appending(path: "bin/wine") }
    public var wineserver: URL { root.appending(path: "bin/wineserver") }
    public var libraryPath: String { root.appending(path: "lib").path }

    public init(root: URL) {
        self.root = root
    }

    /// Order: BONFIRE_ENGINE, the engine inside the app, then `runtime/dist` going up from the executable
    /// (development checkout).
    public static func locate() throws -> Engine {
        let fm = FileManager.default
        // The whole engine is x86_64, and macOS does not come with what runs it.
        guard fm.fileExists(atPath: "/Library/Apple/usr/libexec/oah/libRosettaRuntime") else { throw BonfireError.rosettaMissing }
        if let path = ProcessInfo.processInfo.environment["BONFIRE_ENGINE"] {
            let engine = Engine(root: URL(fileURLWithPath: path))
            guard fm.isExecutableFile(atPath: engine.wine.path) else { throw BonfireError.engineNotFound }
            return engine
        }
        // Installed app: the engine is inside the bundle itself.
        if let bundled = Bundle.main.resourceURL.map({ Engine(root: $0.appending(path: "engine")) }),
            fm.isExecutableFile(atPath: bundled.wine.path)
        {
            return bundled
        }
        var dir = Bundle.main.executableURL?.resolvingSymlinksInPath().deletingLastPathComponent()
        while let current = dir, current.path != "/" {
            let engine = Engine(root: current.appending(path: "runtime/dist"))
            if fm.isExecutableFile(atPath: engine.wine.path) { return engine }
            dir = current.deletingLastPathComponent()
        }
        throw BonfireError.engineNotFound
    }
}
