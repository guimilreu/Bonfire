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
                .frame(minWidth: 980, minHeight: 640)
        }
        .windowStyle(.hiddenTitleBar)
        .defaultSize(width: 1280, height: 860)
        .commands {
            // A single window: the launcher is the whole screen, not a document.
            CommandGroup(replacing: .newItem) {
                Button("Add a game…") {
                    model.chooseGame()
                }
                .keyboardShortcut("o")
                .disabled(!model.canAdd)
            }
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
        NSApp.activate()
        prepareWindow(attempt: 0)
    }

    /// The window appears a few turns of the event loop after launch, with no reliable notification.
    private func prepareWindow(attempt: Int) {
        guard let window = NSApp.windows.first(where: \.isVisible) else {
            if attempt < 300 {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.05) {
                    self.prepareWindow(attempt: attempt + 1)
                }
            }
            return
        }
        window.alignButtonsWithBar()
        let center = NotificationCenter.default
        center.addObserver(self, selector: #selector(willEnterFullScreen), name: NSWindow.willEnterFullScreenNotification, object: window)
        center.addObserver(self, selector: #selector(didExitFullScreen), name: NSWindow.didExitFullScreenNotification, object: window)
        if Preferences.load().opensFullScreen, !window.styleMask.contains(.fullScreen) {
            window.toggleFullScreen(nil)
        }
    }

    // In full screen the empty toolbar would become a strip over the bar.
    @objc private func willEnterFullScreen(_ notification: Notification) {
        (notification.object as? NSWindow)?.toolbar = nil
    }

    @objc private func didExitFullScreen(_ notification: Notification) {
        (notification.object as? NSWindow)?.alignButtonsWithBar()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        true
    }
}

extension NSWindow {
    /// The empty toolbar only moves the window buttons down to the middle of the pills.
    func alignButtonsWithBar() {
        toolbar = NSToolbar()
        toolbarStyle = .unified
    }
}
