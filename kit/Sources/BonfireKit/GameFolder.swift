import Foundation

/// Finds out which program of a folder is the game, and what the game is called.
public enum GameFolder {
    public struct Candidate: Equatable, Sendable {
        public let executable: URL
        /// What the store that packed the game says about it; nil without that information.
        public var name: String?
        public var arguments = ""

        public init(executable: URL, name: String? = nil, arguments: String = "") {
            self.executable = executable
            self.name = name
            self.arguments = arguments
        }
    }

    public enum Kind: Sendable {
        case game, installer
        /// Not a Windows program, or one for DOS or 16-bit Windows, which this engine cannot open.
        case unsupported
    }

    /// Programs that come with games and are never the game.
    private static let helpers = [
        "unins", "redist", "dxsetup", "dxwebsetup", "directx", "dotnet", "oalinst", "physx", "xnafx", "prereq", "crashreport",
        "crashhandler", "crashpad", "crashsender", "crashdump", "bugreport", "bssndrpt", "errorreport", "sendrpt", "subprocess",
        "helper", "cleanup", "touchup", "easyanticheat", "battleye", "beservice", "ffmpeg", "pythonw", "updater", "patcher",
    ]
    private static let helperFolders: Set<String> = [
        "_commonredist", "commonredist", "_redist", "redist", "redistributables", "__installer", "directx", "dotnet", "vcredist",
        "prerequisites", "prereqs", "easyanticheat", "battleye", "monobleedingedge", "$pluginsdir",
    ]
    /// Part of the game, but not what someone wants to play. Offered only when there is nothing else.
    private static let tools = ["dedicated", "config", "settings", "editor", "benchmark", "modkit", "diagnostic"]

    private static let deepestLevel = 6
    /// A game has a few thousand files; this stops a search that started at the root of a disk.
    private static let mostFiles = 100_000

    /// The programs that could be the game, best guess first. Empty when the folder has none.
    public static func candidates(in folder: URL, where isIncluded: (URL) -> Bool = { _ in true }) -> [Candidate] {
        if let known = gogGame(in: folder), isIncluded(known.executable) { return [known] }

        let root = folder.standardizedFileURL
        let folderName = simplified(root.lastPathComponent)
        var games: [(url: URL, score: Int)] = []
        var tools: [(url: URL, score: Int)] = []
        var installers: [(url: URL, score: Int)] = []
        for (url, level) in executables(in: root) where isIncluded(url) {
            let stem = url.deletingPathExtension().lastPathComponent.lowercased()
            guard !helpers.contains(where: stem.contains), let program = PortableExecutable(url), !program.isLibrary else { continue }
            var score = -level * 2
            if program.is64Bit { score += 1 }
            if program.isWindowed { score += 3 }
            let name = simplified(stem)
            if !name.isEmpty, folderName.contains(name) || name.contains(folderName) { score += 6 }
            // Unity keeps the data of `Game.exe` in `Game_Data`.
            let data = url.deletingPathExtension().path + "_Data"
            if FileManager.default.fileExists(atPath: data) { score += 8 }
            if stem.contains("launcher") { score -= 4 }

            if isInstallerName(stem) {
                installers.append((url, score))
            } else if Self.tools.contains(where: stem.contains) {
                tools.append((url, score))
            } else {
                games.append((url, score))
            }
        }
        // Unreal puts a small `Game.exe` at the top that opens `Game-Win64-Shipping.exe`: one game, not two.
        let stems = Set(games.map { $0.url.deletingPathExtension().lastPathComponent.lowercased() })
        games.removeAll { game in
            let stem = game.url.deletingPathExtension().lastPathComponent.lowercased()
            return ["-win64-shipping", "-win32-shipping"].contains { stem.hasSuffix($0) && stems.contains(String(stem.dropLast($0.count))) }
        }
        let best = [games, tools, installers].first { !$0.isEmpty } ?? []
        return best.sorted { $0.score != $1.score ? $0.score > $1.score : $0.url.path < $1.url.path }
            .map { Candidate(executable: $0.url) }
    }

    public static func kind(of executable: URL) -> Kind {
        guard let program = PortableExecutable(executable), !program.isLibrary else { return .unsupported }
        if isInstallerName(executable.deletingPathExtension().lastPathComponent.lowercased()) { return .installer }
        let strings = program.versionStrings()
        if strings["Comments"]?.localizedCaseInsensitiveContains("Inno Setup") == true { return .installer }
        let words = [strings["FileDescription"], strings["ProductName"]].compactMap { $0?.lowercased() }
            .flatMap { $0.split { !$0.isLetter } }
        return words.contains("setup") || words.contains("installer") ? .installer : .game
    }

    /// The name in the version information, else the name of the folder of the game.
    public static func name(for executable: URL, in folder: URL? = nil) -> String {
        let strings = PortableExecutable(executable)?.versionStrings() ?? [:]
        for name in [strings["ProductName"], strings["FileDescription"]].compactMap({ $0 }) where isTelling(name) {
            return name
        }
        let personal = [URL.homeDirectory, .downloadsDirectory, .desktopDirectory, .documentsDirectory].map(\.standardizedFileURL.path)
        // `Game/Binaries/Win64/Game.exe`: the name is some folders up.
        var folder = (folder ?? executable.deletingLastPathComponent()).standardizedFileURL
        while binaryFolders.contains(folder.lastPathComponent.lowercased()) {
            folder.deleteLastPathComponent()
        }
        let isTellingFolder = folder.pathComponents.count > 2 && !personal.contains(folder.path)
            && folder.deletingLastPathComponent().path != "/Volumes" && folder.lastPathComponent != "drive_c"
        return isTellingFolder ? folder.lastPathComponent : executable.deletingPathExtension().lastPathComponent
    }

    // MARK: Details

    private static let binaryFolders: Set<String> = [
        "bin", "bin32", "bin64", "binaries", "win32", "win64", "x86", "x64", "windows", "release", "retail", "build", "game", "system",
    ]
    /// What engines and wrappers write when the developer does not write a name.
    private static let engineNames = [
        "unity", "unreal", "ue4", "ue5", "bootstrappackagedgame", "godot", "gamemaker", "created with", "nw.js", "nwjs", "electron",
        "adobe", "macromedia", "love", "rpg_rt", "python", "java", "dosbox", "scummvm", "todo:",
    ]
    private static let emptyNames: Set<String> = ["game", "launcher", "application", "app", "player", "setup", "windows", "game.exe"]

    private static func isTelling(_ name: String) -> Bool {
        let lowered = name.lowercased()
        return name.count <= 80 && !emptyNames.contains(lowered)
            && !engineNames.contains { lowered == $0 || lowered.hasPrefix($0 + " ") || ($0.hasSuffix(":") && lowered.hasPrefix($0)) }
    }

    private static func isInstallerName(_ stem: String) -> Bool {
        stem.hasPrefix("setup") || stem.hasPrefix("install") || stem.hasSuffix("setup") || stem.hasSuffix("installer")
    }

    private static func simplified(_ name: String) -> String {
        name.lowercased().filter { $0.isLetter || $0.isNumber }
    }

    /// Every `.exe` below a folder with how deep it is, without the folders of redistributables.
    static func executables(in folder: URL, skipping skipped: Set<String> = []) -> [(url: URL, level: Int)] {
        guard let files = FileManager.default.enumerator(
            at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles]
        ) else { return [] }
        var found: [(URL, Int)] = []
        var count = 0
        for case let url as URL in files {
            count += 1
            guard count <= mostFiles else { break }
            if (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                if files.level >= deepestLevel || helperFolders.contains(url.lastPathComponent.lowercased())
                    || skipped.contains(url.standardizedFileURL.path)
                {
                    files.skipDescendants()
                }
            } else if url.pathExtension.lowercased() == "exe" {
                found.append((url.standardizedFileURL, files.level))
            }
        }
        return found
    }

    private struct GOGInfo: Decodable {
        struct Task: Decodable {
            let isPrimary: Bool?
            let path: String?
            let arguments: String?
        }
        let name: String?
        let playTasks: [Task]?
    }

    /// Games from GOG say in a file which program opens them, and with which arguments.
    private static func gogGame(in folder: URL) -> Candidate? {
        let files = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
        for file in files.sorted(by: { $0.path < $1.path })
        where file.pathExtension == "info" && file.lastPathComponent.hasPrefix("goggame-") {
            guard let data = try? Data(contentsOf: file), let info = try? JSONDecoder().decode(GOGInfo.self, from: data),
                // Extra content has a file like this too, with no program in it.
                let task = info.playTasks?.first(where: { $0.isPrimary == true }), let path = task.path
            else { continue }
            let executable = folder.appending(path: path.replacingOccurrences(of: "\\", with: "/")).standardizedFileURL
            // The path is text from a file that came with the game; it does not get to point somewhere else.
            guard executable.path.hasPrefix(folder.standardizedFileURL.path + "/"), kind(of: executable) != .unsupported else { continue }
            return Candidate(executable: executable, name: info.name, arguments: task.arguments ?? "")
        }
        return nil
    }
}
