import BonfireKit
import SwiftUI

/// The launcher: a bar, the dark panel with the focused game, and the shelf with the others.
struct LibraryView: View {
    @Bindable var model: LibraryModel

    @State private var controller = ControllerInput()
    @State private var controllerConnected = false
    @FocusState private var focused: Bool

    var body: some View {
        VStack(spacing: 0) {
            Bar(model: model)
                .frame(height: 60)
            Stage(model: model)
                .padding(.horizontal, 14)
            if model.phase == .ready {
                Shelf(model: model)
                Hints(model: model, controllerConnected: controllerConnected)
                    // With a hand on the mouse, key hints are noise.
                    .opacity(model.usesPointer ? 0 : 1)
                    .animation(.easeOut(duration: 0.2), value: model.usesPointer)
                    .padding(.bottom, 14)
            } else {
                Color.clear.frame(height: 14)
            }
        }
        .background(Palette.back)
        .foregroundStyle(Palette.ink)
        .ignoresSafeArea()
        .preferredColorScheme(model.colorScheme)
        .focusable()
        .focusEffectDisabled()
        .focused($focused)
        .onKeyPress(.leftArrow) { send(.left) }
        .onKeyPress(.rightArrow) { send(.right) }
        .onKeyPress(.upArrow) { send(.up) }
        .onKeyPress(.downArrow) { send(.down) }
        .onKeyPress(.return) { send(.confirm) }
        .onKeyPress(.escape) { send(.back) }
        .onKeyPress(.delete) {
            guard model.editedRow == nil else { return .ignored }
            model.deleteSearchCharacter()
            return model.search == nil ? .ignored : .handled
        }
        .onKeyPress(characters: .alphanumerics.union(.whitespaces).union(.punctuationCharacters)) { press in
            // With ⌘ or ⌃ it is a system shortcut, not text.
            guard press.modifiers.isDisjoint(with: [.command, .control]), model.editedRow == nil else { return .ignored }
            model.type(press.characters)
            return .handled
        }
        .onContinuousHover { phase in
            if case .active = phase {
                model.pointerMoved()
            }
        }
        .dropDestination(for: URL.self) { urls, _ in
            guard let url = urls.first, model.canAdd else { return false }
            Task { await model.add(url) }
            return true
        } isTargeted: { model.isDropTarget = $0 && model.canAdd }
        // A text field takes the keyboard while it is open.
        .onChange(of: model.editedRow) { _, row in
            if row == nil { focused = true }
        }
        .onAppear {
            focused = true
            model.start()
            controller.onInput = { model.handle($0) }
            controller.onConnectionChange = { controllerConnected = $0 }
            controller.start()
        }
    }

    private func send(_ input: Input) -> KeyPress.Result {
        guard model.editedRow == nil else { return .ignored }
        model.handle(input)
        return .handled
    }
}

// MARK: Bar

/// The mark on the left, the slices of the library in the middle, tools on the right.
private struct Bar: View {
    @Bindable var model: LibraryModel
    @Namespace private var mark
    @Environment(\.colorScheme) private var scheme

    var body: some View {
        HStack(spacing: 12) {
            HStack(spacing: 9) {
                Mark().frame(width: 28, height: 28)
                Text("Bonfire").font(.wide(16, .heavy))
            }
            // Clear of the buttons of the window.
            .padding(.leading, 84)
            .frame(maxWidth: .infinity, alignment: .leading)
            if model.phase == .ready {
                filters
            }
            tools.frame(maxWidth: .infinity, alignment: .trailing)
        }
        .padding(.horizontal, 14)
        .animation(.liquid, value: model.search == nil)
        .animation(.liquid, value: model.filter)
    }

    private var filters: some View {
        HStack(spacing: 0) {
            ForEach(model.availableFilters, id: \.self) { filter in
                let isOn = filter == model.filter && model.search == nil
                Button {
                    model.setFilter(filter)
                } label: {
                    Text(filter.title)
                        .font(.system(size: 13, weight: .semibold))
                        .fixedSize()
                        .padding(.horizontal, 16)
                        .frame(height: 36)
                        .foregroundStyle(isOn ? Palette.onInk : Palette.ink)
                        .background {
                            if isOn {
                                Capsule(style: .circular).fill(Palette.ink).matchedGeometryEffect(id: "mark", in: mark)
                            }
                        }
                        .contentShape(.capsule)
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(isOn ? .isSelected : [])
            }
        }
        .background(Palette.mist, in: .capsule(style: .circular))
        .focusRing(model.focus == .filters && !model.usesPointer, color: Palette.hot)
    }

    private var tools: some View {
        HStack(spacing: 6) {
            if model.phase == .ready {
                HStack(spacing: 7) {
                    if model.hasSteam {
                        Circle().fill(model.steamRunning ? Palette.run : Palette.off).frame(width: 8, height: 8)
                        Text(model.steamRunning ? "Steam" : "Steam closed")
                    }
                    TimelineView(.everyMinute) { context in
                        Text(context.date, format: .dateTime.hour().minute()).monospacedDigit()
                    }
                    .padding(.leading, 7)
                }
                .font(.system(size: 13, weight: .medium))
                .foregroundStyle(Palette.soft)
                .fixedSize()
                .padding(.trailing, 8)
                if let search = model.search {
                    searchField(search).transition(.scale(scale: 0.6, anchor: .trailing).combined(with: .opacity))
                } else {
                    tool("magnifyingglass", "Search games", action: model.openSearch)
                }
                tool("plus", "Add a game", action: model.chooseGame)
                if model.hasSteam {
                    tool("arrow.clockwise", model.isRefreshing ? "Refreshing the library" : "Refresh library", action: model.refreshLibrary)
                        .disabled(model.isRefreshing)
                }
                tool("gearshape.fill", "Bonfire settings") { model.panel == .app ? model.closePanel() : model.open(.app) }
            }
            tool(scheme == .dark ? "sun.max.fill" : "moon.fill", "Switch light and dark") {
                model.setLook(scheme == .dark ? .light : .dark)
            }
        }
    }

    private func tool(_ symbol: String, _ name: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol).contentTransition(.symbolEffect(.replace))
        }
        .buttonStyle(Pill(isRound: true))
        .help(name)
        .accessibilityLabel(name)
    }

    /// Not a text field: the whole window listens to the keyboard, and a controller keeps working.
    private func searchField(_ search: String) -> some View {
        HStack(spacing: 8) {
            Image(systemName: "magnifyingglass").font(.system(size: 13, weight: .semibold))
            Text(search.isEmpty ? "Type a name" : search)
                .foregroundStyle(search.isEmpty ? Palette.soft : Palette.ink)
                .lineLimit(1)
                .truncationMode(.head)
                .frame(maxWidth: .infinity, alignment: .leading)
            Button(action: model.closeSearch) {
                Image(systemName: "xmark").font(.system(size: 9, weight: .heavy)).frame(width: 22, height: 22).contentShape(.circle)
            }
            .buttonStyle(.plain)
            .accessibilityLabel("Close search")
        }
        .font(.system(size: 13, weight: .medium))
        .padding(.leading, 13)
        .padding(.trailing, 7)
        .frame(width: 190, height: 36)
        .background(Palette.mist, in: .capsule(style: .circular))
    }
}

// MARK: Stage

/// The dark panel. It shows the focused game, the settings, or what is missing before the first game.
private struct Stage: View {
    @Bindable var model: LibraryModel

    var body: some View {
        GeometryReader { proxy in
            let cover = Self.cover(in: proxy.size)
            ZStack(alignment: .topLeading) {
                // The report draws the session with dots of its own.
                Dots(hearth: hearth, power: power, isMoving: isMoving).opacity(model.panel == .report ? 0 : 1)
                content(cover: cover)
                    .frame(width: proxy.size.width, height: proxy.size.height)
            }
        }
        .foregroundStyle(.white)
        .background(Palette.panel)
        .clipShape(.rect(cornerRadius: 44, style: .continuous))
        .animation(.liquid, value: model.panel)
        .animation(.liquid, value: model.phase)
        .animation(.liquid, value: model.isDropTarget)
    }

    /// The cover of the focused game stands at the right, on the fire.
    static func cover(in size: CGSize) -> CGRect {
        let height = min(size.height - 96, 560)
        let width = height * 2 / 3
        return CGRect(x: size.width - width - max(size.width * 0.09, 90), y: (size.height - height) / 2, width: width, height: height)
    }

    private var isSetup: Bool { model.phase != .ready || model.isDropTarget }

    private func hearth(_ size: CGSize) -> (center: CGPoint, reach: Double) {
        if isSetup {
            let reach = min(size.height * 0.36, 260)
            return (CGPoint(x: size.width - reach - 110, y: size.height * 0.8), reach)
        }
        let cover = Self.cover(in: size)
        return (CGPoint(x: cover.midX, y: size.height), cover.width * 1.12)
    }

    private var power: Double {
        if model.isDropTarget { return 0.7 }
        if model.panel != .none { return 0 }
        guard model.phase == .ready else { return model.phase == .loading ? 0 : 0.7 }
        guard let game = model.selected else { return 0 }
        return model.isActive(game) ? 1.12 : 0.62
    }

    private var isMoving: Bool {
        if case .installingSteam = model.phase { return true }
        guard model.panel == .none, case .starting(let id, _) = model.session else { return false }
        return id == model.selected?.id
    }

    @ViewBuilder
    private func content(cover: CGRect) -> some View {
        if model.isDropTarget {
            Setup(title: ["Drop it to", "add the game"], detail: "The .exe of the game, or its whole folder.")
        } else if model.panel == .add {
            AddPanel(model: model)
                .transition(.scale(scale: 0.94).combined(with: .opacity))
        } else {
            library(cover: cover)
        }
    }

    @ViewBuilder
    private func library(cover: CGRect) -> some View {
        switch model.phase {
        case .loading:
            Color.clear
        case .engineMissing:
            Setup(
                title: ["The engine", "is missing"],
                detail: "Run runtime/scripts/build-all.sh in the project folder, then open Bonfire again."
            )
        case .rosettaMissing:
            Setup(
                title: ["Bonfire needs", "Rosetta"],
                detail: "It is a free part of macOS that runs Windows games on Apple silicon. Copy the command, run it in Terminal, and Bonfire continues by itself.",
                model: model
            )
        case .steamMissing:
            Setup(
                title: ["Play your", "Windows games"],
                detail: model.notice ?? "Bonfire downloads the official Steam installer and sets everything up in about a minute. Or add any game you already have.",
                model: model
            )
        case .installingSteam(let step):
            Setup(title: ["Setting up", "Steam"], detail: step)
        case .needsLogin:
            Setup(
                title: ["Sign in", "to Steam"],
                detail: model.notice ?? "Its window opens in a moment. Once you sign in, your games appear here.",
                model: model
            )
        case .ready:
            if model.panel == .report, let game = model.selected, let report = model.reports[game.id] {
                ReportPanel(model: model, game: game, report: report)
                    .transition(.scale(scale: 0.94).combined(with: .opacity))
            } else if model.panel != .none {
                SettingsPanel(model: model)
                    .transition(.scale(scale: 0.94).combined(with: .opacity))
            } else if let game = model.selected {
                GameView(model: model, game: game, cover: cover)
                    .transition(.scale(scale: 0.94).combined(with: .opacity))
            } else {
                Empty(filter: model.filter, search: model.search, notice: model.notice)
            }
        }
    }
}

/// Before the first game: what to do, next to a big fire.
private struct Setup: View {
    let title: [String]
    let detail: String
    /// Present when there is something to press.
    var model: LibraryModel?

    var body: some View {
        GeometryReader { proxy in
            let reach = min(proxy.size.height * 0.36, 260)
            Logs(color: .white, rim: Palette.panel)
                .frame(width: reach * 1.55, height: reach * 0.6)
                .position(x: proxy.size.width - reach - 110, y: proxy.size.height * 0.82)
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 16) {
                VStack(alignment: .leading, spacing: -6) {
                    ForEach(title, id: \.self) { Text($0) }
                }
                .font(.wide(50, .black))
                .tracking(-1.5)
                .fixedSize()
                .accessibilityElement(children: .combine)
                Text(detail)
                    .font(.system(size: 15, weight: .medium))
                    .lineSpacing(3)
                    .foregroundStyle(.white.opacity(0.7))
                    .frame(maxWidth: 420, alignment: .leading)
                    .fixedSize(horizontal: false, vertical: true)
                if let model {
                    HStack(spacing: 10) {
                        ForEach(Array(model.setupActions.enumerated()), id: \.offset) { index, action in
                            Button(action.name, action: action.run)
                                .buttonStyle(
                                    Pill(
                                        tone: index == 0 ? .hot : .ghost, isLarge: true,
                                        isFocused: index == model.setupIndex && !model.usesPointer
                                    )
                                )
                        }
                    }
                }
            }
            .padding(48)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomLeading)
        }
    }
}

private struct Empty: View {
    let filter: Filter
    let search: String?
    let notice: String?

    var body: some View {
        VStack(spacing: 10) {
            Text(text.title).font(.wide(28))
            Text(notice ?? text.detail).font(.system(size: 15, weight: .medium)).foregroundStyle(.white.opacity(0.7))
        }
        .multilineTextAlignment(.center)
    }

    private var text: (title: String, detail: String) {
        if search?.isEmpty == false { return ("No games with that name", "Esc goes back to your library.") }
        return switch filter {
        case .installed: ("No games installed", "Choose a game in All and install it from there, or add one you have.")
        case .favorites: ("No favorites yet", "Star a game and it appears here.")
        default: ("Nothing here", "Go back to All to see your library.")
        }
    }
}

/// The focused game: its last session, its name, what to do with it, and its cover.
private struct GameView: View {
    @Bindable var model: LibraryModel
    let game: Game
    let cover: CGRect

    var body: some View {
        ZStack(alignment: .topLeading) {
            VStack(alignment: .leading, spacing: 0) {
                if let summary = model.summaries[game.id] {
                    if model.hasReport {
                        Button { model.open(.report) } label: { Session(summary: summary, opens: true).padding(.horizontal, 22).padding(.vertical, 10) }
                            .buttonStyle(.plain)
                            .focusRing(model.focus == .session && !model.usesPointer, color: Palette.hot)
                            // The text stays in line with the name of the game; only the ring goes around it.
                            .padding(.horizontal, -22).padding(.vertical, -10)
                            .help("See the last session")
                    } else {
                        Session(summary: summary, opens: false)
                    }
                }
                Spacer(minLength: 16)
                Text(game.name)
                    .font(.wide(50, .black))
                    .tracking(-1.5)
                    .lineSpacing(-4)
                    .lineLimit(3)
                    .minimumScaleFactor(0.5)
                    .accessibilityAddTraits(.isHeader)
                status
                    .font(.system(size: 15, weight: .medium))
                    .foregroundStyle(.white.opacity(0.7))
                    .padding(.top, 14)
                actions.padding(.top, 24)
            }
            .padding(48)
            .frame(width: max(cover.minX - 20, 320), alignment: .leading)
            .frame(maxHeight: .infinity, alignment: .bottomLeading)

            CoverView(game: game, maxPixel: 1200)
                .clipShape(.rect(cornerRadius: 30, style: .continuous))
                .frame(width: cover.width, height: cover.height)
                .offset(x: cover.minX, y: cover.minY)
                .accessibilityHidden(true)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }

    @ViewBuilder
    private var actions: some View {
        if let preparation = model.preparation, model.isActive(game) {
            HStack(spacing: 10) {
                if preparation.canSkip {
                    Button("Skip", action: model.primaryAction)
                        .buttonStyle(Pill(tone: .hot, isLarge: true, isFocused: isFocused(0)))
                }
                Button("Cancel", action: model.quit)
                    .buttonStyle(Pill(tone: .ghost, isLarge: true, isFocused: isFocused(1) || !preparation.canSkip && isFocused(0)))
            }
        } else {
            gameActions
        }
    }

    private var gameActions: some View {
        HStack(spacing: 10) {
            Button(primaryTitle, action: model.primaryAction)
                .buttonStyle(Pill(tone: game.downloadProgress == nil ? .hot : .ghost, isLarge: true, isFocused: isFocused(0)))
                .allowsHitTesting(game.downloadProgress == nil)
            Button { model.open(.game) } label: { Image(systemName: "slider.horizontal.3") }
                .buttonStyle(Pill(tone: .ghost, isRound: true, isLarge: true, isFocused: isFocused(1)))
                .help("Game settings")
                .accessibilityLabel("Game settings")
            Button { model.toggleFavorite() } label: {
                Image(systemName: model.isFavorite(game) ? "star.fill" : "star")
                    .foregroundStyle(model.isFavorite(game) ? Palette.hot : .white)
            }
            .buttonStyle(Pill(tone: .ghost, isRound: true, isLarge: true, isFocused: isFocused(2)))
            .help(model.isFavorite(game) ? "Remove from favorites" : "Add to favorites")
            .accessibilityLabel(model.isFavorite(game) ? "Remove from favorites" : "Add to favorites")
        }
    }

    private func isFocused(_ index: Int) -> Bool {
        model.focus == .actions(index) && !model.usesPointer
    }

    private var primaryTitle: String {
        if case .starting(let id, _) = model.session, id == game.id { return "Cancel" }
        if model.isActive(game) { return "Quit game" }
        if game.downloadProgress != nil { return "Downloading" }
        if game.isMissing { return "Locate…" }
        return game.isInstalled ? "Play" : "Install"
    }

    /// One line: what is happening now, or else what is known about the game.
    @ViewBuilder
    private var status: some View {
        if case .starting(let id, _) = model.session, id == game.id {
            starting
        } else if case .playing(let id, let since) = model.session, id == game.id {
            TimelineView(.periodic(from: since, by: 60)) { context in
                let minutes = Int(context.date.timeIntervalSince(since) / 60)
                Text(minutes < 1 ? "Playing for less than a minute" : "Playing for \(minutes) min")
            }
        } else if let progress = game.downloadProgress {
            VStack(alignment: .leading, spacing: 12) {
                Text("\(Int((progress * 100).rounded()))% downloaded by Steam")
                DotProgress(value: progress)
            }
        } else if let added = game.added, game.isMissing, model.notice == nil {
            warning("\(added.executable.lastPathComponent) is not where it was. If it is on another disk, connect it. If it moved, locate it.")
        } else if let failure = model.failures[game.id] {
            warning(failure)
        } else if let notice = model.notice {
            Text(notice)
        } else if let antiCheat = game.antiCheat {
            warning("Uses \(antiCheat), which does not run on Wine. It probably won't open.")
        } else {
            Text(facts)
        }
    }

    @ViewBuilder
    private var starting: some View {
        switch model.preparation {
        case .restartingSteam: Text("Restarting Steam to apply your settings…")
        case .engine: Text("Getting the engine ready. This only takes time once, and after an update.")
        case .effects(let count, let progress):
            VStack(alignment: .leading, spacing: 12) {
                Text("Getting \(count) effects ready again, so that they do not stall the game…")
                if let progress { DotProgress(value: progress) }
            }
        case nil:
            Text(model.isPreparing ? "Preparing the Windows environment…" : game.added == nil ? "Opening through Steam…" : "Opening…")
        }
    }

    private func warning(_ text: String) -> some View {
        Label { Text(text) } icon: { Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(Palette.hot) }
            .fixedSize(horizontal: false, vertical: true)
    }

    private var facts: String {
        let played =
            switch game.playtimeMinutes {
            case 0: "Not played yet"
            case ..<60: "\(game.playtimeMinutes) min played"
            default: "\(game.playtimeMinutes / 60) h played"
            }
        guard let last = game.lastPlayed else { return played }
        // The app is in English whatever the language of the Mac.
        return "\(played), last on " + last.formatted(.dateTime.day().month(.wide).year().locale(Locale(identifier: "en_US")))
    }
}

/// What was measured the last time the game ran.
private struct Session: View {
    let summary: SessionSummary
    /// There is more to see behind it.
    let opens: Bool

    var body: some View {
        HStack(alignment: .top, spacing: 34) {
            fact("\(Int(summary.framesPerSecond.rounded())) fps", "Last session")
            if let delay = summary.presentToDisplay {
                fact("\(Int(delay.rounded())) ms", "Frame to screen")
            }
            fact(summary.hitches == 0 ? "None" : "\(summary.hitches)", "Hitches")
            if opens {
                Image(systemName: "chevron.right").font(.system(size: 13, weight: .bold)).foregroundStyle(.white.opacity(0.65))
                    .frame(maxHeight: .infinity)
            }
        }
        .fixedSize()
        .contentShape(.rect)
    }

    private func fact(_ value: String, _ label: String) -> some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(value).font(.wide(17, .heavy))
            Text(label).font(.system(size: 13, weight: .medium)).foregroundStyle(.white.opacity(0.65))
        }
        .fixedSize()
        .accessibilityElement(children: .combine)
    }
}

/// Progress in dots that heat up from left to right.
private struct DotProgress: View {
    let value: Double
    private static let count = 24

    var body: some View {
        HStack(spacing: 5) {
            ForEach(0..<Self.count, id: \.self) { index in
                let isLit = Double(index) < value * Double(Self.count)
                Circle()
                    .fill(isLit ? Palette.heat[index * 4 / Self.count] : .white.opacity(0.2))
                    .frame(width: 9, height: 9)
                    .scaleEffect(isLit ? 1 : 0.45)
            }
        }
        .animation(.liquid, value: value)
        .accessibilityHidden(true)
    }
}

// MARK: Shelf

private struct Shelf: View {
    @Bindable var model: LibraryModel

    static let tile = CGSize(width: 96, height: 144)

    var body: some View {
        ScrollViewReader { scroll in
            ScrollView(.horizontal) {
                // Lazy: a library can have hundreds of games, and only the covers on screen are decoded.
                LazyHStack(spacing: 14) {
                    ForEach(model.visibleGames) { game in
                        Tile(model: model, game: game, isOn: game.id == model.selected?.id)
                    }
                }
                .padding(.horizontal, 30)
                .padding(.vertical, 18)
            }
            .scrollIndicators(.never)
            .onChange(of: model.selected?.id) { _, id in
                withAnimation(.liquid) { scroll.scrollTo(id, anchor: .center) }
            }
        }
        .frame(height: Self.tile.height + 36)
    }
}

private struct Tile: View {
    let model: LibraryModel
    let game: Game
    let isOn: Bool

    @State private var isHovered = false

    var body: some View {
        Button {
            model.select(game)
        } label: {
            CoverView(game: game, maxPixel: 320)
                .frame(width: Shelf.tile.width, height: Shelf.tile.height)
                .opacity(game.isInstalled || isOn || isHovered ? 1 : 0.45)
                .overlay(alignment: .topTrailing) {
                    VStack(spacing: 4) {
                        if model.isFavorite(game) { badge("star.fill") }
                        if game.isMissing { badge("exclamationmark.triangle.fill") }
                    }
                    .padding(6)
                }
                .overlay(alignment: .bottom) {
                    if let progress = game.downloadProgress {
                        Capsule(style: .circular).fill(Color(white: 0.09))
                            .overlay(alignment: .leading) {
                                Capsule(style: .circular).fill(Palette.hot).frame(width: max(8, 72 * progress))
                            }
                            .frame(width: 72, height: 8)
                            .padding(.bottom, 10)
                    }
                }
                .clipShape(.rect(cornerRadius: 18, style: .continuous))
                .overlay {
                    if isOn {
                        RoundedRectangle(cornerRadius: 23, style: .continuous)
                            .strokeBorder(model.focus == .shelf || model.usesPointer ? Palette.hot : Palette.off, lineWidth: 3)
                            .padding(-6)
                    }
                }
                .scaleEffect(isHovered && !isOn ? 1.04 : 1)
                .contentShape(.rect(cornerRadius: 18))
        }
        .buttonStyle(.plain)
        .animation(.liquid, value: isHovered)
        .onHover { isHovered = $0 }
        .simultaneousGesture(TapGesture(count: 2).onEnded { model.play(game) })
        .contextMenu { TileMenu(model: model, game: game) }
        .help(game.name)
        .accessibilityLabel(game.isMissing ? "\(game.name), not found" : game.name)
        .accessibilityAddTraits(isOn ? .isSelected : [])
    }

    private func badge(_ symbol: String) -> some View {
        Image(systemName: symbol)
            .font(.system(size: 10, weight: .bold))
            .foregroundStyle(Palette.hot)
            .frame(width: 24, height: 24)
            .background(Color(white: 0.09), in: .circle)
    }
}

/// The cover of a game, or its name when there is no art for it, below the icon of its executable if it has one.
private struct CoverView: View {
    let game: Game
    let maxPixel: Int

    var body: some View {
        if let art = game.cover ?? game.hero {
            ArtView(url: art, maxPixel: maxPixel).background(Palette.blank)
        } else {
            GeometryReader { proxy in
                let side = proxy.size.width
                VStack(alignment: .leading, spacing: 0) {
                    if let icon = game.icon {
                        ArtView(url: icon, maxPixel: 256).frame(width: side * 0.42, height: side * 0.42)
                    }
                    Spacer(minLength: 0)
                    Text(game.name)
                        .font(.wide(side * 0.13, .heavy))
                        .foregroundStyle(.white)
                        .minimumScaleFactor(0.6)
                }
                .padding(side * 0.12)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomLeading)
                .background(Palette.blank)
            }
        }
    }
}

/// What a right click on a cover offers: the same actions as the screen, without focusing the game first.
private struct TileMenu: View {
    let model: LibraryModel
    let game: Game

    var body: some View {
        if model.isActive(game) {
            Button("Quit game") {
                model.select(game)
                model.quit()
            }
        } else if game.isMissing {
            Button("Locate…") { model.play(game) }
        } else if game.isInstalled {
            Button("Play") { model.play(game) }
        } else if game.downloadProgress == nil {
            Button("Install") { model.play(game) }
        }
        Divider()
        Button(model.isFavorite(game) ? "Remove from favorites" : "Add to favorites") { model.toggleFavorite(game) }
        Button(model.isHidden(game) ? "Show in library" : "Hide from library") { model.toggleHidden(game) }
        Divider()
        Button("Game settings…") { model.openSettings(for: game) }
        if game.isInstalled, game.added == nil {
            Button("Uninstall…", role: .destructive) { model.uninstall(game) }
        }
        if let files = game.files {
            Button("Show game files") { NSWorkspace.shared.activateFileViewerSelecting([files]) }
        }
        if game.added != nil {
            Button("Remove from library…", role: .destructive) { model.remove(game) }
        }
    }
}

/// Discreet reminder of how to navigate, with the names used by the current device.
private struct Hints: View {
    let model: LibraryModel
    let controllerConnected: Bool

    var body: some View {
        HStack(spacing: 20) {
            if model.panel != .report {
                hint(controllerConnected ? "dpad.fill" : "arrow.up.and.down.and.arrow.left.and.right", "Navigate")
                hint(controllerConnected ? "a.circle.fill" : "return", confirmLabel)
            }
            if model.panel != .none || model.search != nil {
                hint(controllerConnected ? "b.circle.fill" : "escape", "Back")
            } else if controllerConnected {
                hint("x.circle.fill", "Game settings")
                hint("y.circle.fill", "Favorite")
            } else {
                hint("keyboard", "Type to search")
            }
        }
        .font(.system(size: 13, weight: .medium))
        .foregroundStyle(Palette.soft)
        .frame(height: 18)
    }

    private var confirmLabel: String {
        if model.editedRow != nil { return "Save" }
        if model.panel == .add { return "Choose" }
        if model.panel != .none { return "Change" }
        guard let game = model.selected, model.focus != .filters, model.search == nil else { return "Choose" }
        switch model.focus {
        case .session: return "See the last session"
        case _ where model.isActive(game) && model.preparation != nil:
            return model.focus == .actions(1) || model.preparation?.canSkip == false ? "Cancel" : "Skip"
        case .actions(1): return "Game settings"
        case .actions(2): return model.isFavorite(game) ? "Remove from favorites" : "Add to favorites"
        default:
            if model.isActive(game) { return "Quit" }
            if game.downloadProgress != nil { return "Downloading" }
            if game.isMissing { return "Locate" }
            return game.isInstalled ? "Play" : "Install"
        }
    }

    private func hint(_ symbol: String, _ label: String) -> some View {
        HStack(spacing: 6) {
            Image(systemName: symbol)
            Text(label)
        }
    }
}
