import AppKit
import BonfireKit
import SwiftUI

/// The launcher screen: the art of the focused game fills it, and the interface is text on top.
struct LibraryView: View {
    @Bindable var model: LibraryModel

    @State private var controller = ControllerInput()
    @State private var controllerConnected = false
    @FocusState private var focused: Bool
    @State private var hoveredGame: Game?
    @State private var scroll = ScrollInput()

    var body: some View {
        ZStack {
            Color.black
            switch model.phase {
            case .loading:
                EmptyView()
            case .engineMissing:
                MessageView(
                    title: "The Bonfire engine was not found",
                    detail: "Run runtime/scripts/build-all.sh in the project folder and open Bonfire again."
                )
            case .steamMissing:
                MessageView(
                    title: "Steam is not installed yet",
                    detail: model.notice
                        ?? "Bonfire downloads the official installer and sets everything up. It takes about a minute.",
                    actionTitle: "Install Steam",
                    action: model.installSteam
                )
            case .installingSteam(let step):
                MessageView(
                    title: step,
                    detail: "You don't need to do anything. The Steam window opens by itself when it's done.",
                    showsProgress: true
                )
            case .needsLogin:
                MessageView(
                    title: "Sign in to Steam",
                    detail: "The Steam window opens in a moment. Once you sign in, your library appears here by itself.",
                    actionTitle: "Open Steam",
                    action: model.openSteam
                )
            case .ready:
                library
            }

            if model.search != nil {
                Color.black.opacity(0.55)
                    .onTapGesture(perform: model.closeSearch)
                    .transition(.opacity)
                SearchOverlay(model: model)
                    .frame(maxHeight: .infinity, alignment: .top)
                    .padding(.top, 110)
                    .transition(.opacity)
            }

            if model.panel != .none {
                Color.black.opacity(0.4)
                    .onTapGesture(perform: model.closePanel)
                    .transition(.opacity)
                SettingsPanel(model: model)
                    .frame(maxWidth: .infinity, alignment: .trailing)
                    .transition(.move(edge: .trailing))
            }
        }
        .animation(.easeOut(duration: 0.25), value: model.panel)
        .animation(.easeOut(duration: 0.15), value: model.search == nil)
        .ignoresSafeArea()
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
            model.deleteSearchCharacter()
            return model.search == nil ? .ignored : .handled
        }
        .onKeyPress(characters: .alphanumerics.union(.whitespaces).union(.punctuationCharacters)) { press in
            // With ⌘ or ⌃ it is a system shortcut, not text.
            guard press.modifiers.isDisjoint(with: [.command, .control]) else { return .ignored }
            model.type(press.characters)
            return .handled
        }
        .onContinuousHover { phase in
            if case .active = phase {
                model.pointerMoved()
            }
        }
        .onAppear {
            scroll.onStep = { model.step($0) }
            scroll.start()
            focused = true
            model.start()
            controller.onInput = { model.handle($0) }
            controller.onConnectionChange = { controllerConnected = $0 }
            controller.start()
        }
    }

    private func send(_ input: Input) -> KeyPress.Result {
        model.handle(input)
        return .handled
    }

    @ViewBuilder
    private var library: some View {
        ZStack(alignment: .topLeading) {
            // Only the art crossfades; text that crossfades turns into an unreadable blur.
            ZStack {
                if let game = model.selected {
                    Backdrop(game: game)
                        .id(game.id)
                        .transition(.opacity)
                }
            }
            .animation(.easeInOut(duration: 0.45), value: model.selected?.id)

            VStack(alignment: .leading, spacing: 0) {
                FilterBar(model: model)
                    .padding(.top, 52)
                Shelf(model: model, hoveredGame: $hoveredGame, scroll: scroll)
                    .padding(.top, 22)
                Text(hoveredGame?.name ?? "")
                    .font(.system(size: 16))
                    .foregroundStyle(.white.opacity(0.82))
                    .frame(height: 20, alignment: .leading)
                    .padding(.top, 14)
                Spacer(minLength: 24)
                if let game = model.selected {
                    Identity(game: game)
                    Actions(model: model, game: game)
                        .padding(.top, 28)
                    SessionStrip(summary: model.summaries[game.id])
                        .padding(.top, 40)
                } else {
                    EmptyShelf(filter: model.filter)
                    Spacer()
                }
            }
            .padding(.leading, Metrics.margin)
            .padding(.bottom, 52)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)

            StatusCorner(model: model)
                .frame(maxWidth: .infinity, alignment: .topTrailing)
                .padding(.top, 48)
                .padding(.trailing, Metrics.margin)

            Hints(model: model, controllerConnected: controllerConnected)
                // With a hand on the mouse, key hints are noise.
                .opacity(model.usesPointer ? 0 : 1)
                .animation(.easeOut(duration: 0.2), value: model.usesPointer)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomTrailing)
                .padding(.bottom, 52)
                .padding(.trailing, Metrics.margin)
        }
    }
}

enum Metrics {
    static let margin: CGFloat = 72
    static let tile: CGFloat = 76
    static let focusedTile: CGFloat = 132
    static let tileGap: CGFloat = 14
}

/// Full-screen game art, darkened only where the text needs it.
private struct Backdrop: View {
    let game: Game

    var body: some View {
        ZStack {
            if game.hero != nil {
                ArtView(url: game.hero, alignment: .top)
            } else {
                // A game without wide art: its blurred cover gives the color of the game without pretending to be a scene.
                ArtView(url: game.cover, maxPixel: 64)
                    .blur(radius: 60)
                    .saturation(0.9)
            }
            LinearGradient(
                stops: [.init(color: .black.opacity(0.7), location: 0), .init(color: .clear, location: 0.65)],
                startPoint: .leading,
                endPoint: .trailing
            )
            LinearGradient(
                stops: [
                    .init(color: .black.opacity(0.55), location: 0),
                    .init(color: .clear, location: 0.3),
                    .init(color: .clear, location: 0.5),
                    .init(color: .black.opacity(0.85), location: 1),
                ],
                startPoint: .top,
                endPoint: .bottom
            )
        }
    }
}

/// The slices of the library: all, installed, favorites, and hidden.
private struct FilterBar: View {
    @Bindable var model: LibraryModel

    var body: some View {
        HStack(spacing: 30) {
            ForEach(model.availableFilters, id: \.self) { filter in
                let isCurrent = filter == model.filter
                Button {
                    model.setFilter(filter)
                } label: {
                    Hoverable { isHovered in
                    Text(filter.title)
                        .font(.system(size: 19, weight: isCurrent ? .semibold : .regular))
                        .foregroundStyle(.white.opacity(isCurrent || isHovered ? 1 : 0.62))
                        .padding(.bottom, 7)
                        .overlay(alignment: .bottom) {
                            if isCurrent {
                                Capsule()
                                    .fill(.white.opacity(model.focus == .filters ? 1 : 0.45))
                                    .frame(height: model.focus == .filters ? 3 : 2)
                            }
                        }
                        .contentShape(.rect)
                    }
                }
                .buttonStyle(.plain)
            }
        }
        .animation(.easeOut(duration: 0.15), value: model.focus)
    }
}

/// The shelf of games. The focused game always stays in the same place; the shelf is what moves.
private struct Shelf: View {
    @Bindable var model: LibraryModel
    @Binding var hoveredGame: Game?
    let scroll: ScrollInput

    @State private var isHovered = false

    var body: some View {
        strip
            // The arrows sit outside the mask of the shelf and only appear when the mouse is near.
            .overlay(alignment: .leading) {
                if isHovered, model.selectionIndex > 0 {
                    arrow("chevron.left", "Previous game") { model.step(-1) }
                        .offset(x: -46)
                        .transition(.opacity)
                }
            }
            .overlay {
                // The mask only hides the end of the shelf; without this, invisible covers would still be clickable.
                GeometryReader { proxy in
                    Color.black.opacity(0.001)
                        .frame(width: proxy.size.width * 0.16)
                        .frame(maxWidth: .infinity, alignment: .trailing)
                }
            }
            .overlay {
                if isHovered, model.selectionIndex < model.visibleGames.count - 1 {
                    // Sits where the shelf starts to fade, at the height of the small covers.
                    GeometryReader { proxy in
                        arrow("chevron.right", "Next game") { model.step(1) }
                            .position(x: proxy.size.width * 0.74, y: Metrics.tile / 2)
                    }
                    .transition(.opacity)
                }
            }
            .padding(.leading, -52)
            .contentShape(.rect)
            .onHover { hovering in
                isHovered = hovering
                scroll.isOverShelf = hovering
                if !hovering {
                    hoveredGame = nil
                }
            }
            .padding(.leading, 52)
            .animation(.easeOut(duration: 0.15), value: isHovered)
    }

    private func arrow(_ symbol: String, _ label: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: 15, weight: .bold))
                .foregroundStyle(.white)
                .frame(width: 38, height: 38)
                .background(.black.opacity(0.6), in: .circle)
                .overlay {
                    Circle().strokeBorder(.white.opacity(0.25), lineWidth: 1)
                }
        }
        .buttonStyle(PressableStyle())
        .help(label)
        .accessibilityLabel(label)
    }

    private var strip: some View {
        // The shelf is much wider than the window; as an overlay it does not push the rest of the layout.
        Color.clear
            .frame(height: Metrics.focusedTile)
            .overlay(alignment: .topLeading) {
                tiles.fixedSize()
            }
            // The shelf fades out before the clock in the corner instead of passing under it.
            .mask {
                LinearGradient(
                    stops: [.init(color: .black, location: 0.72), .init(color: .clear, location: 0.86)],
                    startPoint: .leading,
                    endPoint: .trailing
                )
                .padding(.leading, -Metrics.margin)
            }
    }

    private var tiles: some View {
        let selection = model.selectionIndex
        return HStack(alignment: .top, spacing: Metrics.tileGap) {
            ForEach(Array(model.visibleGames.enumerated()), id: \.element.id) { index, game in
                let isFocused = index == selection
                let side = isFocused ? Metrics.focusedTile : Metrics.tile
                Button {
                    model.select(game)
                } label: {
                    Hoverable { isHovered in
                        Tile(game: game, isFavorite: model.isFavorite(game))
                            .frame(width: side, height: side)
                            .clipShape(.rect(cornerRadius: isFocused ? 20 : 14))
                            .overlay {
                                if isFocused {
                                    RoundedRectangle(cornerRadius: 20)
                                        .strokeBorder(.white.opacity(model.focus == .shelf ? 1 : 0.45), lineWidth: 3)
                                } else if isHovered {
                                    RoundedRectangle(cornerRadius: 14)
                                        .strokeBorder(.white.opacity(0.7), lineWidth: 2)
                                }
                            }
                            .opacity(isFocused || isHovered ? 1 : (game.isInstalled ? 0.9 : 0.5))
                            .scaleEffect(isHovered && !isFocused ? 1.06 : 1)
                            .animation(.easeOut(duration: 0.12), value: isHovered)
                            // Games already passed leave the scene instead of piling up on the left.
                            .opacity(index < selection ? 0 : 1)
                            .contentShape(.rect)
                    } onChange: { hovering in
                        if hovering {
                            hoveredGame = isFocused ? nil : game
                        } else if hoveredGame == game {
                            hoveredGame = nil
                        }
                    }
                }
                .buttonStyle(.plain)
                .allowsHitTesting(index >= selection)
                .simultaneousGesture(TapGesture(count: 2).onEnded { model.play(game) })
                .contextMenu { TileMenu(model: model, game: game) }
                .accessibilityLabel(game.name)
            }
        }
        .offset(x: -CGFloat(selection) * (Metrics.tile + Metrics.tileGap))
        .animation(.spring(duration: 0.4, bounce: 0.12), value: selection)
        .animation(.easeOut(duration: 0.15), value: model.focus)
    }
}

private struct Tile: View {
    let game: Game
    let isFavorite: Bool

    var body: some View {
        ZStack {
            Color.white.opacity(0.08)
            if game.cover != nil {
                ArtView(url: game.cover, maxPixel: 320, alignment: .top)
            } else {
                // Without a cover, the initials say which game it is.
                Text(initials)
                    .font(.system(size: 24, weight: .semibold))
                    .foregroundStyle(.white.opacity(0.8))
            }
        }
        .overlay(alignment: .topTrailing) {
            if isFavorite {
                Image(systemName: "star.fill")
                    .font(.system(size: 11))
                    .foregroundStyle(.white)
                    .padding(5)
                    .background(.black.opacity(0.55), in: .circle)
                    .padding(5)
            }
        }
        .overlay(alignment: .bottom) {
            if let progress = game.downloadProgress {
                GeometryReader { proxy in
                    Rectangle()
                        .fill(.white)
                        .frame(width: proxy.size.width * progress)
                }
                .frame(height: 4)
                .background(.black.opacity(0.6))
            }
        }
    }

    private var initials: String {
        game.name.split(separator: " ").prefix(2).compactMap(\.first).map(String.init).joined().uppercased()
    }
}

/// Which game this is: its logo when there is one, its name as text otherwise.
private struct Identity: View {
    let game: Game

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            if game.logo != nil {
                ArtView(url: game.logo, maxPixel: 1024, alignment: .bottomLeading, contentMode: .fit)
                    .frame(width: 460, height: 170)
                    .shadow(color: .black.opacity(0.35), radius: 18, y: 4)
                    .accessibilityLabel(game.name)
            } else {
                Text(game.name)
                    .font(.system(size: 60, weight: .bold))
                    .lineLimit(2)
                    .minimumScaleFactor(0.6)
                    .frame(maxWidth: 760, alignment: .leading)
            }
            Text(facts)
                .font(.system(size: 18))
                .foregroundStyle(.white.opacity(0.82))
            if let antiCheat = game.antiCheat {
                Label(
                    "Uses \(antiCheat), which does not run on Wine. It probably won't open.",
                    systemImage: "exclamationmark.triangle.fill"
                )
                .font(.system(size: 16))
                .foregroundStyle(.white.opacity(0.82))
            }
        }
        .foregroundStyle(.white)
    }

    private var facts: String {
        var parts: [String] = []
        if !game.isInstalled {
            parts.append(game.downloadProgress == nil ? "Not installed" : "Downloading")
        }
        if game.playtimeMinutes >= 60 {
            parts.append("\(game.playtimeMinutes / 60) h played")
        } else if game.playtimeMinutes > 0 {
            parts.append("\(game.playtimeMinutes) min played")
        } else {
            parts.append("Not played yet")
        }
        if let last = game.lastPlayed {
            parts.append("last played " + last.formatted(.dateTime.day().month(.wide).year().locale(Locale(identifier: "en_US"))))
        }
        return parts.joined(separator: "  ·  ")
    }
}

private struct Actions: View {
    @Bindable var model: LibraryModel
    let game: Game

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack(spacing: 14) {
                Button(action: model.primaryAction) {
                    Text(primaryTitle)
                        .font(.system(size: 18, weight: .semibold))
                        .foregroundStyle(.black)
                        .padding(.horizontal, 44)
                        .frame(height: 54)
                        .background(.white.opacity(game.downloadProgress == nil ? 1 : 0.5), in: .rect(cornerRadius: 14))
                        .focusRing(model.focus == .actions(0) && !model.usesPointer, cornerRadius: 14)
                }
                .buttonStyle(PressableStyle())
                .disabled(game.downloadProgress != nil)

                IconButton(
                    symbol: "slider.horizontal.3", label: "Game settings",
                    isFocused: model.focus == .actions(1) && !model.usesPointer
                ) {
                    model.open(.game)
                }
                IconButton(
                    symbol: model.isFavorite(game) ? "star.fill" : "star",
                    label: model.isFavorite(game) ? "Remove from favorites" : "Add to favorites",
                    isFocused: model.focus == .actions(2) && !model.usesPointer,
                    action: model.toggleFavorite
                )
            }
            .animation(.easeOut(duration: 0.15), value: model.focus)

            status
                .font(.system(size: 16))
                .foregroundStyle(.white.opacity(0.82))
                .frame(height: 22, alignment: .leading)
        }
    }

    private var primaryTitle: String {
        if case .starting(let id, _) = model.session, id == game.id { return "Cancel" }
        if model.isActive(game) { return "Quit game" }
        if game.downloadProgress != nil { return "Downloading" }
        return game.isInstalled ? "Play" : "Install"
    }

    @ViewBuilder
    private var status: some View {
        if case .starting(let id, _) = model.session, id == game.id {
            Text("Opening through Steam…")
        } else if case .playing(let id, let since) = model.session, id == game.id {
            TimelineView(.periodic(from: since, by: 30)) { context in
                let minutes = Int(context.date.timeIntervalSince(since) / 60)
                Text(minutes < 1 ? "Playing for less than a minute" : "Playing for \(minutes) min")
            }
        } else if let progress = game.downloadProgress {
            HStack(spacing: 14) {
                ProgressView(value: progress)
                    .tint(.white)
                    .frame(width: 220)
                Text("\(Int(progress * 100))% downloaded by Steam")
            }
        } else if let failure = model.failures[game.id] {
            Label(failure, systemImage: "exclamationmark.triangle.fill")
        } else {
            Text(model.notice ?? "")
        }
    }
}

private struct IconButton: View {
    let symbol: String
    let label: String
    let isFocused: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: 19, weight: .medium))
                .foregroundStyle(isFocused ? .black : .white)
                .frame(width: 54, height: 54)
                .background(.white.opacity(isFocused ? 1 : 0.16), in: .rect(cornerRadius: 14))
        }
        .buttonStyle(PressableStyle())
        .help(label)
        .accessibilityLabel(label)
    }
}

struct PressableStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        Hoverable { isHovered in
            configuration.label
                .brightness(isHovered && !configuration.isPressed ? 0.12 : 0)
                .scaleEffect(configuration.isPressed ? 0.97 : (isHovered ? 1.04 : 1))
                .opacity(configuration.isPressed ? 0.85 : 1)
                .animation(.easeOut(duration: 0.12), value: configuration.isPressed)
                .animation(.easeOut(duration: 0.12), value: isHovered)
        }
    }
}

/// Tells the content whether the mouse is over it, so that no screen has to keep that state.
struct Hoverable<Content: View>: View {
    @ViewBuilder let content: (Bool) -> Content
    var onChange: (Bool) -> Void = { _ in }

    @State private var isHovered = false

    var body: some View {
        content(isHovered)
            .onHover { hovering in
                isHovered = hovering
                onChange(hovering)
            }
    }
}

/// What a right click on a cover offers: the same actions as the screen, without focusing the game first.
private struct TileMenu: View {
    let model: LibraryModel
    let game: Game

    var body: some View {
        if model.isActive(game) {
            Button("Quit game") { model.play(game) }
        } else if game.isInstalled {
            Button("Play") { model.play(game) }
        } else if game.downloadProgress == nil {
            Button("Install") { model.play(game) }
        }
        Divider()
        Button(model.isFavorite(game) ? "Remove from favorites" : "Add to favorites") { model.toggleFavorite(game) }
        Button(model.isHidden(game) ? "Show in library again" : "Hide from library") {
            model.toggleHidden(game)
        }
        Divider()
        Button("Game settings…") { model.openSettings(for: game) }
        if game.isInstalled {
            Button("Uninstall…", role: .destructive) { model.uninstall(game) }
        }
        if let folder = game.installFolder {
            Button("Show game files") {
                let url = SteamLibrary().root.appending(path: "steamapps/common/\(folder)")
                NSWorkspace.shared.activateFileViewerSelecting([url])
            }
        }
    }
}

/// Scrolling over the shelf with a mouse or trackpad moves from game to game.
@MainActor
final class ScrollInput {
    var onStep: (Int) -> Void = { _ in }
    var isOverShelf = false

    private var monitor: Any?
    private var accumulated: CGFloat = 0
    /// Scroll points worth one game; on a trackpad, each short movement of the finger is one step.
    private static let pointsPerStep: CGFloat = 36

    func start() {
        guard monitor == nil else { return }
        monitor = NSEvent.addLocalMonitorForEvents(matching: .scrollWheel) { [weak self] event in
            // The event cannot cross to the main actor; only its numbers do.
            let horizontal = event.scrollingDeltaX
            let vertical = event.scrollingDeltaY
            let isPrecise = event.hasPreciseScrollingDeltas
            let began = event.phase == .began
            let hasMomentum = !event.momentumPhase.isEmpty
            let consumed = MainActor.assumeIsolated {
                self?.handle(
                    horizontal: horizontal, vertical: vertical, isPrecise: isPrecise, began: began, hasMomentum: hasMomentum
                ) ?? false
            }
            return consumed ? nil : event
        }
    }

    /// Returns whether the shelf used the scroll.
    private func handle(horizontal: CGFloat, vertical: CGFloat, isPrecise: Bool, began: Bool, hasMomentum: Bool) -> Bool {
        guard isOverShelf else { return false }
        if began {
            accumulated = 0
        }
        // An ordinary mouse wheel only has a vertical axis; on a trackpad the natural gesture for the shelf is horizontal.
        let dominant = abs(horizontal) > abs(vertical) ? horizontal : vertical
        // Momentum after the finger lifts would send the shelf flying.
        guard !hasMomentum else { return true }
        accumulated -= isPrecise ? dominant : dominant * Self.pointsPerStep
        while abs(accumulated) >= Self.pointsPerStep {
            onStep(accumulated > 0 ? 1 : -1)
            accumulated -= accumulated > 0 ? Self.pointsPerStep : -Self.pointsPerStep
        }
        return true
    }
}

extension View {
    /// Focus ring for a button already filled with white, where inverting the color would show nothing.
    func focusRing(_ isFocused: Bool, cornerRadius: CGFloat) -> some View {
        padding(5)
            .overlay {
                if isFocused {
                    RoundedRectangle(cornerRadius: cornerRadius + 5)
                        .strokeBorder(.white, lineWidth: 2.5)
                }
            }
            .padding(-5)
    }
}

/// What was measured in the last session of the game. Without a measurement, nothing appears.
private struct SessionStrip: View {
    let summary: SessionSummary?

    var body: some View {
        HStack(alignment: .top, spacing: 56) {
            if let summary {
                fact("Last measured session", "\(duration(summary.duration)) at \(Int(summary.framesPerSecond.rounded())) fps")
                if let delay = summary.presentToDisplay {
                    fact("From finished frame to screen", "\(Int(delay.rounded())) ms")
                }
                fact(
                    "Hitches",
                    summary.hitches == 0
                        ? "None" : "\(summary.hitches), with the worst 1% at \(Int(summary.frametimeP99.rounded())) ms"
                )
            }
        }
        .frame(height: 52, alignment: .top)
    }

    private func fact(_ label: String, _ value: String) -> some View {
        VStack(alignment: .leading, spacing: 5) {
            Text(label)
                .font(.system(size: 14))
                .foregroundStyle(.white.opacity(0.62))
            Text(value)
                .font(.system(size: 19, weight: .medium))
                .foregroundStyle(.white)
        }
    }

    private func duration(_ seconds: Double) -> String {
        seconds < 90 ? "\(Int(seconds)) s" : "\(Int(seconds / 60)) min"
    }
}

private struct EmptyShelf: View {
    let filter: Filter

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title)
                .font(.system(size: 34, weight: .semibold))
            Text(detail)
                .font(.system(size: 18))
                .foregroundStyle(.white.opacity(0.7))
        }
        .foregroundStyle(.white)
    }

    private var title: String {
        switch filter {
        case .installed: "No games installed"
        case .favorites: "No favorites yet"
        default: "Nothing here"
        }
    }

    private var detail: String {
        switch filter {
        case .installed: "Choose a game in All and install it from there."
        case .favorites: "Star a game and it will appear here."
        default: "Go back to All to see your library."
        }
    }
}

private struct StatusCorner: View {
    @Bindable var model: LibraryModel

    var body: some View {
        HStack(spacing: 20) {
            if !model.steamRunning {
                Text("Steam closed")
                    .foregroundStyle(.white.opacity(0.7))
            }
            TimelineView(.everyMinute) { context in
                Text(context.date, format: .dateTime.hour().minute())
            }
            HStack(spacing: 10) {
                cornerButton("magnifyingglass", "Search games", action: model.openSearch)
                if model.isRefreshing {
                    ProgressView()
                        .controlSize(.small)
                        .tint(.white)
                        .frame(width: 40, height: 40)
                        .background(.white.opacity(0.16), in: .circle)
                        .help("Refreshing the library")
                } else {
                    cornerButton("arrow.clockwise", "Refresh library", action: model.refreshLibrary)
                }
            }
            Button {
                model.open(.app)
            } label: {
                Image(systemName: "gearshape.fill")
                    .font(.system(size: 18))
                    .frame(width: 40, height: 40)
                    .background(.white.opacity(0.16), in: .circle)
            }
            .buttonStyle(PressableStyle())
            .help("Bonfire settings")
            .accessibilityLabel("Bonfire settings")
        }
        .font(.system(size: 20, weight: .medium))
        .foregroundStyle(.white)
        .monospacedDigit()
    }

    private func cornerButton(_ symbol: String, _ label: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: 17, weight: .medium))
                .frame(width: 40, height: 40)
                .background(.white.opacity(0.16), in: .circle)
        }
        .buttonStyle(PressableStyle())
        .help(label)
        .accessibilityLabel(label)
    }
}

/// Game search: a field and the list of matches, on top of the library.
private struct SearchOverlay: View {
    @Bindable var model: LibraryModel

    var body: some View {
        let query = model.search ?? ""
        let results = model.searchResults
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 12) {
                Image(systemName: "magnifyingglass")
                    .font(.system(size: 20, weight: .medium))
                    .foregroundStyle(.white.opacity(0.62))
                Text(query.isEmpty ? "Search games" : query)
                    .font(.system(size: 22))
                    .foregroundStyle(.white.opacity(query.isEmpty ? 0.45 : 1))
                    .lineLimit(1)
                Spacer()
            }
            .padding(.horizontal, 22)
            .frame(height: 64)

            if !query.isEmpty {
                Divider().overlay(.white.opacity(0.12))
                if results.isEmpty {
                    Text("No games with that name.")
                        .font(.system(size: 16))
                        .foregroundStyle(.white.opacity(0.62))
                        .padding(22)
                } else {
                    VStack(spacing: 2) {
                        ForEach(Array(results.enumerated()), id: \.element.id) { index, game in
                            Button {
                                model.choose(game)
                            } label: {
                                row(game, isFocused: index == model.searchIndex)
                            }
                            .buttonStyle(.plain)
                            .onHover { hovering in
                                if hovering {
                                    model.focusSearchResult(index)
                                }
                            }
                        }
                    }
                    .padding(8)
                }
            }
        }
        .frame(width: 620)
        .background(.black.opacity(0.5))
        .background(.ultraThinMaterial)
        .clipShape(.rect(cornerRadius: 18))
        .overlay {
            RoundedRectangle(cornerRadius: 18).strokeBorder(.white.opacity(0.14), lineWidth: 1)
        }
        .environment(\.colorScheme, .dark)
    }

    private func row(_ game: Game, isFocused: Bool) -> some View {
        HStack(spacing: 14) {
            ArtView(url: game.cover, maxPixel: 160, alignment: .top)
                .background(.white.opacity(0.08))
                .frame(width: 44, height: 44)
                .clipShape(.rect(cornerRadius: 9))
            Text(game.name)
                .font(.system(size: 17, weight: .medium))
                .foregroundStyle(.white)
                .lineLimit(1)
            Spacer(minLength: 12)
            Text(game.isInstalled ? "Installed" : (game.downloadProgress == nil ? "Not installed" : "Downloading"))
                .font(.system(size: 14))
                .foregroundStyle(.white.opacity(0.62))
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .background(.white.opacity(isFocused ? 0.14 : 0), in: .rect(cornerRadius: 12))
        .contentShape(.rect)
    }
}

/// Discreet reminder of how to navigate, with the names used by the current device.
private struct Hints: View {
    @Bindable var model: LibraryModel
    let controllerConnected: Bool

    var body: some View {
        HStack(spacing: 22) {
            hint(controllerConnected ? "dpad.fill" : "arrow.up.and.down.and.arrow.left.and.right", "Navigate")
            hint(controllerConnected ? "a.circle" : "return", confirmLabel)
            if controllerConnected {
                hint("x.circle", "Game settings")
                hint("y.circle", "Favorite")
            } else {
                hint("keyboard", "Type to find a game")
            }
        }
        .font(.system(size: 15))
        .foregroundStyle(.white.opacity(0.7))
    }

    private var confirmLabel: String {
        guard let game = model.selected, model.focus != .filters else { return "Choose" }
        switch model.focus {
        case .actions(1): return "Game settings"
        case .actions(2): return model.isFavorite(game) ? "Remove from favorites" : "Add to favorites"
        default:
            if model.isActive(game) { return "Quit" }
            return game.isInstalled ? "Play" : "Install"
        }
    }

    private func hint(_ symbol: String, _ label: String) -> some View {
        HStack(spacing: 7) {
            Image(systemName: symbol)
            Text(label)
        }
    }
}

private struct MessageView: View {
    let title: String
    let detail: String
    var actionTitle: String?
    var action: () -> Void = {}
    var showsProgress = false

    var body: some View {
        VStack(spacing: 14) {
            Text(title)
                .font(.system(size: 30, weight: .semibold))
            Text(detail)
                .font(.system(size: 17))
                .foregroundStyle(.white.opacity(0.7))
            if showsProgress {
                ProgressView()
                    .progressViewStyle(.linear)
                    .tint(.white)
                    .frame(width: 280)
                    .padding(.top, 14)
            }
            if let actionTitle {
                Button(action: action) {
                    Text(actionTitle)
                        .font(.system(size: 17, weight: .semibold))
                        .foregroundStyle(.black)
                        .padding(.horizontal, 36)
                        .frame(height: 50)
                        .background(.white, in: .rect(cornerRadius: 14))
                }
                .buttonStyle(PressableStyle())
                .padding(.top, 14)
            }
        }
        .foregroundStyle(.white)
        .multilineTextAlignment(.center)
        .frame(maxWidth: 580)
    }
}
