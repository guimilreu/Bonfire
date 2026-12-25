import AppKit
import BonfireKit
import SwiftUI

@main
struct BonfireApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @State private var model = LibraryModel()

    var body: some Scene {
        WindowGroup {
            LibraryView(model: model)
                .frame(minWidth: 1240, minHeight: 720)
                .preferredColorScheme(.dark)
        }
        .windowStyle(.hiddenTitleBar)
        .defaultSize(width: 1440, height: 900)
        .commands {
            // A single window: the launcher is the whole screen, not a document.
            CommandGroup(replacing: .newItem) {}
            CommandGroup(after: .toolbar) {
                Button("Search games") {
                    model.openSearch()
                }
                .keyboardShortcut("f")
                Button("Refresh library") {
                    model.refreshLibrary()
                }
                .keyboardShortcut("r")
            }
            CommandGroup(replacing: .appSettings) {
                Button("Settings…") {
                    model.handle(.appSettings)
                }
                .keyboardShortcut(",")
            }
        }
    }
}

@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationDidFinishLaunching(_ notification: Notification) {
        // Outside an .app bundle (swift run), the process starts without a Dock icon or focus.
        NSApp.setActivationPolicy(.regular)
        // The Dock keeps the icon from the first time it saw the app in this folder and does not reread the bundle.
        // Handing it the image that the system builds for the current bundle works despite that cache.
        NSApp.applicationIconImage = NSWorkspace.shared.icon(forFile: Bundle.main.bundlePath)
        NSApp.activate()
        if Preferences.load().opensFullScreen {
            enterFullScreenWhenReady(attempt: 0)
        }
    }

    /// The window appears a few turns of the event loop after launch, with no reliable notification.
    private func enterFullScreenWhenReady(attempt: Int) {
        guard let window = NSApp.windows.first(where: \.isVisible) else {
            if attempt < 300 {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.05) {
                    self.enterFullScreenWhenReady(attempt: attempt + 1)
                }
            }
            return
        }
        if !window.styleMask.contains(.fullScreen) {
            window.toggleFullScreen(nil)
        }
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        true
    }
}
