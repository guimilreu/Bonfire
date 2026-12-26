import Foundation

/// Where Bonfire keeps everything it writes. BONFIRE_HOME moves it, so that tests never touch the real one.
public enum Storage {
    /// For one test: the variable would move the files of the others that run at the same time.
    @TaskLocal static var home: URL?

    public static var root: URL {
        if let home { return home }
        if let home = ProcessInfo.processInfo.environment["BONFIRE_HOME"] { return URL(fileURLWithPath: home) }
        #if DEBUG
            // A test that forgets the variable would write over the library of whoever runs it.
            precondition(!["swiftpm-testing-helper", "xctest"].contains(ProcessInfo.processInfo.processName), "BONFIRE_HOME is not set")
        #endif
        return URL.applicationSupportDirectory.appending(path: "Bonfire")
    }

    /// What can be made again: the effects that each game draws with.
    static var cache: URL { root.appending(path: "cache") }

    /// What runs on the Windows side only understands paths with a drive letter.
    static func windowsPath(_ url: URL) -> String {
        "Z:" + url.path.replacingOccurrences(of: "/", with: "\\")
    }
}

/// A Wine prefix directory (the "C: drive" of a game).
public struct Prefix: Sendable {
    public let url: URL

    public init(name: String) {
        url = Storage.root.appending(path: "prefixes/\(name)")
    }

    public var exists: Bool {
        FileManager.default.fileExists(atPath: url.appending(path: "system.reg").path)
    }

    /// The programs installed in the drive, with the date of the last change of each. Those of Windows and of Steam are
    /// left out.
    func programs() -> [URL: Date] {
        let drive = url.appending(path: "drive_c")
        let skipped = [drive.appending(path: "windows"), drive.appending(path: "Program Files (x86)/Steam")]
        let programs = GameFolder.executables(in: drive, skipping: Set(skipped.map(\.standardizedFileURL.path)))
            .filter { !$0.url.path.contains("/AppData/Local/Temp/") }
            .map { ($0.url, (try? $0.url.resourceValues(forKeys: [.attributeModificationDateKey]).attributeModificationDate) ?? .distantPast) }
        return Dictionary(programs, uniquingKeysWith: { first, _ in first })
    }

    // MARK: Controllers

    private static let sonyDevices = #"System\CurrentControlSet\Services\WineBus\Devices\054C"#

    /// What the registry on disk says. Only Bonfire changes it, and always with Windows closed afterwards.
    var usesNativePlayStationController: Bool {
        guard let registry = try? Data(contentsOf: url.appending(path: "system.reg"), options: .mappedIfSafe),
            // Without the start of the name: Windows ignores its case, and Wine itself writes it as `winebus`.
            let start = registry.range(of: Data(#"us\\Devices\\054C]"#.utf8))
        else { return false }
        let end = registry.range(of: Data("\n[".utf8), in: start.upperBound..<registry.endIndex)?.lowerBound ?? registry.endIndex
        return registry.range(of: Data(#""Hidraw"=dword:00000001"#.utf8), in: start.upperBound..<end) != nil
    }

    /// With the raw device, the few games that know a PlayStation controller show its buttons and use its touchpad and
    /// triggers. All the others only see it as an Xbox controller, which is what Wine makes of it without this.
    func setNativePlayStationController(_ isOn: Bool, engine: Engine) throws {
        // The driver reads this when Windows starts, so Windows closes before and after.
        try close(engine)
        let process = Process()
        process.executableURL = engine.wine
        process.arguments = ["reg", "add", #"HKLM\"# + Self.sonyDevices, "/v", "Hidraw", "/t", "REG_DWORD", "/d", isOn ? "1" : "0", "/f"]
        process.environment = GameProcess.environment(engine: engine, prefix: self)
        process.standardOutput = FileHandle.nullDevice
        process.standardError = FileHandle.nullDevice
        try process.run()
        process.waitUntilExit()
        try close(engine)
    }

    /// Ends every program in the prefix, and returns when the registry is on disk.
    private func close(_ engine: Engine) throws {
        let process = Process()
        process.executableURL = engine.wineserver
        process.arguments = ["-k"]
        process.environment = GameProcess.environment(engine: engine, prefix: self)
        try process.run()
        process.waitUntilExit()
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
