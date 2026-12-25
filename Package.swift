// swift-tools-version: 6.2
import PackageDescription

let package = Package(
    name: "Bonfire",
    platforms: [.macOS(.v15)],
    products: [
        .library(name: "BonfireKit", targets: ["BonfireKit"]),
        .executable(name: "bonfire", targets: ["bonfire"]),
        .executable(name: "BonfireApp", targets: ["BonfireApp"]),
    ],
    targets: [
        .target(name: "BonfireKit", path: "kit/Sources/BonfireKit"),
        .executableTarget(name: "bonfire", dependencies: ["BonfireKit"], path: "cli/Sources/bonfire"),
        .executableTarget(name: "BonfireApp", dependencies: ["BonfireKit"], path: "app/Sources/BonfireApp"),
        .testTarget(name: "BonfireTests", dependencies: ["BonfireKit", "BonfireApp"], path: "tests"),
    ]
)
