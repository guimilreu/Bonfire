import Foundation

/// The work that would make a game stall, done before it opens: the first use of a new engine, which Rosetta has to
/// translate, and the effects of a game when an update of the engine or of macOS threw away the compiled ones.
public struct Warmup: Sendable {
    public enum Step: Equatable, Sendable {
        case engine
        /// The effects that one executable used in earlier sessions.
        case effects(file: URL, count: Int)
    }

    public let engine: Engine
    /// Where Metal and DXMT keep what they compile, in a folder for each executable. Tests give another one.
    var compiled = Self.systemCache

    public init(engine: Engine) {
        self.engine = engine
    }

    /// With fewer than this the game builds them at its start before anyone notices, and opening Windows takes longer.
    static let fewestEffects = 50
    /// Something is wrong after this; the game opens and does the work itself.
    private static let longestStep: Duration = .seconds(90)

    // MARK: What is needed

    /// Which engine and which macOS each thing was last ready for.
    private struct Record: Codable {
        var engine: String?
        var effects: [String: String] = [:]
    }

    private static var recordURL: URL { Storage.cache.appending(path: "ready.json") }

    private static func record() -> Record {
        (try? JSONDecoder().decode(Record.self, from: Data(contentsOf: recordURL))) ?? Record()
    }

    private static let recordLock = NSLock()

    private static func change(_ body: (inout Record) -> Void) {
        // Two changes at a time would both start from the same file, and the second one would undo the first.
        recordLock.lock()
        defer { recordLock.unlock() }
        var record = record()
        body(&record)
        try? FileManager.default.createDirectory(at: Storage.cache, withIntermediateDirectories: true)
        try? JSONEncoder().encode(record).write(to: recordURL, options: .atomic)
    }

    private var program: URL { engine.root.appending(path: "lib/bonfire/warmup.exe") }

    /// Changes with each build of the engine and each update of macOS.
    var system: String {
        let files = ["x86_64-unix/ntdll.so", "x86_64-unix/winemetal.so", "x86_64-windows/d3d11.dll", "x86_64-windows/winemetal.dll"]
        let parts = files.map { file -> String in
            let path = engine.root.appending(path: "lib/wine/\(file)").path
            let values = try? FileManager.default.attributesOfItem(atPath: path)
            let date = (values?[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0
            return "\(Int(date)).\(values?[.size] as? Int ?? 0)"
        }
        return (parts + [ProcessInfo.processInfo.operatingSystemVersionString]).joined(separator: " ")
    }

    /// Nothing to do is the usual answer, and it only takes reading a few small files.
    public func steps(for game: Game) -> [Step] {
        // An engine from before this existed.
        guard FileManager.default.fileExists(atPath: program.path) else { return [] }
        let record = Self.record()
        let system = system
        var steps: [Step] = record.engine == system ? [] : [.engine]
        for file in Self.effectFiles(of: game) {
            guard record.effects[Self.key(file)] != system || !isCompiled(file) else { continue }
            let count = Self.effectCount(file)
            if count >= Self.fewestEffects { steps.append(.effects(file: file, count: count)) }
        }
        return steps
    }

    /// A game that was played built everything itself.
    public func markReady(_ game: Game) {
        let system = system
        Self.change { record in
            record.engine = system
            for file in Self.effectFiles(of: game) { record.effects[Self.key(file)] = system }
        }
    }

    private func markReady(_ step: Step) {
        let system = system
        Self.change { record in
            switch step {
            case .engine: record.engine = system
            case .effects(let file, _): record.effects[Self.key(file)] = system
            }
        }
    }

    private static func key(_ file: URL) -> String {
        file.pathComponents.suffix(2).joined(separator: "/")
    }

    /// The files of DXMT for this game. All the games of Steam share a folder, where the executables tell them apart.
    static func effectFiles(of game: Game) -> [URL] {
        let files = ((try? FileManager.default.contentsOfDirectory(at: game.cacheFolder, includingPropertiesForKeys: nil)) ?? [])
            .filter { $0.pathExtension == "pso" }.sorted { $0.path < $1.path }
        guard game.added == nil else { return files }
        let names = Set(game.executables.map { $0.lowercased() + ".pso" })
        return files.filter { names.contains($0.lastPathComponent.lowercased()) }
    }

    /// Pipelines in a file of DXMT: a magic number, and then records with their kind, their size, and a SHA-1 before the
    /// contents. Jumps from one to the next without reading the contents.
    static func effectCount(_ file: URL) -> Int {
        guard let data = try? Data(contentsOf: file, options: .mappedIfSafe), data.starts(with: Data("DXMTPSO1".utf8)) else { return 0 }
        return data.withUnsafeBytes { bytes in
            var count = 0
            var offset = 8
            while offset + 28 <= bytes.count {
                let kind = bytes.loadUnaligned(fromByteOffset: offset, as: UInt32.self)
                offset += 28 + Int(bytes.loadUnaligned(fromByteOffset: offset + 4, as: UInt32.self))
                // The last one is cut when the game was ended while writing it.
                if offset <= bytes.count, kind == 2 || kind == 3 { count += 1 }
            }
            return count
        }
    }

    private static var systemCache: URL {
        var path = [CChar](repeating: 0, count: Int(PATH_MAX))
        confstr(_CS_DARWIN_USER_CACHE_DIR, &path, path.count)
        return URL(fileURLWithPath: String(decoding: path.prefix { $0 != 0 }.map(UInt8.init(bitPattern:)), as: UTF8.self))
            .appending(path: "dxmt")
    }

    /// macOS empties these folders when the disk is full, and they do not move to a new Mac.
    private func isCompiled(_ file: URL) -> Bool {
        let folder = compiled.appending(path: file.deletingPathExtension().lastPathComponent)
        let files = (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []
        return files.contains { $0.hasPrefix("shaders_") && $0.hasSuffix(".db") } && files.contains("com.apple.metal")
    }

    // MARK: Doing it

    /// Does one step. Cancelling the task ends it at once, and the game does what is left. `progress` goes from 0 to 1,
    /// and is only called by an engine that says how far it is.
    public func run(_ step: Step, progress: @escaping @Sendable (Double) -> Void) async throws {
        var env = GameProcess.environment(engine: engine, prefix: SteamLibrary.prefix)
        env["DXMT_LOG_LEVEL"] = "info"
        var copy = program
        if case .effects(let file, _) = step {
            // Until it is done: one that is skipped leaves half of the compiled effects, which look like all of them.
            Self.change { $0.effects[Self.key(file)] = nil }
            // The compiled effects are kept by the name of the executable.
            copy = Storage.cache.appending(path: "warmup/\(file.deletingPathExtension().lastPathComponent)")
            try FileManager.default.createDirectory(at: copy.deletingLastPathComponent(), withIntermediateDirectories: true)
            try? FileManager.default.removeItem(at: copy)
            try FileManager.default.copyItem(at: program, to: copy)
            env["DXMT_PIPELINE_CACHE_PATH"] = Storage.windowsPath(file.deletingLastPathComponent())
        }
        defer { if copy != program { try? FileManager.default.removeItem(at: copy) } }

        let process = Process()
        process.executableURL = engine.wine
        process.arguments = [copy.path] + (step == .engine ? ["engine"] : [])
        process.environment = env
        process.currentDirectoryURL = copy.deletingLastPathComponent()
        process.standardOutput = FileHandle.nullDevice
        // DXMT writes its log here.
        let log = Pipe()
        process.standardError = log
        let isDone = await withTaskCancellationHandler {
            await withTaskGroup(of: Bool.self) { group in
                group.addTask { await Self.follow(process, log: log, step: step, progress: progress) }
                group.addTask {
                    // A Mac that sleeps in the middle does not use up the time.
                    try? await Task.sleep(for: Self.longestStep, clock: .suspending)
                    return false
                }
                let first = await group.next() ?? false
                if process.isRunning { process.terminate() }
                group.cancelAll()
                return first
            }
        } onCancel: {
            if process.isRunning { process.terminate() }
        }
        try Task.checkCancellation()
        if isDone { markReady(step) }
    }

    /// Ends when the engine says that every effect is ready, or with the program itself.
    private static func follow(_ process: Process, log: Pipe, step: Step, progress: @escaping @Sendable (Double) -> Void) async -> Bool {
        // The services of Windows that this may start inherit the pipe, so its end says nothing: the program does.
        let ended = AsyncStream<Bool> { stream in
            let text = LogText()
            log.fileHandleForReading.readabilityHandler = { handle in
                for line in text.lines(adding: handle.availableData) {
                    switch LogLine(line) {
                    case .progress(let part): progress(part)
                    case .done: if step != .engine { stream.yield(true) }
                    case .unusable: stream.yield(false)
                    case nil: break
                    }
                }
            }
            process.terminationHandler = { process in
                stream.yield(step == .engine && process.terminationReason == .exit && process.terminationStatus == 0)
            }
            // After the handlers: a program that ends at once has to be noticed too.
            do { try process.run() } catch { stream.yield(false) }
        }
        defer { log.fileHandleForReading.readabilityHandler = nil }
        for await result in ended { return result }
        return false
    }

    /// What DXMT says about the pipelines of earlier sessions.
    enum LogLine: Equatable {
        /// Every so many effects.
        case progress(Double)
        case done
        /// The file cannot be opened, or nothing in it can be read: nothing else will be said about it.
        case unusable

        init?(_ line: String) {
            if line.contains("Pipelines of earlier sessions are ready: ") {
                self = .done
            } else if line.contains("Pipelines will not be remembered") || line.contains("damaged after 0 records") {
                self = .unusable
            } else if let numbers = line.firstMatch(of: /Pipelines of earlier sessions: (\d+) of (\d+)/),
                let done = Double(numbers.1), let all = Double(numbers.2), all > 0
            {
                self = .progress(min(done / all, 1))
            } else {
                return nil
            }
        }
    }

    /// Joins the pieces that a pipe gives into lines. Only the handler of one pipe uses it, one call at a time.
    private final class LogText: @unchecked Sendable {
        private var rest = Data()

        func lines(adding data: Data) -> [String] {
            rest.append(data)
            guard let end = rest.lastIndex(of: UInt8(ascii: "\n")) else { return [] }
            defer { rest = Data(rest[(end + 1)...]) }
            return String(decoding: rest[..<end], as: UTF8.self).split(whereSeparator: \.isNewline).map(String.init)
        }
    }
}
