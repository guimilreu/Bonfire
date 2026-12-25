import AppKit
import SwiftUI
import Testing
@testable import BonfireApp
@testable import BonfireKit

/// Keeps the size it is given; macOS shrinks a window with a title bar to the screen, and the one in CI is small.
private final class FixedWindow: NSWindow {
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }
}

/// Draws every screen in a real window. With SNAPSHOTS=<folder>, saves the images, which are the ones in the README.
@MainActor
struct ImageTests {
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
        defer { window.close() }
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

    private func library(session: LibraryModel.Session = .idle) -> LibraryModel {
        _ = Demo.folder
        var preferences = Preferences()
        preferences.favorites = [1, 5]
        return LibraryModel(phase: .ready, games: Demo.games, session: session, summaries: Demo.summaries, preferences: preferences)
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

    @Test func appSettings() async throws {
        let model = library()
        model.open(.app)
        try await draw("app-settings", model)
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
        try await draw(dark ? "setup-dark" : "setup-light", LibraryModel(phase: .steamMissing), dark: dark)
    }

    @Test func smallestWindow() async throws {
        let model = library()
        for _ in 0..<5 { model.handle(.right) }
        try await draw("smallest", model, size: CGSize(width: 980, height: 640))
    }
}
