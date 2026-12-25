import BonfireKit
import Foundation

let usage = """
usage: bonfire run [--prefix <name>] <game.exe> [game arguments]
       bonfire library
       bonfire session
       bonfire install-steam <prefix>

  --prefix <name>   Wine prefix to use (default: default)
"""

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data((message + "\n").utf8))
    exit(64)
}

var args = Array(CommandLine.arguments.dropFirst())
if args.first == "library" {
    for game in SteamLibrary().games() {
        let hours = game.playtimeMinutes / 60
        print("\(game.isInstalled ? "installed" : "         ")  \(game.id)\t\(hours) h\t\(game.name)")
    }
    exit(0)
}
if args.first == "install-steam" {
    // Only for testing: installs into a separate prefix, without touching the Steam in use.
    guard args.count == 2 else { fail(usage) }
    do {
        let installer = try SteamInstaller(engine: Engine.locate(), prefix: Prefix(name: args[1]))
        let done = DispatchSemaphore(value: 0)
        // Top-level code runs on the main thread, which is blocked on the semaphore; the task has to run off it.
        Task.detached {
            do {
                try await installer.install { print("step: \($0)") }
                print("installed")
            } catch {
                print("failed: \(error)")
            }
            done.signal()
        }
        done.wait()
        exit(0)
    } catch {
        fail("\(error)")
    }
}
if args.first == "session" {
    guard let summary = SessionLog.current.summary() else { fail("No measured session.") }
    print(summary)
    exit(0)
}
guard args.first == "run" else { fail(usage) }
args.removeFirst()

var prefixName = "default"
if args.first == "--prefix" {
    guard args.count >= 2 else { fail(usage) }
    prefixName = args[1]
    args.removeFirst(2)
}
guard let exePath = args.first else { fail(usage) }
let gameArgs = Array(args.dropFirst())

do {
    let engine = try Engine.locate()
    let prefix = Prefix(name: prefixName)
    if !prefix.exists {
        print("Creating the prefix \(prefixName). This only happens the first time.")
        try prefix.create(using: engine)
    }
    let executable = URL(fileURLWithPath: exePath).standardizedFileURL
    let status = try GameProcess.run(executable: executable, arguments: gameArgs, engine: engine, prefix: prefix)
    exit(status)
} catch {
    fail("\(error)")
}
