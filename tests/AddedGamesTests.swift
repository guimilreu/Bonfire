import Foundation
import Testing
@testable import BonfireApp
@testable import BonfireKit

/// Games that the user adds. Nothing here opens a Windows program.
@MainActor
@Suite(.serialized)
struct AddedGamesTests {
    /// A folder of its own for each test; the library file is shared, so each test only looks at the games it added.
    private let folder: URL

    init() throws {
        folder = Demo.folder.appending(path: "added/\(UUID().uuidString)").standardizedFileURL
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
    }

    private func program(_ path: String, _ strings: [String: String] = [:], icon: Data? = nil) throws -> URL {
        let url = folder.appending(path: path)
        try FakeProgram.write(url, strings: strings, icon: icon)
        return url
    }

    private func names(_ candidates: [GameFolder.Candidate]) -> [String] { candidates.map(\.executable.lastPathComponent) }

    // MARK: Executables

    @Test func readsTheNameAndTheIconOfAProgram() throws {
        let picture = FakeProgram.icon()
        let url = try program("a.exe", ["ProductName": "Night Ferry", "FileDescription": "Ferry"], icon: picture)
        let file = try #require(PortableExecutable(url))
        #expect(file.is64Bit && file.isWindowed && !file.isLibrary)
        #expect(file.versionStrings() == ["ProductName": "Night Ferry", "FileDescription": "Ferry"])
        let icon = try #require(file.icon())
        #expect(icon.count == 22 + picture.count)
        #expect(icon.suffix(picture.count) == picture)
    }

    @Test func survivesDamagedPrograms() throws {
        let good = FakeProgram.data(strings: ["ProductName": "Night Ferry"], icon: Data(repeating: 7, count: 300))
        let url = folder.appending(path: "damaged.exe")
        func read(_ data: Data) throws {
            try data.write(to: url)
            let file = PortableExecutable(url)
            _ = file?.versionStrings()
            _ = file?.icon()
        }
        for length in stride(from: 0, to: good.count, by: 13) { try read(good.prefix(length)) }
        // Every number of the headers, the resource tree, and the version information, at its worst.
        for offset in Array(0..<360) + Array(0x400..<good.count) {
            for value in [UInt8(0), 0x7F, 0xFF] where good[offset] != value {
                var bad = good
                bad[offset] = value
                try read(bad)
            }
        }
        for offset in stride(from: 0x400, to: good.count - 4, by: 4) {
            var bad = good
            bad.replaceSubrange(offset..<offset + 4, with: [0xFF, 0xFF, 0xFF, 0xFF])
            try read(bad)
        }
        // A tree whose first folder is itself.
        var loop = good
        loop.replaceSubrange(0x414..<0x418, with: FakeProgram.le32(0x8000_0000))
        try read(loop)
    }

    @Test func aProgramForDOSIsNotOffered() throws {
        let url = folder.appending(path: "OLD.EXE")
        try (Data("MZ".utf8) + Data(count: 4_000)).write(to: url)
        #expect(GameFolder.kind(of: url) == .unsupported)
        #expect(GameFolder.candidates(in: folder).isEmpty)
    }

    // MARK: Folders

    @Test func findsTheGameAmongItsTools() throws {
        for path in [
            "Night Ferry.exe", "UnityCrashHandler64.exe", "unins000.exe", "_CommonRedist/vcredist/2019/VC_redist.x64.exe",
            "Support/dxsetup.exe", "Config.exe",
        ] { _ = try program(path) }
        #expect(names(GameFolder.candidates(in: folder)) == ["Night Ferry.exe"])
    }

    @Test func severalProgramsAreAllOfferedWithTheBestFirst() throws {
        _ = try program("Launcher.exe")
        _ = try program("bin/ferry.exe")
        try FileManager.default.createDirectory(at: folder.appending(path: "bin/ferry_Data"), withIntermediateDirectories: true)
        #expect(names(GameFolder.candidates(in: folder)) == ["ferry.exe", "Launcher.exe"])
    }

    @Test func anUnrealGameIsOne() throws {
        _ = try program("Ferry.exe")
        _ = try program("Ferry/Binaries/Win64/Ferry-Win64-Shipping.exe")
        #expect(names(GameFolder.candidates(in: folder)) == ["Ferry.exe"])
    }

    @Test func aGameWithCrashInItsNameIsStillAGame() throws {
        _ = try program("CrashDerby.exe")
        #expect(names(GameFolder.candidates(in: folder)) == ["CrashDerby.exe"])
    }

    @Test func gogSaysWhichProgramItIs() throws {
        _ = try program("Launcher.exe")
        _ = try program("DOSBOX/DOSBox.exe")
        let info = #"{"name":"Night Ferry","playTasks":[{"path":"Launcher.exe"},{"isPrimary":true,"path":"DOSBOX\\DOSBox.exe","arguments":"-conf \"..\\ferry one.conf\""}]}"#
        try Data(info.utf8).write(to: folder.appending(path: "goggame-1.info"))
        let found = GameFolder.candidates(in: folder)
        #expect(names(found) == ["DOSBox.exe"])
        #expect(found.first?.name == "Night Ferry")
        #expect(AddedGame.split(found.first?.arguments ?? "") == ["-conf", #"..\ferry one.conf"#])
    }

    @Test func gogCannotPointOutsideTheFolder() throws {
        _ = try program("outside.exe")
        let game = folder.appending(path: "Game")
        _ = try program("Game/inside.exe")
        try Data(#"{"name":"x","playTasks":[{"isPrimary":true,"path":"..\\outside.exe"}]}"#.utf8)
            .write(to: game.appending(path: "goggame-1.info"))
        #expect(names(GameFolder.candidates(in: game)) == ["inside.exe"])
    }

    @Test func recognizesInstallers() throws {
        #expect(GameFolder.kind(of: try program("setup_night_ferry_1.2.exe")) == .installer)
        #expect(GameFolder.kind(of: try program("ferry.exe", ["Comments": "This installation was built with Inno Setup."])) == .installer)
        #expect(GameFolder.kind(of: try program("ferry2.exe", ["FileDescription": "Ferry Installer"])) == .installer)
        #expect(GameFolder.kind(of: try program("game.exe", ["FileDescription": "Night Ferry"])) == .game)
    }

    @Test func theNameComesFromTheProgramOrElseFromTheFolder() throws {
        #expect(GameFolder.name(for: try program("Tide/a.exe", ["ProductName": "Night Ferry"])) == "Night Ferry")
        #expect(GameFolder.name(for: try program("Tide/Binaries/Win64/b.exe", ["ProductName": "Unreal Engine"])) == "Tide")
        #expect(GameFolder.name(for: URL.downloadsDirectory.appending(path: "Jam Game.exe")) == "Jam Game")
    }

    // MARK: Library

    @Test func anAddedGameNeverMeetsOneFromSteam() throws {
        let first = try AddedLibrary.add(.init(executable: try program("One/one.exe"))).game
        let second = try AddedLibrary.add(.init(executable: try program("Two/two.exe"))).game
        #expect(first.id < 0 && second.id < first.id)
        // The same executable is the same game, and the id of a removed one is not used again.
        #expect(try AddedLibrary.add(.init(executable: second.executable)).game.id == second.id)
        try AddedLibrary.remove(second.id)
        #expect(try AddedLibrary.add(.init(executable: second.executable)).game.id < second.id)
    }

    @Test func settingsFollowAGameThatMoves() async throws {
        let model = LibraryModel(phase: .ready, games: Demo.games)
        let old = try program("Old/Ferry.exe")
        await model.add(old)
        let game = try #require(model.selected)
        #expect(game.added?.executable == old)
        model.toggleFavorite()
        try AddedLibrary.setArguments("-windowed", of: game.id)

        try FileManager.default.moveItem(at: folder.appending(path: "Old"), to: folder.appending(path: "New"))
        let missing = try #require(AddedLibrary.games().first { $0.id == game.id })
        #expect(missing.isMissing)
        await model.add(folder.appending(path: "New"), to: missing.added)
        let found = try #require(model.selected)
        #expect(found.id == game.id && found.isInstalled)
        #expect(found.added?.arguments == "-windowed")
        #expect(model.isFavorite(found))
        #expect(Preferences.load().favorites.contains(game.id))
    }

    @Test func removingAGameLeavesItsFiles() async throws {
        let model = LibraryModel(phase: .ready, games: Demo.games)
        let url = try program("Ferry/Ferry.exe", icon: FakeProgram.icon())
        await model.add(url)
        let game = try #require(model.selected)
        let icon = try #require(game.icon)
        #expect(FileManager.default.fileExists(atPath: icon.path))
        model.toggleFavorite()
        // The first press only asks.
        model.remove(game)
        #expect(model.panel == .game)
        #expect(AddedLibrary.games().contains { $0.id == game.id })
        model.handle(.confirm)
        #expect(!model.games.contains { $0.id == game.id })
        #expect(!Preferences.load().favorites.contains(game.id))
        #expect(FileManager.default.fileExists(atPath: url.path))
        #expect(!FileManager.default.fileExists(atPath: icon.path))
    }

    @Test func aLibraryFileCannotReachOtherFiles() throws {
        let home = folder.appending(path: "home")
        let precious = folder.appending(path: "precious.png")
        try FileManager.default.createDirectory(at: home, withIntermediateDirectories: true)
        try Data().write(to: precious)
        setenv("BONFIRE_HOME", home.path, 1)
        defer { setenv("BONFIRE_HOME", Demo.folder.path, 1) }
        let file = home.appending(path: "games.json")
        // Written by hand, or by a version with other fields: only the id and the executable are needed.
        try Data(#"{"games":[{"id":-3,"executable":"/x/Ferry.exe","image":"../../precious.png","new":1},{"id":7,"executable":"/y.exe"}]}"#.utf8)
            .write(to: file)
        #expect(AddedLibrary.games().map(\.name) == ["Ferry"])
        #expect(AddedLibrary.games().first?.isMissing == true)
        try AddedLibrary.remove(-3)
        #expect(FileManager.default.fileExists(atPath: precious.path))
        // A file that cannot be read is left as it is.
        try Data("not json".utf8).write(to: file)
        #expect(throws: (any Error).self) { try AddedLibrary.add(.init(executable: precious)) }
        #expect(try String(contentsOf: file, encoding: .utf8) == "not json")
    }

    @Test func splitsArgumentsLikeTheyAreTyped() {
        #expect(AddedGame.split(#"-w 1280  -name "My Player" -dir="C:\Old Games\" """#) == ["-w", "1280", "-name", "My Player", #"-dir=C:\Old Games\"#, ""])
        #expect(AddedGame.split("  ") == [])
    }

    @Test func anAddedGameDoesNotChangeASteamGameWithTheSameExecutable() async throws {
        let model = LibraryModel(phase: .ready, games: Demo.games)
        await model.add(try program("Copy/game1.exe"))
        model.open(.game)
        model.handle(.right)
        #expect(model.selected.map { Preferences.load().profile(for: $0).latency } == .balanced)
        #expect(try !String(contentsOf: Preferences.graphicsConfigURL, encoding: .utf8).contains("[game1.exe]"))
    }

    /// The kernel hides the environment of the programs of macOS, so this reads what it answers for one of Wine.
    @Test func findsAGameByWhoOpenedIt() throws {
        func answer(_ count: Int32, _ parts: [String]) -> ArraySlice<UInt8> {
            (withUnsafeBytes(of: count) { Array($0) } + parts.flatMap { Array($0.utf8) + [0] })[...]
        }
        let tag = GameProcess.tagVariable
        let game = try #require(
            RunningProcesses.read(answer(3, ["/e/wine", "", #"bin\game.exe"#, "400", "", "HOME=/x", "BONFIRE_GAME=-41"]), tag)
        )
        #expect(game.command.hasPrefix(#"bin\game.exe 400"#))
        #expect(game.value == "-41")
        #expect(!GameProcess.isService(game.command))
        #expect(RunningProcesses.read(answer(1, ["/e/wine", #"C:\Steam\steam.exe"#, "HOME=/x"]), tag)?.value == nil)
        #expect(RunningProcesses.read(answer(1, ["/bin/zsh", "zsh", "BONFIRE_GAME=-41"]), tag) == nil)
        #expect(GameProcess.isService(#"C:\windows\system32\services.exe"#))
        #expect(GameProcess.isService(#"C:\Program Files (x86)\Common Files\Steam\steamservice.exe"#))
        #expect(!GameProcess.isService(#"C:\windows\syswow64\msiexec.exe /i game.msi"#))
    }

    // MARK: Screens

    @Test func addingWorksBeforeThereIsSteam() async throws {
        let model = LibraryModel(phase: .steamMissing, hasSteam: false)
        #expect(model.setupActions.map(\.name) == ["Install Steam", "Add a game"])
        model.handle(.right)
        #expect(model.setupIndex == 1)
        await model.add(try program("First/First.exe"))
        #expect(model.phase == .ready)
        #expect(model.selected?.name == "First")
    }

    @Test func choosesAmongProgramsWithTheKeyboard() async throws {
        let model = LibraryModel(phase: .ready, games: Demo.games)
        _ = try program("Tide/tide.exe")
        _ = try program("Tide/Launcher.exe")
        await model.add(folder.appending(path: "Tide"))
        #expect(model.panel == .add)
        #expect(model.panelRows.map(\.title) == ["tide.exe", "Launcher.exe"])
        model.handle(.down)
        model.handle(.confirm)
        #expect(model.panel == .none)
        #expect(model.selected?.added?.executable.lastPathComponent == "Launcher.exe")
        // And leaving without choosing adds nothing.
        let count = model.games.count
        try FileManager.default.copyItem(at: folder.appending(path: "Tide"), to: folder.appending(path: "Tide 2"))
        await model.add(folder.appending(path: "Tide 2"))
        model.handle(.back)
        #expect(model.panel == .none && model.adding == nil && model.games.count == count)
    }

    @Test func renamesFromTheSettings() async throws {
        let model = LibraryModel(phase: .ready, games: Demo.games)
        await model.add(try program("Tide/tide.exe"))
        model.open(.game)
        let row = try #require(model.panelRows.firstIndex { $0.id == "name" })
        model.focusPanelRow(row)
        model.handle(.confirm)
        model.draft = "Low Tide"
        model.handle(.confirm)
        #expect(model.selected?.name == "Low Tide")
        model.handle(.confirm)
        model.draft = "  "
        model.handle(.confirm)
        #expect(model.selected?.name == "Low Tide")
        model.handle(.confirm)
        model.draft = "Not this"
        model.handle(.back)
        #expect(model.selected?.name == "Low Tide" && model.panel == .game)
    }

    @Test func reportsWhatCannotBeAdded() async throws {
        let model = LibraryModel(phase: .ready, games: Demo.games)
        let file = folder.appending(path: "notes.exe")
        try Data("hello".utf8).write(to: file)
        await model.add(file)
        #expect(model.notice?.contains("notes.exe") == true)
        try FileManager.default.createDirectory(at: folder.appending(path: "Empty"), withIntermediateDirectories: true)
        await model.add(folder.appending(path: "Empty"))
        #expect(model.notice?.contains("no Windows game") == true)
        await model.add(try program("setup_ferry.exe"))
        #expect(model.adding == .installer(folder.appending(path: "setup_ferry.exe")))
    }
}
