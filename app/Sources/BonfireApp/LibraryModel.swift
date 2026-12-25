import AppKit
import BonfireKit
import Foundation
import Observation
import SwiftUI

/// What the user asked for, from the keyboard, the controller, or the mouse.
enum Input {
    case left, right, up, down
    case confirm, back
    case favorite, gameSettings, appSettings
    /// A long jump along the shelf.
    case jump(Int)
}

enum Filter: CaseIterable {
    case installed, all, favorites, hidden

    var title: String {
        switch self {
        case .all: "All"
        case .installed: "Installed"
        case .favorites: "Favorites"
        case .hidden: "Hidden"
        }
    }
}

/// Where the focus is on the library screen.
enum Focus: Equatable {
    case filters
    case shelf
    /// 0 is the main action, 1 the game settings, 2 the favorite.
    case actions(Int)
}

enum Panel: Equatable {
    case none, game, app
}

/// A row in a settings panel: it either switches between values or runs an action.
struct SettingRow: Identifiable {
    enum Kind {
        case choice(options: [String], index: Int, select: @MainActor (Int) -> Void)
        case action(@MainActor () -> Void)
    }

    let id: String
    let title: String
    var detail: String?
    let kind: Kind
}

/// State of the launcher: the library, the focus, the panels, and the session in progress.
@Observable
@MainActor
final class LibraryModel {
    enum Phase: Equatable {
        case loading
        case engineMissing
        case steamMissing
        case installingSteam(String)
        case needsLogin
        case ready
    }

    enum Session: Equatable {
        case idle
        case starting(gameID: Int, since: Date)
        case playing(gameID: Int, since: Date)
    }

    private(set) var phase: Phase = .loading
    private(set) var games: [Game] = []
    private(set) var session: Session = .idle
    private(set) var summaries: [Int: SessionSummary] = [:]
    /// Why the last attempt to open each game did not work.
    private(set) var failures: [Int: String] = [:]
    private(set) var steamRunning = false
    private(set) var preferences = Preferences.load()
    private(set) var filter = Filter.installed
    private(set) var focus = Focus.shelf
    private(set) var panel = Panel.none
    private(set) var panelRow = 0
    private(set) var selectedID: Int?
    /// True while the last interaction came from the mouse; keyboard focus marks leave the screen then.
    private(set) var usesPointer = false
    var notice: String?
    /// Search text; nil while search is closed.
    private(set) var search: String?
    private(set) var isRefreshing = false

    private let library = SteamLibrary()
    private var client: SteamClient?
    private var pollTask: Task<Void, Never>?
    private var startedSteam = false
    private var fingerprint: Int?
    private var lastRead = Date.distantPast
    /// Where to go back to when a search is closed without choosing.
    private var selectionBeforeSearch: Int?
    private let sound = NavigationSound()

    private static let summariesURL = SessionLog.current.folder.appending(path: "summaries.json")
    /// Time for Steam to validate files and for the game to create its process before giving up.
    private static let startTimeout: TimeInterval = 120
    /// A session shorter than this counts as a game that failed to open.
    private static let shortestRealSession: TimeInterval = 20
    private static let frameLimits = [0, 30, 60, 120]
    /// Some art arrives without touching anything in the fingerprint.
    private static let longestWithoutReading: TimeInterval = 60

    /// False for a model with a fixed library, which never touches Steam.
    private let isLive: Bool

    init() {
        isLive = true
    }

    /// A fixed library, for tests and for the images of the README.
    init(
        phase: Phase, games: [Game] = [], session: Session = .idle, summaries: [Int: SessionSummary] = [:],
        preferences: Preferences = Preferences()
    ) {
        isLive = false
        self.phase = phase
        self.games = games
        self.session = session
        self.summaries = summaries
        self.preferences = preferences
        steamRunning = true
    }

    // MARK: Library

    var visibleGames: [Game] {
        if let search, !search.trimmingCharacters(in: .whitespaces).isEmpty { return matches(search) }
        return switch filter {
        case .all: games.filter { !preferences.hidden.contains($0.id) }
        case .installed:
            games.filter { ($0.isInstalled || $0.downloadProgress != nil) && !preferences.hidden.contains($0.id) }
        case .favorites: games.filter { preferences.favorites.contains($0.id) }
        case .hidden: games.filter { preferences.hidden.contains($0.id) }
        }
    }

    var availableFilters: [Filter] {
        Filter.allCases.filter { $0 != .hidden || !preferences.hidden.isEmpty }
    }

    var selected: Game? {
        let visible = visibleGames
        return visible.first { $0.id == selectedID } ?? visible.first
    }

    var selectionIndex: Int {
        visibleGames.firstIndex { $0.id == selected?.id } ?? 0
    }

    func isFavorite(_ game: Game) -> Bool {
        preferences.favorites.contains(game.id)
    }

    func isActive(_ game: Game) -> Bool {
        switch session {
        case .idle: false
        case .starting(let id, _), .playing(let id, _): id == game.id
        }
    }

    // MARK: Lifecycle

    func start() {
        guard isLive, pollTask == nil else { return }
        if let data = try? Data(contentsOf: Self.summariesURL),
            let saved = try? JSONDecoder().decode([Int: SessionSummary].self, from: data)
        {
            summaries = saved
        }
        if let engine = try? Engine.locate() {
            client = SteamClient(engine: engine)
        }
        pollTask = Task { [weak self] in
            while !Task.isCancelled {
                await self?.refresh()
                try? await Task.sleep(for: self?.pollInterval ?? .seconds(2))
            }
        }
    }

    private var pollInterval: Duration {
        switch session {
        case .idle: .seconds(2)
        // The short interval catches a process that starts and dies right away.
        case .starting: .seconds(1)
        // The game needs the processor more than the launcher does.
        case .playing: .seconds(5)
        }
    }

    private func refresh() async {
        if case .installingSteam = phase { return }
        guard let client else {
            phase = .engineMissing
            return
        }
        if case .playing = session, let game = sessionGame {
            advanceSession(gameRunning: await Task.detached { client.isRunning(game) }.value)
            return
        }
        guard library.isSteamInstalled else {
            phase = .steamMissing
            return
        }
        let library = library
        let sessionGame = sessionGame
        let known = Date.now.timeIntervalSince(lastRead) < Self.longestWithoutReading ? fingerprint : nil
        let (current, loaded, steamRunning, gameRunning) = await Task.detached {
            let current = library.fingerprint()
            return (
                current, current == known ? nil : library.games(), client.isRunning,
                sessionGame.map(client.isRunning) ?? false
            )
        }.value

        if self.steamRunning != steamRunning { self.steamRunning = steamRunning }
        if let loaded {
            fingerprint = current
            lastRead = .now
            if loaded != games {
                let hadGames = !games.isEmpty
                games = loaded
                if !hadGames {
                    preferences.writeGraphicsConfig(games: loaded)
                }
            }
        }
        let phase = games.isEmpty ? Phase.needsLogin : .ready
        if self.phase != phase { self.phase = phase }
        // Steam stays up in the background so that Play responds at once and downloads keep going.
        if !steamRunning, !startedSteam {
            startedSteam = true
            try? client.start()
        }
        advanceSession(gameRunning: gameRunning)
    }

    // MARK: Input

    func handle(_ input: Input) {
        usesPointer = false
        if search != nil {
            handleSearch(input)
            return
        }
        if panel != .none {
            handlePanel(input)
            return
        }
        guard phase == .ready else { return }
        switch (input, focus) {
        case (.left, .filters): stepFilter(-1)
        case (.right, .filters): stepFilter(1)
        case (.down, .filters): setFocus(visibleGames.isEmpty ? .filters : .actions(0))
        case (.confirm, .filters): setFocus(.shelf)
        case (.left, .shelf): move(-1)
        case (.right, .shelf): move(1)
        case (.up, .shelf): setFocus(visibleGames.isEmpty ? .filters : .actions(0))
        case (.confirm, .shelf): primaryAction()
        case (.left, .actions(let index)): setFocus(.actions(max(index - 1, 0)))
        case (.right, .actions(let index)): setFocus(.actions(min(index + 1, 2)))
        case (.up, .actions): setFocus(.filters)
        case (.down, .actions): setFocus(.shelf)
        case (.confirm, .actions(let index)):
            switch index {
            case 0: primaryAction()
            case 1: open(.game)
            default: toggleFavorite()
            }
        case (.back, _): setFocus(.shelf)
        case (.favorite, _): toggleFavorite()
        case (.gameSettings, _): open(.game)
        case (.appSettings, _): open(.app)
        case (.jump(let direction), _):
            setFocus(.shelf)
            move(direction * 8)
        default: break
        }
    }

    private func handlePanel(_ input: Input) {
        let rows = panelRows
        guard !rows.isEmpty else {
            panel = .none
            return
        }
        let row = rows[min(panelRow, rows.count - 1)]
        switch input {
        case .up:
            panelRow = max(panelRow - 1, 0)
            sound.move(enabled: preferences.playsSounds)
        case .down:
            panelRow = min(panelRow + 1, rows.count - 1)
            sound.move(enabled: preferences.playsSounds)
        case .left: step(row, by: -1)
        case .right: step(row, by: 1)
        case .confirm:
            switch row.kind {
            case .choice(let options, let index, let select): select((index + 1) % options.count)
            case .action(let action): action()
            }
            sound.confirm(enabled: preferences.playsSounds)
        case .back, .gameSettings, .appSettings:
            panel = .none
        default: break
        }
    }

    /// Sideways: the next option of a choice, or the next button of a row of them.
    private func step(_ row: SettingRow, by delta: Int) {
        switch row.kind {
        case .choice(let options, let index, let select):
            guard options.indices.contains(index + delta) else { return }
            select(index + delta)
        case .action:
            handlePanel(delta > 0 ? .down : .up)
        }
    }

    func open(_ panel: Panel) {
        guard panel != .game || selected != nil else { return }
        self.panel = panel
        panelRow = 0
        sound.confirm(enabled: preferences.playsSounds)
    }

    func closePanel() {
        panel = .none
    }

    func focusPanelRow(_ index: Int) {
        panelRow = index
    }

    func setFilter(_ filter: Filter) {
        self.filter = filter
        focus = .filters
        notice = nil
    }

    func select(_ game: Game) {
        if search != nil {
            choose(game)
            return
        }
        selectedID = game.id
        focus = .shelf
        notice = nil
    }

    func pointerMoved() {
        if !usesPointer {
            usesPointer = true
        }
    }

    func play(_ game: Game) {
        select(game)
        primaryAction()
    }

    func openSettings(for game: Game) {
        select(game)
        open(.game)
    }

    func toggleFavorite(_ game: Game) {
        select(game)
        toggleFavorite()
    }

    func uninstall(_ game: Game) {
        guard game.isInstalled, !isActive(game) else {
            notice = "Quit the game before uninstalling it."
            return
        }
        select(game)
        panel = .none
        do {
            try client?.uninstall(game)
            notice = "Confirm the uninstall in the Steam window."
        } catch {
            notice = "Could not reach Steam: \(error)"
        }
    }

    func toggleHidden(_ game: Game) {
        updatePreferences { $0.hidden.formSymmetricDifference([game.id]) }
        if visibleGames.isEmpty {
            filter = .installed
        }
    }

    func isHidden(_ game: Game) -> Bool {
        preferences.hidden.contains(game.id)
    }

    // MARK: Search

    /// Games whose name matches: first those that start with the text, then those that contain it.
    private func matches(_ search: String) -> [Game] {
        let query = search.lowercased().trimmingCharacters(in: .whitespaces)
        let candidates = games.map { ($0, $0.name.lowercased()) }
        let starting = candidates.filter { $0.1.hasPrefix(query) }
        let containing = candidates.filter { !$0.1.hasPrefix(query) && $0.1.contains(query) }
        return (starting + containing).map(\.0)
    }

    func openSearch() {
        guard panel == .none, phase == .ready, search == nil else { return }
        selectionBeforeSearch = selected?.id
        search = ""
        focus = .shelf
    }

    func closeSearch() {
        search = nil
        selectedID = selectionBeforeSearch
    }

    /// Typing anywhere in the library opens search with what was typed.
    func type(_ characters: String) {
        guard panel == .none, phase == .ready else { return }
        usesPointer = false
        openSearch()
        search = (search ?? "") + characters
        selectedID = visibleGames.first?.id
    }

    func deleteSearchCharacter() {
        guard let current = search, !current.isEmpty else { return }
        search = String(current.dropLast())
        selectedID = search == "" ? selectionBeforeSearch : visibleGames.first?.id
    }

    /// Moves the focus to the chosen game, switching tabs when it is not in the current one.
    func choose(_ game: Game) {
        search = nil
        if !visibleGames.contains(game) {
            filter = isHidden(game) ? .hidden : .all
        }
        select(game)
    }

    private func handleSearch(_ input: Input) {
        switch input {
        case .left: move(-1)
        case .right: move(1)
        case .confirm:
            if let game = selected { choose(game) }
        case .back: closeSearch()
        default: break
        }
    }

    // MARK: Refresh

    /// Restarts Steam in the background: it fetches new purchases and rewrites the library on disk when it reopens.
    func refreshLibrary() {
        guard let client, !isRefreshing else { return }
        guard session == .idle else {
            notice = "Quit the game before refreshing the library."
            return
        }
        isRefreshing = true
        notice = "Refreshing the library through Steam…"
        Task {
            await client.stopSteam()
            try? client.start()
            // Steam takes a few seconds to open, sign in, and write the new list.
            try? await Task.sleep(for: .seconds(25))
            isRefreshing = false
            notice = nil
        }
    }

    private func setFocus(_ focus: Focus) {
        guard self.focus != focus else { return }
        self.focus = focus
        sound.move(enabled: preferences.playsSounds)
    }

    private func move(_ delta: Int) {
        let visible = visibleGames
        guard !visible.isEmpty else { return }
        let index = min(max(selectionIndex + delta, 0), visible.count - 1)
        guard visible[index].id != selected?.id else { return }
        selectedID = visible[index].id
        notice = nil
        sound.move(enabled: preferences.playsSounds)
    }

    private func stepFilter(_ delta: Int) {
        let filters = availableFilters
        let index = (filters.firstIndex(of: filter) ?? 0) + delta
        guard filters.indices.contains(index) else { return }
        filter = filters[index]
        sound.move(enabled: preferences.playsSounds)
    }

    // MARK: Actions

    /// The main action of the focused game: play, install, cancel the launch, or quit.
    func primaryAction() {
        guard let client, let game = selected else { return }
        notice = nil
        sound.confirm(enabled: preferences.playsSounds)
        do {
            if case .starting(let id, _) = session, id == game.id {
                // There is no game process to end yet; just stop waiting for it.
                session = .idle
            } else if isActive(game) {
                client.stop(game)
            } else if game.isInstalled {
                failures[game.id] = nil
                SessionLog.current.remove()
                try client.play(game)
                session = .starting(gameID: game.id, since: .now)
            } else if game.downloadProgress == nil {
                try client.install(game)
                notice = "Confirm the install in the Steam window."
            }
        } catch {
            notice = "Could not reach Steam: \(error)"
        }
    }

    func toggleFavorite() {
        guard let game = selected else { return }
        updatePreferences { $0.favorites.formSymmetricDifference([game.id]) }
        sound.confirm(enabled: preferences.playsSounds)
    }

    func installSteam() {
        guard let client else { return }
        phase = .installingSteam("Downloading the Steam installer…")
        let installer = SteamInstaller(engine: client.engine)
        Task {
            do {
                try await installer.install { step in
                    let text =
                        switch step {
                        case .downloading: "Downloading the Steam installer…"
                        case .preparingPrefix: "Preparing the Windows environment…"
                        case .installing: "Installing Steam…"
                        }
                    Task { @MainActor in
                        self.phase = .installingSteam(text)
                    }
                }
                try client.start()
                startedSteam = true
                phase = .needsLogin
            } catch {
                phase = .steamMissing
                notice = "Installing Steam failed: \(error)"
            }
        }
    }

    func openSteam() {
        do {
            try client?.start()
            notice = "Opening Steam. Sign in to your account in its window."
        } catch {
            notice = "Could not open Steam: \(error)"
        }
    }

    private func restartSteam() {
        guard let client, session == .idle else {
            notice = "Quit the game before restarting Steam."
            return
        }
        panel = .none
        notice = "Restarting Steam…"
        Task {
            await client.stopSteam()
            try? client.start()
            notice = nil
        }
    }

    /// nil follows the system.
    var colorScheme: ColorScheme? {
        switch preferences.look {
        case .system: nil
        case .light: .light
        case .dark: .dark
        }
    }

    func setLook(_ look: Look) {
        updatePreferences { $0.look = look }
    }

    private func updatePreferences(_ change: (inout Preferences) -> Void) {
        change(&preferences)
        preferences.save()
        preferences.writeGraphicsConfig(games: games)
    }

    // MARK: Panels

    var panelRows: [SettingRow] {
        switch panel {
        case .none: []
        case .game: selected.map(gameRows) ?? []
        case .app: appRows
        }
    }

    private func gameRows(_ game: Game) -> [SettingRow] {
        let profile = preferences.profile(for: game)
        let latencies = GraphicsProfile.Latency.allCases
        let latencyIndex = latencies.firstIndex(of: profile.latency) ?? 0
        let limitIndex = Self.frameLimits.firstIndex(of: profile.frameLimit) ?? 0

        func setProfile(_ change: (inout GraphicsProfile) -> Void) {
            var updated = profile
            change(&updated)
            updatePreferences { $0.profiles[game.id] = updated }
        }

        var rows = [
            SettingRow(
                id: "latency",
                title: "Latency",
                detail: latencyDetail(profile.latency),
                kind: .choice(options: latencies.map(latencyName), index: latencyIndex) { index in
                    setProfile { $0.latency = latencies[index] }
                }
            ),
            SettingRow(
                id: "limit",
                title: "Frame rate limit",
                detail: "Holds the game at a fixed rate. Helps when the frame rate varies a lot.",
                kind: .choice(options: Self.frameLimits.map { $0 == 0 ? "None" : "\($0)" }, index: limitIndex) { index in
                    setProfile { $0.frameLimit = Self.frameLimits[index] }
                }
            ),
        ]
        let isHidden = preferences.hidden.contains(game.id)
        rows.append(
            SettingRow(
                id: "hide",
                title: isHidden ? "Show in library" : "Hide",
                detail: isHidden ? nil : "The game will only appear in Hidden.",
                kind: .action {
                    self.updatePreferences { $0.hidden.formSymmetricDifference([game.id]) }
                    self.panel = .none
                    if self.visibleGames.isEmpty {
                        self.filter = .all
                    }
                }
            )
        )
        if game.isInstalled {
            rows.append(
                SettingRow(
                    id: "uninstall",
                    title: "Uninstall",
                    detail: "Deletes the game files from this Mac. Steam asks for confirmation first.",
                    kind: .action { self.uninstall(game) }
                )
            )
        }
        if let folder = game.installFolder {
            rows.append(
                SettingRow(
                    id: "files",
                    title: "Show files",
                    kind: .action {
                        let url = SteamLibrary().root.appending(path: "steamapps/common/\(folder)")
                        NSWorkspace.shared.activateFileViewerSelecting([url])
                    }
                )
            )
        }
        return rows
    }

    private var appRows: [SettingRow] {
        func toggle(_ keyPath: WritableKeyPath<Preferences, Bool>) -> SettingRow.Kind {
            .choice(options: ["Off", "On"], index: preferences[keyPath: keyPath] ? 1 : 0) { index in
                self.updatePreferences { $0[keyPath: keyPath] = index == 1 }
            }
        }
        return [
            SettingRow(
                id: "fullscreen",
                title: "Open in full screen",
                detail: "Takes effect the next time Bonfire opens.",
                kind: toggle(\.opensFullScreen)
            ),
            SettingRow(id: "sounds", title: "Navigation sounds", kind: toggle(\.playsSounds)),
            SettingRow(
                id: "hud",
                title: "Performance overlay",
                detail: "Shows fps and frame time over the game. Takes effect after Steam restarts.",
                kind: toggle(\.showsPerformanceHUD)
            ),
            SettingRow(
                id: "steam",
                title: steamRunning ? "Restart Steam" : "Open Steam",
                detail: steamRunning ? "Fixes a Steam that stopped responding." : nil,
                kind: .action { self.steamRunning ? self.restartSteam() : self.openSteam() }
            ),
            SettingRow(
                id: "sessions",
                title: "Clear measurements",
                detail: summaries.isEmpty
                    ? "No measurements saved."
                    : summaries.count == 1 ? "1 game with a saved measurement." : "\(summaries.count) games with saved measurements.",
                kind: .action {
                    self.summaries = [:]
                    try? FileManager.default.removeItem(at: Self.summariesURL)
                }
            ),
        ]
    }

    private func latencyName(_ latency: GraphicsProfile.Latency) -> String {
        switch latency {
        case .lowest: "Lowest"
        case .balanced: "Balanced"
        case .compatible: "Compatible"
        }
    }

    private func latencyDetail(_ latency: GraphicsProfile.Latency) -> String {
        switch latency {
        case .lowest: "The game reads your input as late as possible. May drop frames when the GPU can't keep up."
        case .balanced: "One more frame of slack. For heavy games that drop frames on Lowest."
        case .compatible: "The original behavior of the graphics translator. For games that freeze or flicker on the others."
        }
    }

    // MARK: Session

    private var sessionGame: Game? {
        switch session {
        case .idle: nil
        case .starting(let id, _), .playing(let id, _): games.first { $0.id == id }
        }
    }

    private func advanceSession(gameRunning: Bool) {
        switch session {
        case .idle:
            break
        case .starting(let id, let since):
            if gameRunning {
                session = .playing(gameID: id, since: .now)
            } else if Date.now.timeIntervalSince(since) > Self.startTimeout {
                session = .idle
                failures[id] = failureCause(for: id, opened: false)
            }
        case .playing(let id, let since):
            guard !gameRunning else { return }
            session = .idle
            if Date.now.timeIntervalSince(since) < Self.shortestRealSession {
                failures[id] = failureCause(for: id, opened: true)
            } else if let summary = SessionLog.current.summary() {
                summaries[id] = summary
                if let data = try? JSONEncoder().encode(summaries) {
                    try? data.write(to: Self.summariesURL)
                }
            }
        }
    }

    private func failureCause(for gameID: Int, opened: Bool) -> String {
        let game = games.first { $0.id == gameID }
        let what = opened ? "The game closed right after opening." : "The game did not open."
        if let antiCheat = game?.antiCheat {
            return "\(what) It uses \(antiCheat), which does not run on Wine."
        }
        if let game, preferences.profile(for: game).latency != .compatible {
            return "\(what) Try the Compatible latency in the game settings."
        }
        return "\(what) Check whether Steam is asking for confirmation in its window."
    }
}
