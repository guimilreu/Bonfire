import Foundation
import Testing
@testable import BonfireKit

struct SessionLogTests {
    private static let oldHeader = "frame,t_ns,commit_ns,sync_ns,encode_prepare_ns,encode_flush_ns,drawable_block_ns,"
        + "present_latency_ns,latency,cmdbufs,present_to_encode_ns"
    private static let header = oldHeader + ",game_drawable_ns,pipeline_wait_ns,pipeline_waits,shader_create_ns,"
        + "translate_ns,shaders,metal_ns,pipelines,resource_ns,resources,heap_ns,release_ns,gpu_ns,query_polls,"
        + "game_cpu_ns,disk_read_bytes,gpu_upload_ns"

    /// 400 frames of 16 ms, except for the ones given: a duration in ms and the columns that explain it, in ms or units.
    private func log(header: String = header, _ late: [Int: (Double, [String: Double])]) throws -> SessionLog {
        let ordinary = ["encode_prepare_ns": 1.0, "encode_flush_ns": 1, "drawable_block_ns": 8, "gpu_ns": 4, "game_cpu_ns": 3]
        var clock = 1.0e18
        var text = header + "\r\n"
        for frame in 0..<400 {
            let (duration, costs) = late[frame] ?? (16, [:])
            clock += duration * 1e6
            let values = ordinary.merging(costs) { $1 }
            let cells = header.split(separator: ",").map { column -> String in
                switch column {
                case "frame": "\(frame)"
                case "t_ns": String(format: "%.0f", clock)
                default: String(format: "%.0f", (values[String(column)] ?? 0) * (column.hasSuffix("_ns") ? 1e6 : 1))
                }
            }
            text += cells.joined(separator: ",") + "\r\n"
        }
        let folder = FileManager.default.temporaryDirectory.appending(path: "bonfire-log-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let log = SessionLog(folder: folder)
        try text.write(to: log.frames, atomically: true, encoding: .utf8)
        return log
    }

    @Test(arguments: [
        (HitchCause.shaderTranslation, ["encode_prepare_ns": 81, "pipeline_wait_ns": 80, "translate_ns": 60, "metal_ns": 20,
                                        // the game waits too, but only because the encoding thread is stuck
                                        "sync_ns": 85]),
        (.pipelineCompilation, ["encode_prepare_ns": 81, "pipeline_wait_ns": 80, "translate_ns": 5, "metal_ns": 90, "present_latency_ns": 80]),
        // many at a time: the game's thread gets no processor
        (.pipelineCompilation, ["pipeline_wait_ns": 5, "translate_ns": 20, "metal_ns": 250]),
        (.gameWaiting, ["pipeline_wait_ns": 5, "translate_ns": 5, "metal_ns": 60]),
        (.gpu, ["present_latency_ns": 85, "gpu_ns": 90]),
        // the image is not free because the GPU is still drawing on it
        (.gpu, ["drawable_block_ns": 90, "gpu_ns": 95]),
        // the game asks in a loop whether the GPU is done
        (.gpu, ["game_cpu_ns": 90, "gpu_ns": 88, "query_polls": 900]),
        (.display, ["drawable_block_ns": 95]),
        (.resources, ["resource_ns": 70, "game_cpu_ns": 75]),
        (.resources, ["shader_create_ns": 70, "game_cpu_ns": 75]),
        // the frame after a large upload: the GPU is still copying
        (.resources, ["drawable_block_ns": 90, "gpu_upload_ns": 70]),
        (.translationLayer, ["encode_prepare_ns": 85]),
        (.game, ["game_cpu_ns": 90]),
        (.loading, ["disk_read_bytes": 5e6]),
        (.gameWaiting, [:]),
    ] as [(HitchCause, [String: Double])])
    func findsTheCauseOfAHitch(_ cause: HitchCause, _ costs: [String: Double]) throws {
        let log = try log([250: (100, costs)])
        defer { try? FileManager.default.removeItem(at: log.folder) }
        let report = try #require(log.report())
        #expect(report.hitches.map(\.cause) == [cause])
        #expect(report.hitches.first.map { abs($0.duration - 100) < 0.01 } == true)
    }

    @Test func countsHitchesByCauseAndFramesOverTime() throws {
        let log = try log([
            200: (100, ["game_cpu_ns": 90]), 260: (120, ["game_cpu_ns": 110]), 300: (100, ["present_latency_ns": 85, "gpu_ns": 90]),
        ])
        defer { try? FileManager.default.removeItem(at: log.folder) }
        let report = try #require(log.report())
        #expect(report.hitchesByCause == [.game: 2, .gpu: 1])
        #expect(report.hitches.count == log.summary()?.hitches)
        // 300 frames after the skipped ones: 5.06 s, of which 5 complete seconds.
        #expect(report.framesPerSecond.count == 5)
        #expect(report.framesPerSecond.allSatisfy { (55...63).contains($0) })
    }

    @Test func readsLogsFromBeforeTheCauses() throws {
        let log = try log(header: Self.oldHeader, [250: (100, ["encode_prepare_ns": 90])])
        defer { try? FileManager.default.removeItem(at: log.folder) }
        #expect(log.summary()?.hitches == 1)
        #expect(log.report()?.hitchesByCause == [.unknown: 1])
    }

    @Test func aLogThatEndsInTheMiddleOfALineIsStillRead() throws {
        let log = try log([250: (100, ["game_cpu_ns": 90])])
        defer { try? FileManager.default.removeItem(at: log.folder) }
        let text = try String(contentsOf: log.frames, encoding: .utf8)
        try String(text.dropLast(60)).write(to: log.frames, atomically: true, encoding: .utf8)
        #expect(log.report()?.hitchesByCause == [.game: 1])
    }
}
