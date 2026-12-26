import SwiftUI

/// What there is to decide before a file becomes a game, in the middle of the dark panel.
struct AddPanel: View {
    let model: LibraryModel

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(text.title)
                .font(.wide(30, .heavy))
                .lineLimit(2)
                .minimumScaleFactor(0.6)
            Text(text.detail)
                .font(.system(size: 15, weight: .medium))
                .lineSpacing(3)
                .foregroundStyle(.white.opacity(0.7))
                .fixedSize(horizontal: false, vertical: true)
                .padding(.bottom, 14)
            if case .choosing = model.adding {
                ForEach(Array(model.panelRows.enumerated()), id: \.element.id) { index, row in
                    if case .action(let action) = row.kind {
                        Program(row: row, isFocused: isFocused(index), action: action)
                            .onHover { if $0 { model.pointerEntered(row: index) } }
                    }
                }
            } else {
                HStack(spacing: 10) {
                    ForEach(Array(model.panelRows.enumerated()), id: \.element.id) { index, row in
                        if case .action(let action) = row.kind {
                            Button(row.title, action: action)
                                .buttonStyle(Pill(tone: row.id == "run" ? .hot : .ghost, isLarge: true, isFocused: isFocused(index)))
                                .onHover { if $0 { model.pointerEntered(row: index) } }
                        }
                    }
                }
            }
        }
        .frame(width: 580, alignment: .leading)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .overlay(alignment: .topTrailing) {
            Button(action: model.closePanel) { Image(systemName: "xmark") }
                .buttonStyle(Pill(tone: .ghost, isRound: true))
                .padding(26)
                .help("Close")
                .accessibilityLabel("Close")
        }
    }

    private func isFocused(_ index: Int) -> Bool {
        index == model.panelRow && !model.usesPointer
    }

    private var text: (title: String, detail: String) {
        switch model.adding {
        case .choosing: ("Which one is the game?", "There is more than one program here. The most likely one comes first.")
        case .installer(let url):
            ("This is an installer", "\(url.lastPathComponent) looks like a setup program. Run it, and Bonfire adds the game that it installs.")
        case .installing(let name):
            (
                model.isPreparing ? "Preparing Windows" : "Installing",
                model.isPreparing
                    ? "This only happens the first time. \(name) opens right after."
                    : "Follow the steps in the window of \(name). When it closes, the game appears in your library."
            )
        case nil: ("", "")
        }
    }
}

/// One of the programs that could be the game, and the folder it is in.
private struct Program: View {
    let row: SettingRow
    let isFocused: Bool
    let action: () -> Void

    @State private var isHovered = false

    var body: some View {
        Button(action: action) {
            HStack(spacing: 14) {
                Text(row.title).font(.system(size: 14, weight: .semibold)).layoutPriority(1)
                Text(row.detail ?? "")
                    .font(.system(size: 13, weight: .medium))
                    .foregroundStyle(.white.opacity(0.6))
                    .frame(maxWidth: .infinity, alignment: .trailing)
            }
            .lineLimit(1)
            .truncationMode(.middle)
            .padding(.horizontal, 18)
            .frame(height: 40)
            .background(.white.opacity(isHovered ? 0.2 : 0.11), in: .capsule(style: .circular))
            .contentShape(.capsule)
            .focusRing(isFocused, color: Palette.hot)
        }
        .buttonStyle(.plain)
        .onHover { isHovered = $0 }
    }
}

/// A setting that is typed. It is a label until someone opens it, so the arrows and the controller move past it.
struct TextRow: View {
    @Bindable var model: LibraryModel
    let row: SettingRow
    let value: String
    let placeholder: String
    let isFocused: Bool

    @FocusState private var isTyping: Bool

    private var isOpen: Bool { model.editedRow == row.id }

    var body: some View {
        HStack(spacing: 14) {
            Text(row.title)
                .font(.system(size: 15, weight: .medium))
                .foregroundStyle(.white.opacity(0.75))
                .frame(width: 170, alignment: .leading)
            Group {
                if isOpen {
                    TextField(row.title, text: $model.draft, prompt: Text(placeholder).foregroundStyle(.white.opacity(0.45)))
                        .textFieldStyle(.plain)
                        .focused($isTyping)
                        // The panel is dark in both looks, and the selection has to be seen on it.
                        .environment(\.colorScheme, .dark)
                        // Not in onAppear: the window may still be taking the focus back from the last edit, and would win.
                        .task { isTyping = true }
                        .onSubmit(model.saveText)
                        // Before the field gives up the focus, which saves.
                        .onKeyPress(.escape) {
                            model.cancelText()
                            return .handled
                        }
                        .onChange(of: isTyping) { _, isTyping in
                            if !isTyping, isOpen { model.saveText() }
                        }
                } else {
                    Button { model.editText(row) } label: {
                        Text(value.isEmpty ? placeholder : value)
                            .foregroundStyle(.white.opacity(value.isEmpty ? 0.45 : 1))
                            .lineLimit(1)
                            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
                            .contentShape(.rect)
                    }
                    .buttonStyle(.plain)
                }
            }
            .font(.system(size: 14, weight: .semibold))
            .padding(.horizontal, 18)
            .frame(height: 40)
            .background(.white.opacity(isOpen ? 0.2 : 0.1), in: .capsule(style: .circular))
            .focusRing(isFocused || isOpen, color: Palette.hot)
        }
        .frame(height: 48)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(row.title)
    }
}
