import AppKit
import SwiftUI
import Testing
@testable import BonfireApp
@testable import BonfireKit

/// Keeps the size it is given; macOS shrinks a window with a title bar to the screen, and the one in CI is small.
private final class FixedWindow: NSWindow {
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }
}

/// Answers that it has the keyboard even while the person at this Mac is using another app, as SwiftUI only moves the
/// focus in a window that has it.
private final class KeyboardWindow: NSWindow {
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }
    override var isKeyWindow: Bool { true }
}

/// Draws every screen in a real window. With SNAPSHOTS=<folder>, saves the images, which are the ones in the README.
@MainActor
struct ImageTests {
    /// Before anything asks where Bonfire keeps its files.
    init() { _ = Demo.folder }

    private static var openWindows = 0

    private func draw(_ name: String, _ model: LibraryModel, dark: Bool = false, size: CGSize = CGSize(width: 1280, height: 860)) async throws {
        NSApplication.shared.setActivationPolicy(.accessory)
        let window = FixedWindow(
            contentRect: CGRect(origin: CGPoint(x: -4000, y: 0), size: size),
            styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView], backing: .buffered, defer: false
        )
        window.isReleasedWhenClosed = false
        window.titlebarAppearsTransparent = true
        window.titleVisibility = .hidden
        window.alignButtonsWithBar()
        window.appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
        window.contentView = NSHostingView(rootView: LibraryView(model: model))
        window.setContentSize(size)
        window.orderBack(nil)
        Self.openWindows += 1
        defer {
            window.close()
            Self.openWindows -= 1
        }
        // Covers are decoded in the background.
        if let cover = model.selected?.cover {
            for _ in 0..<100 where ArtLoader.cached(cover, maxPixel: 1200) == nil {
                try await Task.sleep(for: .milliseconds(50))
            }
        }
        try await Task.sleep(for: .milliseconds(1_300))
        let frame = try #require(window.contentView?.superview)
        let image = try #require(frame.bitmapImageRepForCachingDisplay(in: frame.bounds))
        frame.cacheDisplay(in: frame.bounds, to: image)
        #expect(frame.bounds.size == size)
        guard let folder = ProcessInfo.processInfo.environment["SNAPSHOTS"] else { return }
        try FileManager.default.createDirectory(atPath: folder, withIntermediateDirectories: true)
        try image.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: folder).appending(path: "\(name).png"))
    }

    /// The keyboard reaches the text field and the launcher in the same window, and only one of them may answer.
    @Test func typingInASetting() async throws {
        // The other tests run at the same time, and their windows take the keyboard from this one.
        var quiet = 0
        while quiet < 10 {
            try await Task.sleep(for: .milliseconds(100))
            quiet = Self.openWindows == 0 ? quiet + 1 : 0
        }
        let model = library()
        await model.add(try Demo.program("Typing/typing.exe"))
        model.open(.game)
        NSApplication.shared.setActivationPolicy(.accessory)
        let window = KeyboardWindow(
            contentRect: CGRect(x: -4000, y: 0, width: 1280, height: 860), styleMask: [.titled], backing: .buffered, defer: false
        )
        // The pointer of the person at this Mac would move the focus to the row under it.
        window.ignoresMouseEvents = true
        window.isReleasedWhenClosed = false
        window.contentView = NSHostingView(rootView: LibraryView(model: model))
        window.orderBack(nil)
        defer { window.close() }
        func press(_ characters: String, _ code: UInt16) async throws {
            for type in [NSEvent.EventType.keyDown, .keyUp] {
                window.sendEvent(
                    try #require(
                        NSEvent.keyEvent(
                            with: type, location: .zero, modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                            windowNumber: window.windowNumber, context: nil, characters: characters,
                            charactersIgnoringModifiers: characters, isARepeat: false, keyCode: code
                        )
                    )
                )
            }
            try await Task.sleep(for: .milliseconds(50))
        }
        /// The keyboard changes hands a few turns of the event loop later, and more on a busy machine.
        func keyboard(inField: Bool) async throws {
            for _ in 0..<100 where (window.firstResponder is NSTextView) != inField {
                try await Task.sleep(for: .milliseconds(50))
            }
            #expect((window.firstResponder is NSTextView) == inField)
            try await Task.sleep(for: .milliseconds(300))
        }
        // Until SwiftUI gives the keyboard to the launcher, the window keeps it for itself.
        for _ in 0..<100 where window.firstResponder === window { try await Task.sleep(for: .milliseconds(50)) }
        try await Task.sleep(for: .milliseconds(100))
        // Only now: SwiftUI reports a pointer over the rows while it lays them out, and that moves the focus.
        model.focusPanelRow(try #require(model.panelRows.firstIndex { $0.id == "arguments" }))
        try await press("\r", 36)
        #expect(model.editedRow == "arguments")
        try await keyboard(inField: true)
        for (character, code) in [("-", 27), ("w", 13), (" ", 49), ("1", 18)] as [(String, UInt16)] { try await press(character, code) }
        #expect(model.draft == "-w 1")
        try await press("\r", 36)
        try await keyboard(inField: false)
        #expect(model.editedRow == nil && model.search == nil)
        #expect(model.selected?.added?.arguments == "-w 1")
        try await press("\r", 36)
        try await keyboard(inField: true)
        try await press("x", 7)
        #expect(model.draft == "x")
        try await press("\u{1B}", 53)
        try await keyboard(inField: false)
        #expect(model.editedRow == nil && model.panel == .game)
        #expect(model.selected?.added?.arguments == "-w 1")
        // The launcher has the keyboard again.
        try await press("\u{1B}", 53)
        #expect(model.panel == .none)
    }

    private func library(
        session: LibraryModel.Session = .idle, report: SessionReport = Demo.report(), preparation: Preparation? = nil
    ) -> LibraryModel {
        _ = Demo.folder
        var preferences = Preferences()
        preferences.favorites = [1, 5]
        return LibraryModel(
            phase: .ready, games: Demo.games, session: session, summaries: Demo.summaries, reports: [1: report], preparation: preparation,
            preferences: preferences
        )
    }

    @Test(arguments: [false, true]) func lastSession(dark: Bool) async throws {
        let model = library()
        model.open(.report)
        try await draw(dark ? "session-dark" : "session-light", model, dark: dark)
    }

    @Test func otherSessions() async throws {
        // From a log without causes, in the smallest window.
        let old = library(report: Demo.report([.unknown]))
        old.open(.report)
        try await draw("session-old", old, size: CGSize(width: 980, height: 640))
        let calm = library(report: SessionReport(hitches: [], framesPerSecond: Array(repeating: 60, count: 40)))
        calm.open(.report)
        try await draw("session-calm", calm)
        for cause in HitchCause.allCases {
            let model = library(report: Demo.report([cause]))
            model.open(.report)
            try await draw("session-\(cause.rawValue)", model, size: CGSize(width: 980, height: 640))
        }
    }

    @Test(arguments: [
        ("effects", Preparation.effects(count: 214, progress: 0.4)), ("effects-start", .effects(count: 214, progress: nil)), ("engine", .engine),
        ("steam", .restartingSteam),
    ]) func preparing(_ name: String, _ preparation: Preparation) async throws {
        let model = library(session: .starting(gameID: 1, since: .now), preparation: preparation)
        model.handle(.up)
        try await draw("preparing-\(name)", model, dark: name == "engine")
    }

    @Test(arguments: [false, true]) func games(dark: Bool) async throws {
        let model = library()
        model.pointerMoved()
        try await draw(dark ? "library-dark" : "library-light", model, dark: dark)
    }

    @Test func playing() async throws {
        try await draw("playing", library(session: .playing(gameID: 1, since: .now)))
    }

    @Test(arguments: [false, true]) func settings(dark: Bool) async throws {
        let model = library()
        model.open(.game)
        model.handle(.down)
        try await draw(dark ? "settings-dark" : "settings-light", model, dark: dark)
    }

    @Test(arguments: [false, true]) func appSettings(dark: Bool) async throws {
        let model = library()
        model.open(.app)
        for _ in 0..<3 { model.handle(.down) }
        try await draw(dark ? "app-settings-dark" : "app-settings", model, dark: dark)
    }

    @Test func olderGamesSetting() async throws {
        let model = library()
        model.open(.game)
        model.handle(.down)
        model.handle(.down)
        model.handle(.right)
        try await draw("settings-older-games", model)
    }

    @Test func sessionInFocus() async throws {
        let model = library()
        model.handle(.up)
        model.handle(.up)
        try await draw("session-focus", model)
    }

    @Test func downloading() async throws {
        let model = library()
        model.handle(.right)
        model.handle(.right)
        try await draw("downloading", model)
    }

    @Test func search() async throws {
        let model = library()
        model.type("t")
        try await draw("search", model)
    }

    @Test(arguments: [false, true]) func setup(dark: Bool) async throws {
        let model = LibraryModel(phase: .steamMissing, hasSteam: false)
        model.pointerMoved()
        try await draw(dark ? "setup-dark" : "setup-light", model, dark: dark)
    }

    @Test func withoutRosetta() async throws {
        try await draw("rosetta", LibraryModel(phase: .rosettaMissing, hasSteam: false), size: CGSize(width: 980, height: 640))
    }

    @Test(arguments: [false, true]) func addedGame(dark: Bool) async throws {
        let model = library()
        await model.add(try Demo.program("Night Ferry/ferry.exe"))
        try await draw(dark ? "added-dark" : "added-light", model, dark: dark)
    }

    @Test(arguments: [false, true]) func addedGameSettings(dark: Bool) async throws {
        let model = library()
        await model.add(try Demo.program("Night Ferry/ferry.exe"))
        model.open(.game)
        for _ in 0..<3 { model.handle(.down) }
        try await draw(dark ? "added-settings-dark" : "added-settings-light", model, dark: dark)
        for _ in 0..<4 { model.handle(.down) }
        try await draw("added-settings-smallest", model, size: CGSize(width: 980, height: 640))
        model.focusPanelRow(try #require(model.panelRows.firstIndex { $0.id == "name" }))
        model.handle(.confirm)
        try await draw("added-typing", model)
    }

    @Test func missingGame() async throws {
        let model = library()
        let url = try Demo.program("Paper Moon/moon.exe")
        await model.add(url)
        try FileManager.default.removeItem(at: url)
        await model.add(url)
        await model.add(try Demo.program("Night Ferry/ferry.exe"))
        let missing = try #require(model.games.first { $0.isMissing && $0.added?.executable == url.standardizedFileURL })
        model.select(missing)
        try await draw("missing", model)
    }

    @Test(arguments: [false, true]) func choosingAProgram(dark: Bool) async throws {
        let model = library()
        for path in ["Tide/Tide.exe", "Tide/Launcher.exe", "Tide/tools/x64/TideMaps.exe"] { _ = try Demo.program(path) }
        await model.add(Demo.folder.appending(path: "programs/Tide"))
        try await draw(dark ? "choose-dark" : "choose-light", model, dark: dark)
    }

    @Test func installer() async throws {
        let model = library()
        await model.add(try Demo.program("setup_night_ferry_1.2.exe"))
        try await draw("installer", model)
    }

    @Test func dropping() async throws {
        let model = library()
        model.isDropTarget = true
        try await draw("drop", model)
    }

    @Test func onlyAddedGames() async throws {
        let model = LibraryModel(phase: .steamMissing, hasSteam: false)
        await model.add(try Demo.program("Night Ferry/ferry.exe"))
        try await draw("without-steam", model, size: CGSize(width: 980, height: 640))
    }

    @Test func smallestWindow() async throws {
        let model = library()
        for _ in 0..<5 { model.handle(.right) }
        try await draw("smallest", model, size: CGSize(width: 980, height: 640))
    }
}
