import Foundation

public struct Game: Identifiable, Sendable, Equatable {
    public let id: Int
    public let name: String
    public let isInstalled: Bool
    /// Folder of the game inside `steamapps/common`; only present for an installed game.
    public let installFolder: String?
    /// From 0 to 1 while Steam downloads or updates the game; nil otherwise.
    public let downloadProgress: Double?
    /// Executables of the game, used to apply its graphics profile.
    public let executables: [String]
    /// Name of the anti-cheat found in the game folder. These systems do not run on Wine.
    public let antiCheat: String?
    public let playtimeMinutes: Int
    public let lastPlayed: Date?
    public let hero: URL?
    public let cover: URL?
    /// Square picture taken from the executable, for a game without a cover.
    public var icon: URL?
    /// Present when the user added this game; nil for the ones from Steam.
    public var added: AddedGame?

    /// What Finder shows for this game; nil when it has no files on this Mac.
    public var files: URL? {
        if let added { return isInstalled ? added.executable : nil }
        return installFolder.map { SteamLibrary().commonFolder.appending(path: $0) }
    }

    /// Where the engine keeps what this game draws with. The games of Steam share one, as they share its environment.
    var cacheFolder: URL { added?.cacheFolder ?? SteamLibrary.cacheFolder }

    /// An added game whose executable is not where it was.
    public var isMissing: Bool { added != nil && !isInstalled }
}

extension [Game] {
    /// Installed ones first, and then by date of the last session.
    public func inShelfOrder() -> [Game] {
        sorted { a, b in
            if a.isInstalled != b.isInstalled { return a.isInstalled }
            let (lastA, lastB) = (a.lastPlayed ?? .distantPast, b.lastPlayed ?? .distantPast)
            return lastA != lastB ? lastA > lastB : a.name < b.name
        }
    }
}

/// The library of the Steam for Windows that lives inside the `steam` prefix.
public struct SteamLibrary: Sendable {
    public static let prefix = Prefix(name: "steam")

    static var cacheFolder: URL { Storage.cache.appending(path: "steam") }

    public let root: URL

    public init() {
        root = Self.prefix.url.appending(path: "drive_c/Program Files (x86)/Steam")
    }

    public var isSteamInstalled: Bool {
        FileManager.default.fileExists(atPath: root.appending(path: "steam.exe").path)
    }

    public var executable: URL { root.appending(path: "steam.exe") }
    var commonFolder: URL { root.appending(path: "steamapps/common") }

    /// Changes when Steam writes something that `games()` reads. Much cheaper than reading it all again.
    public func fingerprint() -> Int {
        let fm = FileManager.default
        let steamapps = root.appending(path: "steamapps")
        let manifests = ((try? fm.contentsOfDirectory(at: steamapps, includingPropertiesForKeys: nil)) ?? [])
            .filter { $0.pathExtension == "acf" }
        let files = ["appcache/appinfo.vdf", "appcache/packageinfo.vdf", "appcache/librarycache"]
            .map { root.appending(path: $0) }
        var hasher = Hasher()
        for file in files + playConfigs() + manifests.sorted(by: { $0.path < $1.path }) {
            hasher.combine(file.path)
            hasher.combine(modificationDate(file))
        }
        return hasher.finalize()
    }

    /// Games of the account that signed in last, installed ones first and then by date of the last session.
    public func games() -> [Game] {
        guard let appInfoData = try? Data(contentsOf: root.appending(path: "appcache/appinfo.vdf"), options: .mappedIfSafe)
        else { return [] }
        let appInfo = ValveData.parseAppInfo(appInfoData)
        let played = playHistory()
        let owned = ownedApps()
        let installed = installedFolders()
        let artRoot = root.appending(path: "appcache/librarycache")

        var games: [Game] = []
        for (id, info) in appInfo where info.type.caseInsensitiveCompare("game") == .orderedSame {
            // appinfo also holds games that were only viewed in the store; the account has those bought, played, or installed.
            let state = installed[id]
            guard owned.contains(id) || played[id] != nil || state != nil else { continue }
            let folder = state?.progress == nil ? state?.folder : nil
            let art = artFiles(in: artRoot.appending(path: String(id)))
            games.append(
                Game(
                    id: id,
                    name: info.name,
                    isInstalled: folder != nil,
                    installFolder: folder,
                    downloadProgress: state?.progress,
                    executables: info.executables,
                    antiCheat: folder.flatMap { Self.antiCheat(in: commonFolder.appending(path: $0)) },
                    playtimeMinutes: played[id]?.minutes ?? 0,
                    lastPlayed: played[id]?.last,
                    hero: art["library_hero.jpg"],
                    cover: art["library_600x900.jpg"] ?? art["library_capsule.jpg"]
                )
            )
        }
        return games.inShelfOrder()
    }

    /// Steam keeps each piece of art either at the root of the app folder or in a subfolder named after a hash,
    /// depending on when it was downloaded. Returns the files by name, wherever they are.
    private func artFiles(in folder: URL) -> [String: URL] {
        let fm = FileManager.default
        var files: [String: URL] = [:]
        for entry in (try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey])) ?? [] {
            if (try? entry.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                for nested in (try? fm.contentsOfDirectory(at: entry, includingPropertiesForKeys: nil)) ?? [] {
                    files[nested.lastPathComponent] = files[nested.lastPathComponent] ?? nested
                }
            } else {
                files[entry.lastPathComponent] = entry
            }
        }
        return files
    }

    /// Everything the account bought, according to the packages that Steam keeps on disk.
    private func ownedApps() -> Set<Int> {
        guard let data = try? Data(contentsOf: root.appending(path: "appcache/packageinfo.vdf")) else { return [] }
        // Package 0 is what Steam gives every account, with hundreds of tools and free games nobody asked for.
        return Set(ValveData.parsePackageInfo(data).filter { $0.key != 0 }.values.joined())
    }

    /// The file with the play history of each account.
    private func playConfigs() -> [URL] {
        let fm = FileManager.default
        return ((try? fm.contentsOfDirectory(at: root.appending(path: "userdata"), includingPropertiesForKeys: nil)) ?? [])
            .map { $0.appending(path: "config/localconfig.vdf") }
            .filter { fm.fileExists(atPath: $0.path) }
    }

    private func playHistory() -> [Int: (minutes: Int, last: Date?)] {
        // More than one account in the same prefix: the last one used wins.
        let newest = playConfigs().max { modificationDate($0) < modificationDate($1) }
        guard let newest, let text = try? String(contentsOf: newest, encoding: .utf8) else { return [:] }

        let apps = ValveData.parseText(text)["UserLocalConfigStore"]?["Software"]?["Valve"]?["Steam"]?["apps"]
        var result: [Int: (minutes: Int, last: Date?)] = [:]
        for (key, node) in apps?.children ?? [:] {
            guard let id = Int(key) else { continue }
            let minutes = Int(node["Playtime"]?.string ?? "") ?? 0
            let last = TimeInterval(node["LastPlayed"]?.string ?? "").flatMap { $0 > 0 ? Date(timeIntervalSince1970: $0) : nil }
            result[id] = (minutes, last)
        }
        return result
    }

    /// Looks for the files and folders that the most common anti-cheats leave next to the game.
    static func antiCheat(in game: URL) -> String? {
        let fm = FileManager.default
        var names = (try? fm.contentsOfDirectory(atPath: game.path)) ?? []
        // Some games keep the anti-cheat one level down, next to the executable.
        for entry in names.prefix(40) {
            names += (try? fm.contentsOfDirectory(atPath: game.appending(path: entry).path)) ?? []
        }
        let lowered = names.map { $0.lowercased() }
        if lowered.contains(where: { $0.contains("easyanticheat") }) { return "EasyAntiCheat" }
        if lowered.contains(where: { $0.contains("battleye") }) { return "BattlEye" }
        if lowered.contains(where: { $0.contains("eaanticheat") }) { return "EA AntiCheat" }
        return nil
    }

    private func installedFolders() -> [Int: (folder: String, progress: Double?)] {
        let steamapps = root.appending(path: "steamapps")
        let entries = (try? FileManager.default.contentsOfDirectory(at: steamapps, includingPropertiesForKeys: nil)) ?? []
        var result: [Int: (folder: String, progress: Double?)] = [:]
        for manifest in entries where manifest.pathExtension == "acf" {
            guard let text = try? String(contentsOf: manifest, encoding: .utf8),
                let state = ValveData.parseText(text)["AppState"],
                let id = Int(state["appid"]?.string ?? ""),
                let folder = state["installdir"]?.string
            else { continue }
            // Bit 4 means "fully installed"; it goes away during a download or update.
            if (Int(state["StateFlags"]?.string ?? "") ?? 0) & 4 != 0 {
                result[id] = (folder, nil)
            } else {
                let total = Double(state["BytesToDownload"]?.string ?? "") ?? 0
                let done = Double(state["BytesDownloaded"]?.string ?? "") ?? 0
                result[id] = (folder, total > 0 ? min(done / total, 1) : 0)
            }
        }
        return result
    }

    private func modificationDate(_ url: URL) -> Date {
        (try? url.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
    }
}
