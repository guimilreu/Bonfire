import Foundation
import Testing
@testable import BonfireApp
@testable import BonfireKit

/// What the settings of a game turn into for the engine, and what is made ready before it opens.
@MainActor
@Suite(.serialized)
struct EngineSettingsTests {
    /// Before anything asks where Bonfire keeps its files.
    init() { _ = Demo.folder }

    private func options(_ latency: GraphicsProfile.Latency, limit: Int = 0) -> [String: String] {
        var profile = GraphicsProfile()
        profile.latency = latency
        profile.frameLimit = limit
        return Dictionary(uniqueKeysWithValues: profile.configLines.map { line in
            let parts = line.split(separator: "=").map(String.init)
            return (parts[0], parts[1])
        })
    }

    // MARK: Profiles

    @Test func eachLatencyReachesEveryDirect3D() {
        #expect(options(.lowest) == [
            "d3d11.maxFrameLatency": "1", "d3d11.waitForDrawable": "True", "d3d11.maxDrawableCount": "2", "d3d11.preferredMaxFrameRate": "0",
            "d3d12.maxFrameLatency": "1", "d3d12.waitForDrawable": "True", "d3d12.preferredMaxFrameRate": "0", "dxgi.enableNvext": "False",
            "d3d9.maxFrameLatency": "1", "d3d9.numBackBuffers": "2", "d3d9.waitForDrawable": "True", "d3d9.maxFrameRate": "0",
        ])
        #expect(options(.balanced) == [
            "d3d11.maxFrameLatency": "2", "d3d11.waitForDrawable": "False", "d3d11.maxDrawableCount": "3", "d3d11.preferredMaxFrameRate": "0",
            "d3d12.maxFrameLatency": "2", "d3d12.waitForDrawable": "False", "d3d12.preferredMaxFrameRate": "0", "dxgi.enableNvext": "False",
            "d3d9.maxFrameLatency": "2", "d3d9.numBackBuffers": "3", "d3d9.waitForDrawable": "False", "d3d9.maxFrameRate": "0",
        ])
        #expect(options(.compatible) == [
            "d3d11.maxFrameLatency": "3", "d3d11.waitForDrawable": "False", "d3d11.maxDrawableCount": "3", "d3d11.preferredMaxFrameRate": "0",
            "d3d12.maxFrameLatency": "3", "d3d12.waitForDrawable": "False", "d3d12.preferredMaxFrameRate": "0", "dxgi.enableNvext": "False",
            "d3d9.maxFrameLatency": "0", "d3d9.numBackBuffers": "0", "d3d9.waitForDrawable": "False", "d3d9.maxFrameRate": "0",
        ])
    }

    @Test func theLimitReachesEveryDirect3D() {
        let limited = options(.lowest, limit: 60)
        #expect(limited.filter { $0.key.hasSuffix("FrameRate") }.values.allSatisfy { $0 == "60" })
        #expect(limited.filter { $0.value == "60" }.count == 3)
    }

    /// DXMT and DXVK ignore a variable of 260 characters or more, and say nothing.
    @Test(arguments: GraphicsProfile.Latency.allCases) func theVariablesFitInTheEngine(_ latency: GraphicsProfile.Latency) throws {
        var profile = GraphicsProfile()
        profile.latency = latency
        profile.frameLimit = 120
        profile.usesMetalFX = true
        let variables = profile.configVariables
        #expect(variables.values.allSatisfy { $0.count < 260 })
        // Together they say the same as the file.
        #expect(Set(variables.values.flatMap { $0.split(separator: ";").map(String.init) }) == Set(profile.configLines))
        #expect(variables["DXVK_CONFIG"]?.contains("d3d9.maxFrameRate=120") == true)
        #expect(variables["DXMT_CONFIG"]?.contains("dxgi.enableNvext=True") == true)
        #expect(GraphicsProfile().configLines.contains("dxgi.enableNvext=False"))
    }

    @Test func profilesFromOlderVersionsAreKept() throws {
        let old = #"{"favorites":[4],"hidden":[],"profiles":{"4":{"latency":"balanced","frameLimit":60}}}"#
        let preferences = try JSONDecoder().decode(Preferences.self, from: Data(old.utf8))
        let profile = try #require(preferences.profiles[4])
        #expect(profile.latency == .balanced && profile.frameLimit == 60 && profile.oldDirect3D == .fast)
        #expect(!preferences.usesNativePlayStationController)
        // The very first ones had no limit either.
        let first = try JSONDecoder().decode(GraphicsProfile.self, from: Data("{}".utf8))
        #expect(first == GraphicsProfile())
    }

    // MARK: The renderer of older games

    private func game(_ id: Int, _ executables: [String]) -> Game {
        Game(
            id: id, name: "Game \(id)", isInstalled: true, installFolder: nil, downloadProgress: nil, executables: executables, antiCheat: nil,
            playtimeMinutes: 0, lastPlayed: nil, hero: nil, cover: nil
        )
    }

    @Test func onlyGamesOnSafeAreInTheList() {
        var preferences = Preferences()
        let games = [game(1, ["b.exe", "a.exe"]), game(2, ["c.exe"]), game(3, ["d.exe"])]
        #expect(preferences.safeRendererList(games: games) == "")
        var safe = GraphicsProfile()
        safe.oldDirect3D = .safe
        preferences.profiles = [1: safe, 3: safe]
        #expect(preferences.safeRendererList(games: games) == "a.exe;b.exe;d.exe")
    }

    @Test func steamOnlyRestartsForTheGameThatChanged() {
        #expect(!SteamClient.differs("", "", for: game(1, ["a.exe"])))
        #expect(SteamClient.differs("", "a.exe", for: game(1, ["a.exe"])))
        #expect(SteamClient.differs("a.exe", "", for: game(1, ["A.exe"])))
        #expect(!SteamClient.differs("a.exe", "a.exe;b.exe", for: game(1, ["A.EXE"])))
    }

    // MARK: Before play

    /// An engine whose Wine is a script, and a game with some recorded effects.
    private struct Bench {
        let folder: URL
        let game: Game
        var warmup: Warmup
        let effects: URL
    }

    private func bench(_ id: Int, wine: String = "exit 0", pipelines: Int = 80) throws -> Bench {
        let files = FileManager.default
        let folder = Demo.folder.appending(path: "bench-\(UUID().uuidString)")
        for path in ["bin", "lib/bonfire", "lib/wine/x86_64-unix"] {
            try files.createDirectory(at: folder.appending(path: path), withIntermediateDirectories: true)
        }
        for name in ["wine", "wineserver"] {
            let script = folder.appending(path: "bin/\(name)")
            try "#!/bin/sh\n\(name == "wine" ? wine : "exit 0")\n".write(to: script, atomically: true, encoding: .utf8)
            try files.setAttributes([.posixPermissions: 0o755], ofItemAtPath: script.path)
        }
        try Data("MZ".utf8).write(to: folder.appending(path: "lib/bonfire/warmup.exe"))
        // Of another size than that of the other tests: this is how a new engine is noticed.
        try Data(count: -id).write(to: folder.appending(path: "lib/wine/x86_64-unix/ntdll.so"))
        var game = game(id, ["Bench.exe"])
        game.added = AddedGame(id: id, name: "Bench", executable: folder.appending(path: "Bench.exe"))
        try files.createDirectory(at: game.cacheFolder, withIntermediateDirectories: true)
        try Self.recording(pipelines).write(to: game.cacheFolder.appending(path: "Bench.exe.pso"))
        // As the listing of the folder gives it.
        let effects = try #require(Warmup.effectFiles(of: game).first)
        var warmup = Warmup(engine: Engine(root: folder))
        warmup.compiled = folder.appending(path: "compiled")
        try compile(for: warmup)
        return Bench(folder: folder, game: game, warmup: warmup, effects: effects)
    }

    private func compile(for warmup: Warmup) throws {
        let folder = warmup.compiled.appending(path: "Bench.exe")
        try FileManager.default.createDirectory(at: folder.appending(path: "com.apple.metal"), withIntermediateDirectories: true)
        try Data().write(to: folder.appending(path: "shaders_320.db"))
    }

    /// The format of DXMT: a shader before each pipeline.
    private static func recording(_ pipelines: Int) -> Data {
        var data = Data("DXMTPSO1".utf8)
        func add(_ kind: UInt32, _ size: Int) {
            withUnsafeBytes(of: kind.littleEndian) { data.append(contentsOf: $0) }
            withUnsafeBytes(of: UInt32(size).littleEndian) { data.append(contentsOf: $0) }
            data.append(Data(count: 20 + size))
        }
        for index in 0..<pipelines {
            add(1, 33)
            add(index.isMultiple(of: 5) ? 3 : 2, 47)
        }
        return data
    }

    @Test func countsRecordedPipelines() throws {
        let file = Demo.folder.appending(path: "count.pso")
        let whole = Self.recording(12)
        try whole.write(to: file)
        #expect(Warmup.effectCount(file) == 12)
        try whole.dropLast(5).write(to: file)
        #expect(Warmup.effectCount(file) == 11)
        for damaged in [Data(), Data("DXMT".utf8), Data(repeating: 0xFF, count: 500), Data("DXMTPSO1".utf8) + Data(repeating: 0xFF, count: 90)] {
            try damaged.write(to: file)
            #expect(Warmup.effectCount(file) == 0)
        }
    }

    @Test func nothingIsDoneWhenNothingChanged() throws {
        let bench = try bench(-9001)
        // The first time, with this engine and this macOS.
        #expect(bench.warmup.steps(for: bench.game) == [.engine, .effects(file: bench.effects, count: 80)])
        bench.warmup.markReady(bench.game)
        #expect(bench.warmup.steps(for: bench.game).isEmpty)
    }

    @Test func anUpdateOfTheEngineNeedsBothSteps() throws {
        let bench = try bench(-9002)
        bench.warmup.markReady(bench.game)
        try Data(count: 5).write(to: bench.folder.appending(path: "lib/wine/x86_64-unix/ntdll.so"))
        #expect(bench.warmup.steps(for: bench.game) == [.engine, .effects(file: bench.effects, count: 80)])
    }

    @Test func lostCachesOnlyNeedTheEffects() throws {
        let bench = try bench(-9003)
        bench.warmup.markReady(bench.game)
        try FileManager.default.removeItem(at: bench.warmup.compiled)
        #expect(bench.warmup.steps(for: bench.game) == [.effects(file: bench.effects, count: 80)])
    }

    @Test func fewEffectsAreLeftToTheGame() throws {
        let bench = try bench(-9004, pipelines: Warmup.fewestEffects - 1)
        #expect(bench.warmup.steps(for: bench.game) == [.engine])
    }

    @Test func anEngineWithoutTheProgramIsLeftAlone() throws {
        let bench = try bench(-9005)
        try FileManager.default.removeItem(at: bench.folder.appending(path: "lib/bonfire/warmup.exe"))
        #expect(bench.warmup.steps(for: bench.game).isEmpty)
    }

    @Test func gamesOfSteamOnlyLookAtTheirOwnFiles() throws {
        let steam = SteamLibrary.cacheFolder
        try FileManager.default.createDirectory(at: steam, withIntermediateDirectories: true)
        for name in ["one.exe", "two.exe"] { try Self.recording(1).write(to: steam.appending(path: "\(name).pso")) }
        #expect(Warmup.effectFiles(of: game(1, ["One.exe"])).map(\.lastPathComponent) == ["one.exe.pso"])
    }

    @Test func theStepEndsWhenTheEngineSaysSo() async throws {
        // Says how far it is, says that it is done, and stays open like the real one.
        let bench = try bench(-9006, wine: """
            [ "$DXMT_LOG_LEVEL" = info ] && [ -n "$DXMT_PIPELINE_CACHE_PATH" ] && [ -f "$1" ] || exit 1
            echo 'info:  Pipelines of earlier sessions: 40 of 80' >&2
            echo 'info:  Pipelines of earlier sessions are ready: 80 in 12 ms, 0 could not be used' >&2
            exec sleep 60
            """)
        let seen = Seen()
        let start = ContinuousClock.now
        try await bench.warmup.run(.effects(file: bench.effects, count: 80)) { seen.add($0) }
        #expect(ContinuousClock.now - start < .seconds(20))
        #expect(seen.values == [0.5])
        #expect(!bench.warmup.steps(for: bench.game).contains(.effects(file: bench.effects, count: 80)))
        // The copy with the name of the game does not stay.
        #expect(!FileManager.default.fileExists(atPath: Storage.cache.appending(path: "warmup/Bench.exe").path))
    }

    @Test(arguments: ["exit 1", "echo 'warn:  Pipelines will not be remembered, cannot open Z' >&2; exec sleep 60"])
    func aStepThatFailsIsNotDone(_ wine: String) async throws {
        let bench = try bench(-9007, wine: wine)
        let start = ContinuousClock.now
        try await bench.warmup.run(.effects(file: bench.effects, count: 80)) { _ in }
        #expect(ContinuousClock.now - start < .seconds(20))
        #expect(bench.warmup.steps(for: bench.game).contains(.effects(file: bench.effects, count: 80)))
    }

    @Test func skippingEndsTheStepAtOnce() async throws {
        let bench = try bench(-9008, wine: "exec sleep 60")
        let step = Warmup.Step.effects(file: bench.effects, count: 80)
        let warmup = bench.warmup
        warmup.markReady(bench.game)
        try FileManager.default.removeItem(at: warmup.compiled)
        let task = Task { try await warmup.run(step) { _ in } }
        try await Task.sleep(for: .milliseconds(500))
        let start = ContinuousClock.now
        task.cancel()
        await #expect(throws: CancellationError.self) { try await task.value }
        #expect(ContinuousClock.now - start < .seconds(5))
        // What it got to do is there, but it is not everything.
        try compile(for: warmup)
        #expect(warmup.steps(for: bench.game) == [step])
    }

    // MARK: Controllers

    @Test(arguments: ["winebus", "WineBus"]) func readsTheControllerChoiceFromTheRegistry(_ bus: String) throws {
        let prefix = Prefix(name: "registry")
        try FileManager.default.createDirectory(at: prefix.url, withIntermediateDirectories: true)
        func write(_ value: String) throws {
            try #"""
                [System\\ControlSet001\\Services\\\#(bus)\\Devices\\045E] 1766000000
                "Hidraw"=dword:00000001

                [System\\ControlSet001\\Services\\\#(bus)\\Devices\\054C] 1766000000
                #time=1dc000000000000
                \#(value)

                [System\\ControlSet001\\Services\\Wdf01000] 1766000000
                "Hidraw"=dword:00000001
                """#.write(to: prefix.url.appending(path: "system.reg"), atomically: true, encoding: .utf8)
        }
        try write(#""Hidraw"=dword:00000001"#)
        #expect(prefix.usesNativePlayStationController)
        try write(#""Hidraw"=dword:00000000"#)
        #expect(!prefix.usesNativePlayStationController)
    }

    // MARK: The last session

    private func report(_ causes: [HitchCause]) -> SessionReport {
        SessionReport(
            hitches: causes.enumerated().map { Hitch(time: Double($0.offset), duration: 90, cause: $0.element) }, framesPerSecond: [60, 60, 30, 60]
        )
    }

    @Test(arguments: HitchCause.allCases) func everyCauseHasItsWords(_ cause: HitchCause) {
        let story = SessionStory(report([cause, cause, cause]))
        #expect(!story.detail.isEmpty)
        #expect(story.title == "3 hitches" || cause != .unknown && story.title.hasPrefix("All 3 hitches came from "))
    }

    @Test func theStoryIsAboutMostOfTheHitches() {
        // Both kinds of compiling count as one.
        let mixed = SessionStory(report([.game, .game, .shaderTranslation, .pipelineCompilation, .pipelineCompilation, .unknown]))
        #expect(mixed.title == "3 of 6 hitches came from new effects")
        #expect(SessionStory(report([.gpu])).title == "The hitch came from the graphics chip")
        #expect(SessionStory(report([])).title == "No hitches")
    }

    @Test func aSessionFitsInAnyNumberOfColumns() {
        let report = SessionReport(hitches: [Hitch(time: 3.9, duration: 90, cause: .game)], framesPerSecond: [60, 40, 20, 60])
        #expect(report.moments(2) == [.init(framesPerSecond: 50, hasHitch: false), .init(framesPerSecond: 40, hasHitch: true)])
        #expect(report.moments(8).map(\.framesPerSecond) == [60, 60, 40, 40, 20, 20, 60, 60])
        #expect(report.moments(8).map(\.hasHitch) == [false, false, false, false, false, false, false, true])
        #expect(report.moments(0).isEmpty)
    }

    @Test func theLastSessionIsReachedWithTheKeyboard() {
        _ = Demo.folder
        let model = LibraryModel(phase: .ready, games: Demo.games, summaries: Demo.summaries, reports: [1: report([.game])])
        model.handle(.up)
        #expect(model.focus == .actions(0))
        model.handle(.up)
        #expect(model.focus == .session)
        model.handle(.confirm)
        #expect(model.panel == .report)
        model.handle(.left)
        #expect(model.panel == .report)
        model.handle(.back)
        #expect(model.panel == .none)
        model.handle(.up)
        #expect(model.focus == .filters)
    }
}

/// What a callback on another thread was called with.
private final class Seen: @unchecked Sendable {
    private let lock = NSLock()
    private var all: [Double] = []

    func add(_ value: Double) { lock.withLock { all.append(value) } }
    var values: [Double] { lock.withLock { all } }
}
