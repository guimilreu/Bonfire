import Foundation
import ImageIO

/// A Windows game that the user added, from any store or none.
public struct AddedGame: Codable, Hashable, Identifiable, Sendable {
    /// Always negative. The ids of Steam are positive, so both kinds share the keys of the preferences without meeting,
    /// and nothing the user chose is lost when the executable moves.
    public let id: Int
    public var name: String
    public var executable: URL
    /// As typed: separated by spaces, with quotes around what has spaces in it.
    public var arguments = ""
    /// File names in `AddedLibrary.artFolder`.
    var icon: String?
    var image: String?
    var secondsPlayed = 0.0
    var lastPlayed: Date?

    /// A folder of its own: the files in it are named after the executables, and many games have a `game.exe`.
    var cacheFolder: URL { Storage.cache.appending(path: String(id)) }

    private enum CodingKeys: String, CodingKey {
        case id, name, executable, arguments, icon, image, secondsPlayed, lastPlayed
    }

    init(id: Int, name: String, executable: URL, arguments: String = "") {
        self.id = id
        self.name = name
        self.executable = executable
        self.arguments = arguments
    }

    // Tolerant like Preferences: only what makes it a game is required.
    public init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        id = try values.decode(Int.self, forKey: .id)
        executable = URL(fileURLWithPath: try values.decode(String.self, forKey: .executable))
        name = try values.decodeIfPresent(String.self, forKey: .name) ?? executable.deletingPathExtension().lastPathComponent
        arguments = try values.decodeIfPresent(String.self, forKey: .arguments) ?? ""
        icon = try values.decodeIfPresent(String.self, forKey: .icon)
        image = try values.decodeIfPresent(String.self, forKey: .image)
        secondsPlayed = try values.decodeIfPresent(Double.self, forKey: .secondsPlayed) ?? 0
        lastPlayed = try values.decodeIfPresent(Date.self, forKey: .lastPlayed)
    }

    public func encode(to encoder: Encoder) throws {
        var values = encoder.container(keyedBy: CodingKeys.self)
        try values.encode(id, forKey: .id)
        try values.encode(name, forKey: .name)
        try values.encode(executable.path, forKey: .executable)
        try values.encode(arguments, forKey: .arguments)
        try values.encodeIfPresent(icon, forKey: .icon)
        try values.encodeIfPresent(image, forKey: .image)
        try values.encode(secondsPlayed, forKey: .secondsPlayed)
        try values.encodeIfPresent(lastPlayed, forKey: .lastPlayed)
    }

    /// Splits what was typed into arguments. A backslash is only a backslash: Windows paths are full of them.
    static func split(_ text: String) -> [String] {
        var arguments: [String] = []
        var current: String?
        var isQuoted = false
        for character in text {
            if character == "\"" {
                isQuoted.toggle()
                // Empty quotes are an empty argument.
                current = current ?? ""
            } else if character.isWhitespace, !isQuoted {
                if let argument = current { arguments.append(argument) }
                current = nil
            } else {
                current = (current ?? "") + String(character)
            }
        }
        return arguments + (current.map { [$0] } ?? [])
    }
}

/// The games that the user added, kept in a single file.
public enum AddedLibrary {
    private struct Contents: Codable {
        /// Ids are never used twice, so a new game does not get the settings of one that was removed.
        var lastID = 0
        var games: [AddedGame] = []

        init() {}

        init(from decoder: Decoder) throws {
            let values = try decoder.container(keyedBy: CodingKeys.self)
            games = (try values.decodeIfPresent([AddedGame].self, forKey: .games) ?? []).filter { $0.id < 0 }
            lastID = min(try values.decodeIfPresent(Int.self, forKey: .lastID) ?? 0, games.map(\.id).min() ?? 0)
        }
    }

    private static var url: URL { Storage.root.appending(path: "games.json") }
    static var artFolder: URL { Storage.root.appending(path: "art") }

    /// A file that cannot be read is an error, not an empty library: writing over it would lose every game in it.
    private static func read() throws -> Contents {
        guard FileManager.default.fileExists(atPath: url.path) else { return Contents() }
        return try JSONDecoder().decode(Contents.self, from: Data(contentsOf: url))
    }

    /// The app and the command can both change the file, so each change starts from what is on disk.
    private static func change<Result>(_ body: (inout Contents) throws -> Result) throws -> Result {
        var contents = try read()
        let result = try body(&contents)
        try FileManager.default.createDirectory(at: Storage.root, withIntermediateDirectories: true)
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]
        try encoder.encode(contents).write(to: url, options: .atomic)
        return result
    }

    // MARK: Reading

    /// Changes when a game is added, changed, or removed, and when an executable goes away or comes back.
    public static func fingerprint() -> Int {
        var hasher = Hasher()
        for game in (try? read().games) ?? [] {
            hasher.combine(game)
            hasher.combine(FileManager.default.fileExists(atPath: game.executable.path))
        }
        return hasher.finalize()
    }

    public static func games() -> [Game] {
        ((try? read().games) ?? []).map { added in
            let isInstalled = FileManager.default.fileExists(atPath: added.executable.path)
            return Game(
                id: added.id, name: added.name, isInstalled: isInstalled, installFolder: nil, downloadProgress: nil,
                executables: [added.executable.lastPathComponent],
                antiCheat: isInstalled ? SteamLibrary.antiCheat(in: added.executable.deletingLastPathComponent()) : nil,
                playtimeMinutes: Int(min(added.secondsPlayed / 60, 1e9)), lastPlayed: added.lastPlayed,
                hero: nil, cover: art(added.image), icon: art(added.icon), added: added
            )
        }
    }

    // MARK: Changing

    /// Adds a game, or returns the one that already opens this executable.
    public static func add(_ candidate: GameFolder.Candidate, in folder: URL? = nil) throws -> (game: AddedGame, isNew: Bool) {
        let executable = candidate.executable.standardizedFileURL
        return try change { contents in
            if let known = contents.games.first(where: { $0.executable.standardizedFileURL == executable }) { return (known, false) }
            contents.lastID -= 1
            var game = AddedGame(
                id: contents.lastID, name: candidate.name ?? GameFolder.name(for: executable, in: folder), executable: executable,
                arguments: candidate.arguments
            )
            game.icon = saveIcon(of: executable)
            contents.games.append(game)
            return (game, true)
        }
    }

    private static func update(_ id: Int, _ body: (inout AddedGame) throws -> Void) throws {
        try change { contents in
            guard let index = contents.games.firstIndex(where: { $0.id == id }) else { return }
            try body(&contents.games[index])
        }
    }

    public static func rename(_ id: Int, to name: String) throws {
        let name = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return }
        try update(id) { $0.name = name }
    }

    public static func setArguments(_ arguments: String, of id: Int) throws {
        try update(id) { $0.arguments = arguments.trimmingCharacters(in: .whitespacesAndNewlines) }
    }

    /// Points a game at the place where its executable is now.
    public static func move(_ id: Int, to executable: URL) throws {
        try update(id) { game in
            game.executable = executable.standardizedFileURL
            game.icon = game.icon ?? saveIcon(of: executable)
        }
    }

    /// Keeps a copy of the picture. False when the file is not one.
    public static func setImage(_ picture: URL, of id: Int) throws -> Bool {
        guard let source = CGImageSourceCreateWithURL(picture as CFURL, nil), CGImageSourceCreateImageAtIndex(source, 0, nil) != nil
        else { return false }
        // A new name each time: the screen keeps decoded art by its path.
        let name = "\(UUID().uuidString).\(picture.pathExtension)"
        try FileManager.default.createDirectory(at: artFolder, withIntermediateDirectories: true)
        try FileManager.default.copyItem(at: picture, to: artFolder.appending(path: name))
        try update(id) { game in
            removeArt(game.image)
            game.image = name
        }
        return true
    }

    public static func recordSession(of id: Int, seconds: Double) throws {
        try update(id) { game in
            game.secondsPlayed += seconds
            game.lastPlayed = .now
        }
    }

    /// Takes a game off the list, with the art that Bonfire kept for it. The files of the game are not touched.
    public static func remove(_ id: Int) throws {
        try change { contents in
            for game in contents.games where game.id == id {
                removeArt(game.icon)
                removeArt(game.image)
            }
            for game in contents.games where game.id == id {
                try? FileManager.default.removeItem(at: game.cacheFolder)
            }
            contents.games.removeAll { $0.id == id }
        }
    }

    // MARK: Art

    /// Only the last part of the name counts: nothing written in the file can point outside the folder.
    private static func art(_ name: String?) -> URL? {
        guard let last = name.map({ ($0 as NSString).lastPathComponent }), !["", ".", "..", "/"].contains(last) else { return nil }
        return artFolder.appending(path: last)
    }

    private static func removeArt(_ name: String?) {
        guard let file = art(name) else { return }
        try? FileManager.default.removeItem(at: file)
    }

    private static func saveIcon(of executable: URL) -> String? {
        guard let icon = PortableExecutable(executable)?.icon(), let source = CGImageSourceCreateWithData(icon as CFData, nil),
            CGImageSourceCreateImageAtIndex(source, 0, nil) != nil
        else { return nil }
        let name = "\(UUID().uuidString).ico"
        try? FileManager.default.createDirectory(at: artFolder, withIntermediateDirectories: true)
        return (try? icon.write(to: artFolder.appending(path: name))) == nil ? nil : name
    }
}
