import Foundation
import Testing
@testable import BonfireApp
@testable import BonfireKit

@MainActor
@Suite(.serialized)
struct LibraryTests {
    /// Before anything asks where Bonfire keeps its files.
    init() { _ = Demo.folder }

    private func model() -> LibraryModel {
        _ = Demo.folder
        return LibraryModel(phase: .ready, games: Demo.games)
    }

    @Test func movesThroughTheScreenInTheOrderItIsDrawn() {
        let model = model()
        model.handle(.up)
        #expect(model.focus == .actions(0))
        model.handle(.up)
        #expect(model.focus == .filters)
        model.handle(.down)
        model.handle(.down)
        #expect(model.focus == .shelf)
        model.handle(.right)
        #expect(model.selected?.name == "Low Orbit")
    }

    @Test func searchReachesGamesOutsideTheTab() {
        let model = model()
        model.type("li")
        #expect(model.visibleGames.map(\.name) == ["The Last Lighthouse"])
        model.handle(.confirm)
        #expect(model.search == nil)
        #expect(model.filter == .all)
        #expect(model.selected?.name == "The Last Lighthouse")
    }

    @Test func leavingSearchGoesBackToTheSameGame() {
        let model = model()
        model.handle(.right)
        model.type("moth")
        model.handle(.back)
        #expect(model.selected?.name == "Low Orbit")
    }

    @Test func settingsOfOneGameReachItsFile() throws {
        let model = model()
        model.open(.game)
        model.handle(.down)
        model.handle(.right)
        let text = try String(contentsOf: Preferences.graphicsConfigURL, encoding: .utf8)
        let sections = text.components(separatedBy: "[game0.exe]")
        #expect(Preferences.graphicsConfigURL.path.hasPrefix(Demo.folder.path))
        #expect(sections.count == 2)
        #expect(sections[0].contains("d3d11.preferredMaxFrameRate=0"))
        #expect(sections[1].contains("d3d11.preferredMaxFrameRate=30"))
    }

    @Test func preferencesFromAnOlderVersionAreKept() throws {
        let old = #"{"favorites":[4],"profiles":{"4":{"latency":"balanced","frameLimit":60}},"playsSounds":false}"#
        let preferences = try JSONDecoder().decode(Preferences.self, from: Data(old.utf8))
        #expect(preferences.favorites == [4])
        #expect(preferences.profiles[4]?.latency == .balanced)
        #expect(preferences.profiles[4]?.frameLimit == 60)
    }

    @Test func theLibraryIsOnlyReadAgainWhenSteamWrites() throws {
        _ = Demo.folder
        let library = SteamLibrary()
        let apps = library.root.appending(path: "steamapps")
        try FileManager.default.createDirectory(at: apps, withIntermediateDirectories: true)
        let before = library.fingerprint()
        #expect(library.fingerprint() == before)
        try Data().write(to: apps.appending(path: "appmanifest_1.acf"))
        #expect(library.fingerprint() != before)
    }

    @Test func findsARunningProcessByItsArguments() throws {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/bin/sh")
        process.arguments = ["-c", "sleep 30; :", #"C:\Program Files (x86)\Steam\steamapps\common\Test Game\game.exe"#]
        try process.run()
        defer { process.terminate() }
        // The arguments only change once the shell has replaced this process.
        var found: [pid_t] = []
        for _ in 0..<50 where found.isEmpty {
            found = RunningProcesses.all().filter { $0.command.contains(#"\common\Test Game\"#) }.map(\.id)
            usleep(20_000)
        }
        #expect(found == [process.processIdentifier])
    }
}
