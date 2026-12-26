import AppKit
import BonfireKit
import Foundation
import Observation
import SwiftUI
import UniformTypeIdentifiers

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
    /// The measurements of the last session.
    case session
    case shelf
    /// 0 is the main action, 1 the game settings, 2 the favorite.
    case actions(Int)
}

enum Panel: Equatable {
    case none, game, app, add, report
}

/// What happens between pressing Play and the game opening, when there is something to wait for.
enum Preparation: Equatable {
    case restartingSteam
    case engine
    case effects(count: Int, progress: Double?)

    /// The game would do this itself, only later and while it is being played.
    var canSkip: Bool { self != .restartingSteam }
}

/// What there is to decide about a file or a folder before it becomes a game.
enum Adding: Equatable {
    /// More than one program could be the game.
    case choosing([GameFolder.Candidate], in: URL)
    /// The file looks like a setup program.
    case installer(URL)
    case installing(String)
}

/// A row in a settings panel: it switches between values, holds a text, or runs an action.
struct SettingRow: Identifiable {
    enum Kind {
        case choice(options: [String], index: Int, select: @MainActor (Int) -> Void)
        case text(String, placeholder: String, save: @MainActor (String) -> Void)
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
        case rosettaMissing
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
    /// The last session of each game, second by second.
    private(set) var reports: [Int: SessionReport] = [:]
    private(set) var preparation: Preparation?
    /// Steam has to start again before the focused game gets what its settings say.
    private(set) var restartsSteam = false
    /// Why the last attempt to open each game did not work.
    private(set) var failures: [Int: String] = [:]
    private(set) var steamRunning = false
    private(set) var hasSteam: Bool
    private(set) var adding: Adding?
    /// True while the Windows environment is being created for the first game.
    private(set) var isPreparing = false
    /// A file is being dragged over the window.
    var isDropTarget = false
    /// The row whose text is being typed, and what was typed so far.
    private(set) var editedRow: String?
    var draft = ""
    /// Removing a game asks twice.
    private(set) var isRemovalArmed = false
    /// The button in focus on the first screen.
    private(set) var setupIndex = 0
    private(set) var preferences: Preferences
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
    private var warmupTask: Task<Void, any Error>?
    private var startedSteam = false
    private var fingerprint: Int?
    /// Counts the changes made here to the added games, to tell when a read of the library is already old.
    private var addedChanges = 0
    /// The added game that is getting a new executable; nil while adding one.
    private var locating: Int?
    private var lastRead = Date.distantPast
    /// Where to go back to when a search is closed without choosing.
    private var selectionBeforeSearch: Int?
    private let sound = NavigationSound()
    /// The tests press hundreds of buttons, and nobody wants to hear them.
    private var playsSounds: Bool { isLive && preferences.playsSounds }

    private static let summariesURL = SessionLog.current.folder.appending(path: "summaries.json")
    /// One file for each game: an evening of play is some thousand numbers.
    nonisolated private static let reportsFolder = SessionLog.current.folder.appending(path: "reports")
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
        preferences = Preferences.load()
        hasSteam = library.isSteamInstalled
    }

    /// A fixed library, for tests and for the images of the README.
    init(
        phase: Phase, games: [Game] = [], session: Session = .idle, summaries: [Int: SessionSummary] = [:],
        reports: [Int: SessionReport] = [:], preparation: Preparation? = nil, preferences: Preferences = Preferences(),
        hasSteam: Bool = true
    ) {
        isLive = false
        self.hasSteam = hasSteam
        self.phase = phase
        self.games = games
        self.session = session
        self.summaries = summaries
        self.reports = reports
        self.preparation = preparation
        self.preferences = preferences
        steamRunning = true
    }

    // MARK: Library

    var visibleGames: [Game] {
        if let search, !search.trimmingCharacters(in: .whitespaces).isEmpty { return matches(search) }
        return switch filter {
        case .all: games.filter { !preferences.hidden.contains($0.id) }
        case .installed:
            // A game that went missing stays in sight: this is where it can be located.
            games.filter { ($0.isInstalled || $0.downloadProgress != nil || $0.isMissing) && !preferences.hidden.contains($0.id) }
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
        pollTask = Task { [weak self] in
            let saved = await Task.detached { Self.savedReports() }.value
            self?.reports.merge(saved) { current, _ in current }
            while !Task.isCancelled {
                await self?.refresh()
                try? await Task.sleep(for: self?.pollInterval ?? .seconds(2))
            }
        }
    }

    nonisolated private static func savedReports() -> [Int: SessionReport] {
        let files = (try? FileManager.default.contentsOfDirectory(at: reportsFolder, includingPropertiesForKeys: nil)) ?? []
        return files.reduce(into: [:]) { reports, file in
            guard let id = Int(file.deletingPathExtension().lastPathComponent), let data = try? Data(contentsOf: file) else { return }
            reports[id] = try? JSONDecoder().decode(SessionReport.self, from: data)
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

    /// Runs on every refresh until it works, so the launcher continues by itself once Rosetta is installed.
    private func findEngine() {
        do {
            client = SteamClient(engine: try Engine.locate())
        } catch BonfireError.rosettaMissing {
            phase = .rosettaMissing
        } catch {
            phase = .engineMissing
        }
    }

    private func refresh() async {
        if case .installingSteam = phase { return }
        if client == nil { findEngine() }
        guard let client else { return }
        if case .playing = session, let game = sessionGame {
            advanceSession(gameRunning: await Task.detached { client.isRunning(game) }.value)
            return
        }
        let library = library
        let sessionGame = sessionGame
        let known = Date.now.timeIntervalSince(lastRead) < Self.longestWithoutReading ? fingerprint : nil
        let changes = addedChanges
        let (hasSteam, current, loaded, steamRunning, gameRunning) = await Task.detached {
            let current = library.fingerprint() ^ AddedLibrary.fingerprint()
            return (
                library.isSteamInstalled, current, current == known ? nil : (library.games() + AddedLibrary.games()).inShelfOrder(),
                client.isRunning, sessionGame.map(client.isRunning) ?? false
            )
        }.value
        // Installing Steam started, or a game was added, while the disk was being read.
        if case .installingSteam = phase { return }
        guard changes == addedChanges else { return }

        if self.steamRunning != steamRunning { self.steamRunning = steamRunning }
        if self.hasSteam != hasSteam { self.hasSteam = hasSteam }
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
        let phase = games.isEmpty ? (hasSteam ? Phase.needsLogin : .steamMissing) : .ready
        if self.phase != phase { self.phase = phase }
        // Steam stays up in the background so that Play responds at once and downloads keep going.
        if hasSteam, !steamRunning, !startedSteam {
            startedSteam = true
            try? await client.start()
        }
        advanceSession(gameRunning: gameRunning)
    }

    // MARK: Input

    func handle(_ input: Input) {
        // The controller still reaches Bonfire while Finder is asking for a file, and B is the way out for it.
        if let dialog = NSApp?.modalWindow {
            if case .back = input { (dialog as? NSOpenPanel)?.cancel(nil) }
            return
        }
        usesPointer = false
        if editedRow != nil {
            switch input {
            case .confirm: saveText()
            case .back: cancelText()
            default: break
            }
            return
        }
        if search != nil {
            handleSearch(input)
            return
        }
        if panel != .none {
            handlePanel(input)
            return
        }
        guard phase == .ready else {
            handleSetup(input)
            return
        }
        switch (input, focus) {
        case (.left, .filters): stepFilter(-1)
        case (.right, .filters): stepFilter(1)
        case (.down, .filters): setFocus(visibleGames.isEmpty ? .filters : hasReport ? .session : .actions(0))
        case (.confirm, .filters): setFocus(.shelf)
        case (.left, .shelf): move(-1)
        case (.right, .shelf): move(1)
        case (.up, .shelf): setFocus(visibleGames.isEmpty ? .filters : .actions(0))
        case (.confirm, .shelf): primaryAction()
        case (.left, .actions(let index)): setFocus(.actions(max(index - 1, 0)))
        case (.right, .actions(let index)): setFocus(.actions(min(index + 1, 2)))
        case (.up, .actions): setFocus(hasReport ? .session : .filters)
        case (.up, .session): setFocus(.filters)
        case (.down, .session): setFocus(.actions(0))
        case (.confirm, .session): open(.report)
        case (.down, .actions): setFocus(.shelf)
        case (.confirm, .actions(let index)):
            switch index {
            case 0: primaryAction()
            case 1: preparation == nil ? open(.game) : quit()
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

    private func handleSetup(_ input: Input) {
        let actions = setupActions
        guard !actions.isEmpty else { return }
        switch input {
        case .left, .right:
            var index = setupIndex
            if case .left = input { index -= 1 } else { index += 1 }
            guard actions.indices.contains(index) else { return }
            setupIndex = index
            sound.move(enabled: playsSounds)
        case .confirm:
            sound.confirm(enabled: playsSounds)
            actions[min(setupIndex, actions.count - 1)].run()
        default: break
        }
    }

    private func handlePanel(_ input: Input) {
        if panel == .report {
            switch input {
            case .confirm, .back: closePanel()
            default: break
            }
            return
        }
        let rows = panelRows
        guard !rows.isEmpty else {
            closePanel()
            return
        }
        let row = rows[min(panelRow, rows.count - 1)]
        switch input {
        case .up:
            focusPanelRow(max(panelRow - 1, 0))
            sound.move(enabled: playsSounds)
        case .down:
            focusPanelRow(min(panelRow + 1, rows.count - 1))
            sound.move(enabled: playsSounds)
        case .left: step(row, by: -1)
        case .right: step(row, by: 1)
        case .confirm:
            switch row.kind {
            case .choice(let options, let index, let select): select((index + 1) % options.count)
            case .text: editText(row)
            case .action(let action): action()
            }
            sound.confirm(enabled: playsSounds)
        case .back, .gameSettings, .appSettings:
            closePanel()
        default: break
        }
    }

    /// Sideways: the next option of a choice, or the next button of a row of them.
    private func step(_ row: SettingRow, by delta: Int) {
        switch row.kind {
        case .choice(let options, let index, let select):
            guard options.indices.contains(index + delta) else { return }
            select(index + delta)
        case .text: break
        case .action:
            handlePanel(delta > 0 ? .down : .up)
        }
    }

    func open(_ panel: Panel) {
        guard panel != .game || selected != nil else { return }
        // The panel for adding opens with something already decided in it.
        if panel != .add { closePanel() }
        self.panel = panel
        panelRow = 0
        checkSteam()
        sound.confirm(enabled: playsSounds)
    }

    func closePanel() {
        panel = .none
        editedRow = nil
        isRemovalArmed = false
        // An installer keeps going without its panel.
        if case .installing = adding { return }
        adding = nil
    }

    /// A panel that opens under a resting pointer also counts as entered, and must not take the focus from the keys.
    func pointerEntered(row: Int) {
        if usesPointer { focusPanelRow(row) }
    }

    func focusPanelRow(_ index: Int) {
        guard panelRow != index else { return }
        panelRow = index
        isRemovalArmed = false
    }

    // MARK: Text

    func editText(_ row: SettingRow) {
        guard case .text(let value, _, _) = row.kind else { return }
        draft = value
        editedRow = row.id
    }

    func saveText() {
        guard let row = panelRows.first(where: { $0.id == editedRow }), case .text(let value, _, let save) = row.kind else {
            editedRow = nil
            return
        }
        editedRow = nil
        if draft != value { save(draft) }
    }

    func cancelText() {
        editedRow = nil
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

    // MARK: Adding games

    /// The first screen: what can be done before there is any game.
    var setupActions: [(name: String, run: @MainActor () -> Void)] {
        switch phase {
        case .steamMissing: [("Install Steam", installSteam), ("Add a game", chooseGame)]
        case .needsLogin: [("Open Steam", openSteam), ("Add a game", chooseGame)]
        case .rosettaMissing:
            [("Copy the command", {
                NSPasteboard.general.clearContents()
                NSPasteboard.general.setString("softwareupdate --install-rosetta", forType: .string)
            })]
        default: []
        }
    }

    var canAdd: Bool {
        switch phase {
        case .steamMissing, .needsLogin, .ready: true
        case .loading, .engineMissing, .rosettaMissing, .installingSteam: false
        }
    }

    func chooseGame() {
        guard canAdd else { return }
        if case .installing = adding {
            open(.add)
            return
        }
        guard let url = askForFile(prompt: "Add", message: "Choose the .exe of a game, or its folder.", types: [.exe]) else { return }
        Task { await add(url) }
    }

    private func locate(_ game: Game) {
        guard let added = game.added else { return }
        let message = "Choose where \(added.executable.lastPathComponent) is now, or the folder of the game."
        guard let url = askForFile(prompt: "Choose", message: message, types: [.exe]) else { return }
        Task { await add(url, to: added) }
    }

    private func chooseImage(for game: Game) {
        guard let url = askForFile(prompt: "Choose", message: "Choose a picture for \(game.name). Tall ones fit best.", types: [.image])
        else { return }
        changeAdded {
            if try !AddedLibrary.setImage(url, of: game.id) { notice = "“\(url.lastPathComponent)” is not a picture." }
        }
    }

    private func askForFile(prompt: String, message: String, types: [UTType]) -> URL? {
        let dialog = NSOpenPanel()
        dialog.canChooseDirectories = types == [.exe]
        dialog.allowedContentTypes = types
        dialog.prompt = prompt
        dialog.message = message
        return dialog.runModal() == .OK ? dialog.url : nil
    }

    /// Takes an executable or a folder. `game` is one that is already in the library and moved.
    func add(_ url: URL, to game: AddedGame? = nil) async {
        guard canAdd else { return }
        if case .installing = adding {
            open(.add)
            return
        }
        closePanel()
        closeSearch()
        notice = nil
        locating = game?.id
        guard (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else {
            await consider(GameFolder.Candidate(executable: url))
            return
        }
        let found = await Task.detached { GameFolder.candidates(in: url) }.value
        if let same = found.first(where: { $0.executable.lastPathComponent == game?.executable.lastPathComponent }) {
            finishAdding(same)
        } else if found.count > 1 {
            adding = .choosing(found, in: url)
            open(.add)
        } else if let only = found.first {
            await consider(only, in: url)
        } else {
            notice = "There is no Windows game in “\(url.lastPathComponent)”."
        }
    }

    private func consider(_ candidate: GameFolder.Candidate, in folder: URL? = nil) async {
        let executable = candidate.executable
        switch await Task.detached(operation: { GameFolder.kind(of: executable) }).value {
        case .unsupported:
            notice = "“\(executable.lastPathComponent)” is not a Windows program that Bonfire can open."
        case .installer where locating == nil:
            adding = .installer(executable)
            open(.add)
        case .installer, .game:
            finishAdding(candidate, in: folder)
        }
    }

    private func finishAdding(_ candidate: GameFolder.Candidate, in folder: URL? = nil) {
        closePanel()
        changeAdded {
            var id = locating
            if let id {
                try AddedLibrary.move(id, to: candidate.executable)
                failures[id] = nil
            } else {
                let (game, isNew) = try AddedLibrary.add(candidate, in: folder)
                id = game.id
                notice = isNew ? "Added. Its name, image, and launch arguments are in the game settings." : "Already in your library."
            }
            selectedID = id
        }
        locating = nil
        filter = selectedID.map(preferences.hidden.contains) == true ? .hidden : .installed
        focus = .shelf
    }

    private func runInstaller(_ installer: URL) {
        guard let client else { return }
        adding = .installing(installer.lastPathComponent)
        panelRow = 0
        let engine = client.engine
        Task {
            let result: Result<[GameFolder.Candidate], any Error>
            do {
                try await prepareWindows(engine)
                result = .success(try await Task.detached { try GameProcess.install(installer, engine: engine) }.value)
            } catch {
                result = .failure(error)
            }
            adding = nil
            if panel == .add { panel = .none }
            switch result {
            case .failure(let error): notice = "The installer did not run: \(error)"
            case .success(let found) where found.count > 1:
                closeSearch()
                adding = .choosing(found, in: SteamLibrary.prefix.url.appending(path: "drive_c"))
                open(.add)
            case .success(let found):
                if let only = found.first {
                    finishAdding(only)
                } else {
                    notice = "The installer closed without a new game. If you installed it in another place, add its folder."
                }
            }
        }
    }

    /// Runs a change to the added games and shows its result at once, without waiting for the next read of the library.
    private func changeAdded(_ change: () throws -> Void) {
        addedChanges += 1
        do {
            try change()
        } catch {
            notice = "Could not save the change: \(error.localizedDescription)"
        }
        games = (games.filter { $0.added == nil } + AddedLibrary.games()).inShelfOrder()
        phase = games.isEmpty ? (hasSteam ? .needsLogin : .steamMissing) : .ready
    }

    /// The first time asks, the second one removes. The files of the game stay where they are.
    func remove(_ game: Game) {
        guard !isActive(game) else {
            closePanel()
            notice = "Quit the game before removing it."
            return
        }
        guard isRemovalArmed else {
            if panel != .game { openSettings(for: game) }
            panelRow = panelRows.firstIndex { $0.id == "remove" } ?? 0
            isRemovalArmed = true
            return
        }
        closePanel()
        changeAdded { try AddedLibrary.remove(game.id) }
        guard !games.contains(where: { $0.id == game.id }) else { return }
        failures[game.id] = nil
        if summaries.removeValue(forKey: game.id) != nil { saveSummaries() }
        reports[game.id] = nil
        try? FileManager.default.removeItem(at: Self.reportURL(game.id))
        updatePreferences { preferences in
            preferences.favorites.remove(game.id)
            preferences.hidden.remove(game.id)
            preferences.profiles[game.id] = nil
        }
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
        guard search != nil else { return }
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
        guard let client, hasSteam, !isRefreshing else { return }
        guard session == .idle else {
            notice = "Quit the game before refreshing the library."
            return
        }
        isRefreshing = true
        notice = "Refreshing the library through Steam…"
        Task {
            await client.stopSteam()
            try? await client.start()
            // Steam takes a few seconds to open, sign in, and write the new list.
            try? await Task.sleep(for: .seconds(25))
            isRefreshing = false
            notice = nil
        }
    }

    private func setFocus(_ focus: Focus) {
        guard self.focus != focus else { return }
        self.focus = focus
        sound.move(enabled: playsSounds)
    }

    private func move(_ delta: Int) {
        let visible = visibleGames
        guard !visible.isEmpty else { return }
        let index = min(max(selectionIndex + delta, 0), visible.count - 1)
        guard visible[index].id != selected?.id else { return }
        selectedID = visible[index].id
        notice = nil
        sound.move(enabled: playsSounds)
    }

    private func stepFilter(_ delta: Int) {
        let filters = availableFilters
        let index = (filters.firstIndex(of: filter) ?? 0) + delta
        guard filters.indices.contains(index) else { return }
        filter = filters[index]
        sound.move(enabled: playsSounds)
    }

    // MARK: Actions

    /// The main action of the focused game: play, install, locate, cancel the launch, or quit.
    func primaryAction() {
        guard let game = selected else { return }
        if game.isMissing, !isActive(game) {
            locate(game)
            return
        }
        guard let client else { return }
        notice = nil
        sound.confirm(enabled: playsSounds)
        if isActive(game) {
            preparation?.canSkip == true ? warmupTask?.cancel() : quit()
        } else if game.isInstalled {
            failures[game.id] = nil
            SessionLog.current.remove()
            launch(game, client: client)
        } else if game.downloadProgress == nil {
            do {
                try client.install(game)
                notice = "Confirm the install in the Steam window."
            } catch {
                notice = "Could not reach Steam: \(error)"
            }
        }
    }

    /// Ends the focused game, or stops opening it.
    func quit() {
        guard let game = selected, isActive(game), let client else { return }
        if case .starting = session {
            session = .idle
            preparation = nil
            warmupTask?.cancel()
            // There may be no process to end yet.
            if game.added == nil { return }
        }
        client.stop(game)
    }

    /// Opens a game once everything that it needs is there: the Windows environment, the settings that Steam and Windows
    /// only read when they start, and what would otherwise make it stall.
    private func launch(_ game: Game, client: SteamClient) {
        let request = Session.starting(gameID: game.id, since: .now)
        session = request
        let preferences = preferences
        let games = games
        Task {
            do {
                try await prepareWindows(client.engine)
                guard session == request else { return }
                if client.needsRestart(for: game, preferences: preferences, games: games) { preparation = .restartingSteam }
                try await client.applySettings(for: game, preferences: preferences, games: games)
                // It may have been cancelled, or asked for again, in the meantime.
                guard session == request else { return }
                preparation = nil
                await warmUp(for: game, engine: client.engine)
                guard session == request else { return }
                preparation = nil
                if let added = game.added {
                    try GameProcess.start(added, engine: client.engine, profile: preferences.profile(for: game))
                } else {
                    try client.play(game)
                }
                session = .starting(gameID: game.id, since: .now)
            } catch {
                guard session == request else { return }
                session = .idle
                preparation = nil
                failures[game.id] = "Could not open the game: \(error)"
            }
        }
    }

    private func warmUp(for game: Game, engine: Engine) async {
        let warmup = Warmup(engine: engine)
        let steps = await Task.detached { warmup.steps(for: game) }.value
        guard !steps.isEmpty, case .starting(game.id, _) = session else { return }
        let task = Task {
            for step in steps {
                try Task.checkCancellation()
                switch step {
                case .engine: preparation = .engine
                case .effects(_, let count): preparation = .effects(count: count, progress: nil)
                }
                try await warmup.run(step) { progress in
                    Task { @MainActor in
                        guard case .effects(let count, _) = self.preparation else { return }
                        self.preparation = .effects(count: count, progress: progress)
                    }
                }
            }
        }
        warmupTask = task
        // Skipped or failed, the game does the rest by itself.
        try? await task.value
    }

    /// Creates the Windows environment that Steam and the added games share, unless it is already there.
    private func prepareWindows(_ engine: Engine) async throws {
        while isPreparing {
            try await Task.sleep(for: .milliseconds(500))
        }
        guard !SteamLibrary.prefix.exists else { return }
        isPreparing = true
        defer { isPreparing = false }
        try await Task.detached { try SteamLibrary.prefix.create(using: engine) }.value
    }

    func toggleFavorite() {
        guard let game = selected else { return }
        updatePreferences { $0.favorites.formSymmetricDifference([game.id]) }
        sound.confirm(enabled: playsSounds)
    }

    func installSteam() {
        guard let client else { return }
        // Both would be changing the same Windows environment.
        guard session == .idle, !isPreparing, adding == nil else {
            notice = "Quit the game or the installer before installing Steam."
            return
        }
        panel = .none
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
                try await client.start()
                startedSteam = true
                phase = .needsLogin
            } catch {
                phase = .steamMissing
                notice = "Installing Steam failed: \(error)"
            }
        }
    }

    func openSteam() {
        guard let client else { return }
        notice = "Opening Steam. Sign in to your account in its window."
        Task {
            do { try await client.start() } catch { notice = "Could not open Steam: \(error)" }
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
            try? await client.start()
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
        checkSteam()
    }

    private func checkSteam() {
        guard let client, let game = selected else { return }
        restartsSteam = client.needsRestart(for: game, preferences: preferences, games: games)
    }

    // MARK: Panels

    var panelRows: [SettingRow] {
        switch panel {
        case .none, .report: []
        case .game: selected.map(gameRows) ?? []
        case .app: appRows
        case .add: addRows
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
            SettingRow(
                id: "old-direct3d",
                title: "DirectX 8 and 9",
                detail: (profile.oldDirect3D == .fast
                    ? "For older games. Fast draws them about twice as fast as Safe."
                    : "Slower, and without the latency and the limit above, but new effects stall it less. For games that Fast draws wrong.")
                    + (restartsSteam ? " Steam restarts on the next Play to apply this." : ""),
                kind: .choice(options: ["Fast", "Safe"], index: profile.oldDirect3D == .fast ? 0 : 1) { index in
                    setProfile { $0.oldDirect3D = index == 0 ? .fast : .safe }
                }
            ),
            SettingRow(
                id: "metalfx",
                title: "DLSS with MetalFX",
                detail: profile.usesMetalFX
                    ? "Turn on DLSS in the game too, in Balanced or Performance. Quality can be slower than no DLSS at all."
                    : "For heavy games: they draw fewer pixels, and MetalFX fills in the rest. Light games can get slower.",
                kind: .choice(options: ["Off", "On"], index: profile.usesMetalFX ? 1 : 0) { index in
                    setProfile { $0.usesMetalFX = index == 1 }
                }
            ),
        ]
        if let added = game.added {
            rows.append(
                SettingRow(
                    id: "name",
                    title: "Name",
                    kind: .text(added.name, placeholder: "") { name in
                        self.changeAdded { try AddedLibrary.rename(game.id, to: name) }
                    }
                )
            )
            rows.append(
                SettingRow(
                    id: "arguments",
                    title: "Launch arguments",
                    detail: "What the game receives when it opens. Put quotes around anything with spaces in it.",
                    kind: .text(added.arguments, placeholder: "None") { arguments in
                        self.changeAdded { try AddedLibrary.setArguments(arguments, of: game.id) }
                    }
                )
            )
        }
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
        if game.added != nil {
            rows.append(SettingRow(id: "image", title: "Change image…", kind: .action { self.chooseImage(for: game) }))
        }
        if game.isInstalled, game.added == nil {
            rows.append(
                SettingRow(
                    id: "uninstall",
                    title: "Uninstall",
                    detail: "Deletes the game files from this Mac. Steam asks for confirmation first.",
                    kind: .action { self.uninstall(game) }
                )
            )
        }
        if let files = game.files {
            rows.append(
                SettingRow(
                    id: "files",
                    title: "Show files",
                    kind: .action { NSWorkspace.shared.activateFileViewerSelecting([files]) }
                )
            )
        }
        if game.added != nil {
            rows.append(
                SettingRow(
                    id: "remove",
                    title: isRemovalArmed ? "Remove it?" : "Remove from library",
                    detail: isRemovalArmed
                        ? "Press again to remove it. The files of the game stay on your Mac."
                        : "Takes the game off this list. Its files stay on your Mac, where they are.",
                    kind: .action { self.remove(game) }
                )
            )
        }
        return rows
    }

    private var addRows: [SettingRow] {
        switch adding {
        case .choosing(let candidates, let folder):
            candidates.prefix(5).map { candidate in
                SettingRow(
                    id: candidate.executable.path,
                    title: candidate.executable.lastPathComponent,
                    detail: folderName(of: candidate.executable, in: folder),
                    kind: .action { self.finishAdding(candidate, in: folder) }
                )
            }
        case .installer(let url):
            [
                SettingRow(id: "run", title: "Run the installer", kind: .action { self.runInstaller(url) }),
                SettingRow(
                    id: "add", title: "Add it as a game",
                    kind: .action { self.finishAdding(GameFolder.Candidate(executable: url)) }
                ),
            ]
        case .installing:
            [SettingRow(id: "stop", title: "Stop the installer", kind: .action { GameProcess.stopInstaller() })]
        case nil: []
        }
    }

    /// Where a program is, from the folder that was given.
    private func folderName(of executable: URL, in folder: URL) -> String {
        let parts = executable.deletingLastPathComponent().pathComponents.dropFirst(folder.standardizedFileURL.pathComponents.count)
        return parts.isEmpty ? folder.lastPathComponent : parts.joined(separator: "/")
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
                detail: "Shows fps and frame time over the game. Steam games show it after Steam restarts.",
                kind: toggle(\.showsPerformanceHUD)
            ),
            SettingRow(
                id: "playstation",
                title: "Native PlayStation controller",
                detail: "Only for games made for this controller; most need Off, which presents it as an Xbox one. "
                    + (hasSteam ? "Steam restarts on the next Play to change it." : "Changes on the next Play."),
                kind: toggle(\.usesNativePlayStationController)
            ),
            SettingRow(
                id: "steam",
                title: !hasSteam ? "Install Steam" : steamRunning ? "Restart Steam" : "Open Steam",
                detail: !hasSteam ? "Brings the games of your Steam account to this library."
                    : steamRunning ? "Fixes a Steam that stopped responding." : nil,
                kind: .action { !self.hasSteam ? self.installSteam() : self.steamRunning ? self.restartSteam() : self.openSteam() }
            ),
            SettingRow(
                id: "sessions",
                title: "Clear measurements",
                detail: summaries.isEmpty
                    ? "No measurements saved."
                    : summaries.count == 1 ? "1 game with a saved measurement." : "\(summaries.count) games with saved measurements.",
                kind: .action {
                    self.summaries = [:]
                    self.reports = [:]
                    try? FileManager.default.removeItem(at: Self.summariesURL)
                    try? FileManager.default.removeItem(at: Self.reportsFolder)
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
            } else if !isPreparing, preparation == nil, Date.now.timeIntervalSince(since) > Self.startTimeout {
                session = .idle
                failures[id] = failureCause(for: id, opened: false)
            }
        case .playing(let id, let since):
            guard !gameRunning else { return }
            session = .idle
            let seconds = Date.now.timeIntervalSince(since)
            if id < 0, seconds >= Self.shortestRealSession {
                changeAdded { try AddedLibrary.recordSession(of: id, seconds: seconds) }
            }
            if seconds < Self.shortestRealSession {
                failures[id] = failureCause(for: id, opened: true)
            } else {
                finishSession(of: id)
            }
        }
    }

    /// Reads what was measured. The log of an evening takes seconds to read, so the window does not wait for it.
    private func finishSession(of id: Int) {
        let game = games.first { $0.id == id }
        let engine = client?.engine
        Task {
            let results = await Task.detached {
                if let game, let engine { Warmup(engine: engine).markReady(game) }
                return SessionLog.current.results()
            }.value
            // The game may have been removed in the meantime.
            guard let results, games.contains(where: { $0.id == id }) else { return }
            summaries[id] = results.summary
            reports[id] = results.report
            saveSummaries()
            try? FileManager.default.createDirectory(at: Self.reportsFolder, withIntermediateDirectories: true)
            try? JSONEncoder().encode(results.report).write(to: Self.reportURL(id))
        }
    }

    private static func reportURL(_ id: Int) -> URL {
        reportsFolder.appending(path: "\(id).json")
    }

    /// Games measured by an older version only have the summary.
    var hasReport: Bool {
        selected.map { reports[$0.id] != nil } ?? false
    }

    private func saveSummaries() {
        if let data = try? JSONEncoder().encode(summaries) {
            try? data.write(to: Self.summariesURL)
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
        if game?.added != nil {
            return "\(what) If its folder has another program, try adding that one."
        }
        return "\(what) Check whether Steam is asking for confirmation in its window."
    }
}
