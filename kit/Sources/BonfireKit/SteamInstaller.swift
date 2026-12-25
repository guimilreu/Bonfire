import Foundation

/// Installs Steam for Windows into a prefix, without its setup wizard.
public struct SteamInstaller: Sendable {
    public enum Step: Sendable {
        case downloading
        case preparingPrefix
        case installing
    }

    private static let installerURL = URL(string: "https://cdn.cloudflare.steamstatic.com/client/installer/SteamSetup.exe")!

    public let engine: Engine
    public let prefix: Prefix

    public init(engine: Engine, prefix: Prefix = SteamLibrary.prefix) {
        self.engine = engine
        self.prefix = prefix
    }

    public func install(progress: @Sendable (Step) -> Void) async throws {
        progress(.downloading)
        let (downloaded, _) = try await URLSession.shared.download(from: Self.installerURL)
        // Wine decides how to open the file from its extension.
        let installer = downloaded.deletingLastPathComponent().appending(path: "SteamSetup.exe")
        try? FileManager.default.removeItem(at: installer)
        try FileManager.default.moveItem(at: downloaded, to: installer)
        defer { try? FileManager.default.removeItem(at: installer) }

        if !prefix.exists {
            progress(.preparingPrefix)
            try prefix.create(using: engine)
        }
        progress(.installing)
        let status = try GameProcess.run(executable: installer, arguments: ["/S"], engine: engine, prefix: prefix)
        guard status == 0 else { throw BonfireError.steamInstallFailed(status) }
    }
}
