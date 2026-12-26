import Foundation

/// Why a frame was late.
public enum HitchCause: String, Codable, CaseIterable, Sendable {
    /// A draw waited for its shader to be translated from Direct3D to Metal.
    case shaderTranslation
    /// A draw waited for Metal to compile its pipeline.
    case pipelineCompilation
    /// The game, or the screen, waited for the GPU to finish.
    case gpu
    /// A frame waited for the screen to free an image. Also what a covered window looks like.
    case display
    /// The game created shaders, textures or buffers, or uploaded their contents.
    case resources
    /// DXMT itself: encoding commands, allocating and freeing memory.
    case translationLayer
    /// The game's own thread was computing.
    case game
    /// The game's thread was waiting while the disk was being read.
    case loading
    /// The game's thread was waiting for something outside Direct3D: another thread, a timer, the network.
    case gameWaiting
    /// The log does not say. Always the answer for logs from before the causes were recorded.
    case unknown
}

/// What happened between a frame and the one before it, in milliseconds. One row of the frame log.
struct FrameCosts: Equatable {
    var interval = 0.0
    var pipelineWait = 0.0, drawableWait = 0.0, encode = 0.0
    var gpuWait = 0.0, gpuBusy = 0.0, gpuUpload = 0.0, queryPolls = 0.0
    var translate = 0.0, metal = 0.0
    var resources = 0.0, memory = 0.0
    var gameProcessor = 0.0
    var diskRead = 0.0

    /// The rule that turns the numbers of a late frame into one cause.
    ///
    /// Only what exceeds an ordinary frame counts, so that a game that always spends 8 ms on the GPU does not have every
    /// hitch blamed on it. The encoding thread comes first: while it is stuck, the game waits for it, and those waits
    /// are a consequence. What is left of the interval belongs to the game's thread, split into waiting for the GPU,
    /// creating resources, computing, and waiting for something else. The largest share is the cause.
    func cause(comparedTo typical: FrameCosts) -> HitchCause {
        let excess = interval - typical.interval
        guard excess > 0 else { return .unknown }
        let mine = shares, usual = typical.shares
        func extra(_ share: KeyPath<Shares, Double>) -> Double { max(0, mine[keyPath: share] - usual[keyPath: share]) }

        var amounts: [HitchCause: Double] = [
            (translate > metal ? .shaderTranslation : .pipelineCompilation): extra(\.pipeline),
            .translationLayer: extra(\.encode) + max(0, memory - typical.memory),
            .resources: extra(\.resources),
            .game: extra(\.processor),
            (diskRead > 256 * 1024 ? .loading : .gameWaiting): extra(\.idle),
            .gpu: extra(\.gpu),
        ]
        // Many pipelines compiling at a time take the processors from the game's thread, which then stands still inside a
        // draw without waiting for anything that the log measures.
        if translate + metal > excess * 2 {
            amounts[translate > metal ? .shaderTranslation : .pipelineCompilation, default: 0] += extra(\.idle)
            amounts[.gameWaiting] = nil
            amounts[.loading] = nil
        }
        // The GPU keeps an image busy while it draws on it, and a game may ask in a loop whether the GPU is done:
        // both look like something else, unless the GPU was working for most of the delay.
        if gpuBusy - typical.gpuBusy > excess / 2 {
            amounts[.gpu, default: 0] += extra(\.display) + (queryPolls > 0 ? extra(\.processor) + extra(\.idle) : 0)
            if queryPolls > 0 { amounts[.game] = 0 }
        } else if gpuUpload - typical.gpuUpload > excess / 4 {
            // The GPU was busy copying new textures, on a queue of its own.
            amounts[.resources, default: 0] += extra(\.display) + extra(\.gpu)
            amounts[.gpu] = 0
        } else {
            amounts[.display] = extra(\.display)
        }
        guard let largest = amounts.max(by: { $0.value < $1.value }), largest.value > excess / 4 else { return .unknown }
        return largest.key
    }

    private struct Shares {
        var pipeline = 0.0, display = 0.0, encode = 0.0
        var gpu = 0.0, resources = 0.0, processor = 0.0, idle = 0.0
    }

    /// The interval divided into parts that do not overlap.
    private var shares: Shares {
        var left = interval
        func take(_ amount: Double) -> Double {
            let taken = min(max(0, amount), left)
            left -= taken
            return taken
        }
        var shares = Shares()
        shares.pipeline = take(pipelineWait)
        shares.display = take(drawableWait)
        shares.encode = take(encode - pipelineWait)
        shares.gpu = take(gpuWait)
        shares.resources = take(resources)
        shares.processor = take(gameProcessor - resources)
        shares.idle = left
        return shares
    }
}

public struct Hitch: Codable, Sendable, Equatable {
    /// Seconds since the start of the session.
    public let time: Double
    /// How long the frame took, in milliseconds.
    public let duration: Double
    public let cause: HitchCause
}

/// A session frame by frame: what the summary says in numbers, spread over time and with reasons.
public struct SessionReport: Codable, Sendable, Equatable {
    /// In order. The same frames that `SessionSummary.hitches` counts.
    public let hitches: [Hitch]
    /// Frames finished in each second of the session, from the first one.
    public let framesPerSecond: [Int]

    public var hitchesByCause: [HitchCause: Int] {
        hitches.reduce(into: [:]) { $0[$1.cause, default: 0] += 1 }
    }
}

extension SessionReport {
    init?(_ table: CSVTable) {
        guard let stamps = table["t_ns"], stamps.count > 60, let first = stamps.first, let last = stamps.last else { return nil }
        let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) / 1e6 }
        let mean = intervals.reduce(0, +) / Double(intervals.count)

        // Logs from before the causes have the same names for fewer columns.
        let costs = table["pipeline_wait_ns"] == nil ? nil : FrameCosts.Columns(table)
        let typical = costs?.typical() ?? FrameCosts()

        var perSecond = [Int](repeating: 0, count: Int((last - first) / 1e9) + 1)
        var hitches: [Hitch] = []
        for (index, interval) in intervals.enumerated() {
            let time = (stamps[index + 1] - first) / 1e9
            perSecond[min(max(Int(time), 0), perSecond.count - 1)] += 1
            if interval > 2 * mean {
                let cause = costs?.row(index + 1, interval: interval).cause(comparedTo: typical) ?? .unknown
                hitches.append(Hitch(time: time, duration: interval, cause: cause))
            }
        }
        // The last second is not complete, and would show up as a drop.
        if perSecond.count > 1 { perSecond.removeLast() }
        self.init(hitches: hitches, framesPerSecond: perSecond)
    }
}

extension FrameCosts {
    /// The columns of the log behind each cost, already added up and in milliseconds.
    fileprivate struct Columns {
        private let values: [(WritableKeyPath<FrameCosts, Double>, [Double])]
        private let intervals: [Double]

        init(_ table: CSVTable) {
            let names: [(WritableKeyPath<FrameCosts, Double>, [String])] = [
                (\.pipelineWait, ["pipeline_wait_ns"]), (\.drawableWait, ["drawable_block_ns"]),
                (\.encode, ["encode_prepare_ns", "encode_flush_ns"]), (\.gpuWait, ["commit_ns", "sync_ns", "present_latency_ns"]),
                (\.gpuBusy, ["gpu_ns"]), (\.gpuUpload, ["gpu_upload_ns"]), (\.translate, ["translate_ns"]), (\.metal, ["metal_ns"]),
                (\.resources, ["shader_create_ns", "resource_ns"]), (\.memory, ["heap_ns", "release_ns"]),
                (\.gameProcessor, ["game_cpu_ns"]),
                // Counts, not times.
                (\.queryPolls, ["query_polls"]), (\.diskRead, ["disk_read_bytes"]),
            ]
            values = names.map { cost, names in
                let scale = names[0].hasSuffix("_ns") ? 1e6 : 1
                var sum = [Double](repeating: 0, count: table.count)
                for name in names {
                    guard let column = table[name] else { continue }
                    for index in sum.indices { sum[index] += column[index] / scale }
                }
                return (cost, sum)
            }
            let stamps = table["t_ns"] ?? []
            intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) / 1e6 }
        }

        func row(_ index: Int, interval: Double) -> FrameCosts {
            var costs = FrameCosts(interval: interval)
            for (cost, column) in values { costs[keyPath: cost] = column[index] }
            return costs
        }

        /// The median of each cost. The first frame has no interval, so it does not count.
        func typical() -> FrameCosts {
            func median(_ values: [Double]) -> Double { values.isEmpty ? 0 : values.sorted()[values.count / 2] }
            var costs = FrameCosts(interval: median(intervals))
            for (cost, column) in values where ![\FrameCosts.queryPolls, \.diskRead, \.translate, \.metal].contains(cost) {
                costs[keyPath: cost] = median(Array(column.dropFirst()))
            }
            return costs
        }
    }
}
