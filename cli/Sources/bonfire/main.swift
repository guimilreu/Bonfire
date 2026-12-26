import BonfireKit
import Foundation

let usage = """
usage: bonfire run [--prefix <name>] <game.exe> [game arguments]
       bonfire library
       bonfire add <game.exe or folder> [game arguments]
       bonfire play <id>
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
    for game in (SteamLibrary().games() + AddedLibrary.games()).inShelfOrder() {
        let hours = game.playtimeMinutes / 60
        print("\(game.isInstalled ? "installed" : game.isMissing ? "missing  " : "         ")  \(game.id)\t\(hours) h\t\(game.name)")
    }
    exit(0)
}
if args.first == "add" {
    guard args.count >= 2 else { fail(usage) }
    let url = URL(fileURLWithPath: args[1]).standardizedFileURL
    var isFolder: ObjCBool = false
    guard FileManager.default.fileExists(atPath: url.path, isDirectory: &isFolder) else { fail("File not found: \(url.path)") }
    let candidates = isFolder.boolValue ? GameFolder.candidates(in: url) : [GameFolder.Candidate(executable: url)]
    guard var game = candidates.first else { fail("No Windows game found in \(url.path)") }
    guard candidates.count == 1 else {
        fail("More than one program could be the game. Add one of these:\n" + candidates.map(\.executable.path).joined(separator: "\n"))
    }
    switch GameFolder.kind(of: game.executable) {
    case .unsupported: fail("Not a Windows program that Bonfire can open: \(game.executable.path)")
    // In a folder it was the only thing found; given by name, someone may know better.
    case .installer where isFolder.boolValue:
        fail("This folder only has an installer. Run it first:\nbonfire run --prefix steam \"\(game.executable.path)\"")
    case .installer, .game: break
    }
    if args.count > 2 {
        // Quotes keep each argument in one piece when they are split again.
        game.arguments = args.dropFirst(2).map { $0.isEmpty || $0.contains(" ") ? "\"\($0)\"" : $0 }.joined(separator: " ")
    }
    do {
        let (added, isNew) = try AddedLibrary.add(game, in: isFolder.boolValue ? url : nil)
        print("\(isNew ? "added" : "already in the library")  \(added.id)\t\(added.name)")
        exit(0)
    } catch {
        fail("\(error)")
    }
}
if args.first == "play" {
    guard args.count == 2, let id = Int(args[1]) else { fail(usage) }
    let games = SteamLibrary().games() + AddedLibrary.games()
    guard let game = games.first(where: { $0.id == id }) else { fail("No game with the id \(id). See: bonfire library") }
    do {
        let engine = try Engine.locate()
        let preferences = Preferences.load()
        SessionLog.current.remove()
        guard let added = game.added else {
            preferences.writeGraphicsConfig(games: games)
            try SteamClient(engine: engine).play(game)
            print("Steam is opening \(game.name).")
            exit(0)
        }
        if !SteamLibrary.prefix.exists {
            print("Creating the Windows environment. This only happens the first time.")
            try SteamLibrary.prefix.create(using: engine)
        }
        let start = Date.now
        let process = try GameProcess.start(added, engine: engine, profile: preferences.profile(for: game))
        process.waitUntilExit()
        // A launcher closes before the game that it opened.
        let client = SteamClient(engine: engine)
        while client.isRunning(game) {
            Thread.sleep(forTimeInterval: 1)
        }
        try AddedLibrary.recordSession(of: id, seconds: Date.now.timeIntervalSince(start))
        exit(process.terminationStatus)
    } catch {
        fail("\(error)")
    }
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
