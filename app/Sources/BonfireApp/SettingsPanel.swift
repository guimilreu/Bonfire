import BonfireKit
import SwiftUI

/// Side panel with the settings of the focused game or of Bonfire itself.
struct SettingsPanel: View {
    @Bindable var model: LibraryModel

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(alignment: .firstTextBaseline) {
                Text(model.panel == .game ? "Game settings" : "Settings")
                    .font(.system(size: 30, weight: .semibold))
                Spacer()
                Button(action: model.closePanel) {
                    Image(systemName: "xmark")
                        .font(.system(size: 13, weight: .bold))
                        .frame(width: 32, height: 32)
                        .background(.white.opacity(0.14), in: .circle)
                }
                .buttonStyle(PressableStyle())
                .help("Close")
                .accessibilityLabel("Close settings")
            }
            Text(model.panel == .game ? (model.selected?.name ?? "") : "Bonfire")
                .font(.system(size: 17))
                .foregroundStyle(.white.opacity(0.62))
                .padding(.top, 4)

            VStack(spacing: 6) {
                ForEach(Array(model.panelRows.enumerated()), id: \.element.id) { index, row in
                    RowView(row: row, isFocused: index == model.panelRow) {
                        model.focusPanelRow(index)
                    }
                }
            }
            .padding(.top, 30)
            // The rows reach the edge of the panel; their text is what lines up with the title.
            .padding(.horizontal, -16)

            Spacer(minLength: 20)

            Text(footnote)
                .font(.system(size: 14))
                .foregroundStyle(.white.opacity(0.62))
                .fixedSize(horizontal: false, vertical: true)
        }
        .foregroundStyle(.white)
        .padding(.horizontal, 44)
        .padding(.vertical, 56)
        .frame(width: 520)
        .frame(maxHeight: .infinity, alignment: .topLeading)
        .background(.black.opacity(0.55))
        .background(.ultraThinMaterial)
        .environment(\.colorScheme, .dark)
        .animation(.easeOut(duration: 0.12), value: model.panelRow)
    }

    private var footnote: String {
        guard model.panel == .game, let game = model.selected else {
            return "Esc closes the settings."
        }
        if game.executables.isEmpty {
            return "Steam does not say which executable this game uses, so latency and frame rate limit cannot be applied to it alone."
        }
        return "Latency and frame rate limit take effect the next time the game opens."
    }
}

private struct RowView: View {
    let row: SettingRow
    let isFocused: Bool
    let onFocus: () -> Void

    var body: some View {
        HStack(alignment: .center, spacing: 16) {
            VStack(alignment: .leading, spacing: 4) {
                Text(row.title)
                    .font(.system(size: 18, weight: .medium))
                    .lineLimit(1)
                    .fixedSize()
                if let detail = row.detail {
                    Text(detail)
                        .font(.system(size: 14))
                        .foregroundStyle(.white.opacity(0.62))
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            Spacer(minLength: 12)
            if case .choice(let previous, let next) = row.kind {
                HStack(spacing: 10) {
                    stepper("chevron.left", "Previous") {
                        onFocus()
                        previous()
                    }
                    Text(row.value ?? "")
                        .font(.system(size: 17, weight: .medium))
                        .frame(minWidth: 96)
                    stepper("chevron.right", "Next") {
                        onFocus()
                        next()
                    }
                }
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 14)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.white.opacity(isFocused ? 0.14 : 0), in: .rect(cornerRadius: 14))
        .contentShape(.rect)
        .onTapGesture {
            onFocus()
            if case .action(let action) = row.kind {
                action()
            }
        }
        .onHover { hovering in
            if hovering {
                onFocus()
            }
        }
    }

    private func stepper(_ symbol: String, _ label: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: 14, weight: .semibold))
                .frame(width: 30, height: 30)
                .background(.white.opacity(0.14), in: .circle)
        }
        .buttonStyle(PressableStyle())
        .accessibilityLabel(label)
    }
}
