import BonfireKit
import SwiftUI

/// The settings of the focused game or of Bonfire itself, in the middle of the dark panel.
struct SettingsPanel: View {
    let model: LibraryModel

    var body: some View {
        ViewThatFits(in: .vertical) {
            content.padding(.vertical, 20)
            // In a small window; the row in focus stays in sight.
            ScrollViewReader { scroll in
                ScrollView {
                    content.padding(.vertical, 40).frame(maxWidth: .infinity)
                }
                .scrollIndicators(.never)
                .onChange(of: model.panelRow, initial: true) { _, row in
                    guard !model.usesPointer, model.panelRows.indices.contains(row) else { return }
                    withAnimation(.liquid) { scroll.scrollTo(model.panelRows[row].id, anchor: .center) }
                }
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .overlay(alignment: .topTrailing) {
            Button(action: model.closePanel) { Image(systemName: "xmark") }
                .buttonStyle(Pill(tone: .ghost, isRound: true))
                .padding(26)
                .help("Close")
                .accessibilityLabel("Close settings")
        }
    }

    private var content: some View {
        let rows = Array(model.panelRows.enumerated())
        return VStack(alignment: .leading, spacing: 8) {
            Text(model.panel == .game ? model.selected?.name ?? "" : "Settings")
                .font(.wide(30, .heavy))
                .lineLimit(2)
                .minimumScaleFactor(0.6)
                .padding(.bottom, 14)
            ForEach(rows.filter { !$0.element.isAction }, id: \.element.id) { index, row in
                Group {
                    switch row.kind {
                    case .choice(let options, let selected, let select):
                        Choice(title: row.title, options: options, index: selected, isFocused: isFocused(index)) { option in
                            model.focusPanelRow(index)
                            select(option)
                        }
                    case .text(let value, let placeholder, _):
                        TextRow(model: model, row: row, value: value, placeholder: placeholder, isFocused: isFocused(index))
                    case .action: EmptyView()
                    }
                }
                .onHover { if $0 { model.pointerEntered(row: index) } }
            }
            HStack(spacing: 8) {
                ForEach(rows.filter { $0.element.isAction }, id: \.element.id) { index, row in
                    if case .action(let action) = row.kind {
                        Button(row.title, action: action)
                            .buttonStyle(Pill(tone: .ghost, isFocused: isFocused(index)))
                            .onHover { if $0 { model.pointerEntered(row: index) } }
                    }
                }
            }
            .padding(.top, 10)
            Text(caption)
                .font(.system(size: 14, weight: .medium))
                .lineSpacing(2)
                .foregroundStyle(.white.opacity(0.7))
                .frame(height: 42, alignment: .topLeading)
                .padding(.top, 10)
        }
        .frame(width: 580, alignment: .leading)
    }

    private func isFocused(_ index: Int) -> Bool {
        index == model.panelRow && !model.usesPointer
    }

    /// Explains the row in focus: one text at a time instead of one under each row.
    private var caption: String {
        if model.panel == .game, model.selected?.executables.isEmpty == true {
            return "Steam does not say which executable this game uses, so these settings cannot be applied to it alone."
        }
        let rows = model.panelRows
        return rows.indices.contains(model.panelRow) ? rows[model.panelRow].detail ?? "" : ""
    }
}

extension SettingRow {
    var isAction: Bool {
        if case .action = kind { true } else { false }
    }
}

/// Options side by side. The mark slides from one to the other.
private struct Choice: View {
    let title: String
    let options: [String]
    let index: Int
    let isFocused: Bool
    let select: (Int) -> Void

    @Namespace private var mark

    var body: some View {
        HStack(spacing: 14) {
            Text(title)
                .font(.system(size: 15, weight: .medium))
                .foregroundStyle(.white.opacity(0.75))
                .frame(width: 170, alignment: .leading)
            HStack(spacing: 0) {
                ForEach(Array(options.enumerated()), id: \.offset) { option, name in
                    let isOn = option == index
                    Button {
                        select(option)
                    } label: {
                        Text(name)
                            .font(.system(size: 14, weight: .semibold))
                            .lineLimit(1)
                            .frame(maxWidth: .infinity)
                            .frame(height: 34)
                            .foregroundStyle(isOn ? Palette.onHot : .white)
                            .background {
                                if isOn { Capsule(style: .circular).fill(.white).matchedGeometryEffect(id: "mark", in: mark) }
                            }
                            .contentShape(.capsule)
                    }
                    .buttonStyle(.plain)
                    .accessibilityAddTraits(isOn ? .isSelected : [])
                }
            }
            .padding(3)
            .background(.white.opacity(0.1), in: .capsule(style: .circular))
            .focusRing(isFocused, color: Palette.hot)
        }
        .frame(height: 48)
        .contentShape(.rect)
        .animation(.liquid, value: index)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(title)
    }
}
