import GameController

/// Translates the controller into the same intents that the keyboard produces.
@MainActor
final class ControllerInput {
    var onInput: (Input) -> Void = { _ in }
    var onConnectionChange: (Bool) -> Void = { _ in }

    private var observers: [NSObjectProtocol] = []
    /// The stick fires continuously; it only counts when it crosses the threshold coming from the center.
    private var stickEngaged = false

    func start() {
        let center = NotificationCenter.default
        for name in [Notification.Name.GCControllerDidConnect, .GCControllerDidDisconnect] {
            observers.append(
                center.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                    MainActor.assumeIsolated { self?.refresh() }
                }
            )
        }
        refresh()
    }

    private func refresh() {
        let controllers = GCController.controllers()
        onConnectionChange(!controllers.isEmpty)
        for controller in controllers {
            guard let pad = controller.extendedGamepad else { continue }
            bind(pad.dpad.left, to: .left)
            bind(pad.dpad.right, to: .right)
            bind(pad.dpad.up, to: .up)
            bind(pad.dpad.down, to: .down)
            bind(pad.buttonA, to: .confirm)
            bind(pad.buttonB, to: .back)
            bind(pad.buttonX, to: .gameSettings)
            bind(pad.buttonY, to: .favorite)
            bind(pad.buttonMenu, to: .appSettings)
            bind(pad.leftShoulder, to: .jump(-1))
            bind(pad.rightShoulder, to: .jump(1))
            pad.leftThumbstick.valueChangedHandler = { [weak self] _, x, y in
                MainActor.assumeIsolated { self?.stick(x: x, y: y) }
            }
        }
    }

    private func bind(_ button: GCControllerButtonInput, to input: Input) {
        button.pressedChangedHandler = { [weak self] _, _, pressed in
            MainActor.assumeIsolated { if pressed { self?.onInput(input) } }
        }
    }

    private func stick(x: Float, y: Float) {
        let strongest = max(abs(x), abs(y))
        if strongest < 0.3 {
            stickEngaged = false
        } else if strongest > 0.7, !stickEngaged {
            stickEngaged = true
            if abs(x) > abs(y) {
                onInput(x > 0 ? .right : .left)
            } else {
                onInput(y > 0 ? .up : .down)
            }
        }
    }
}
