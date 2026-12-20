// swift-tools-version:5.9
import PackageDescription

let package = Package(
    name: "MidiMouse",
    platforms: [.iOS(.v15), .macOS(.v11), .tvOS(.v15)],
    products: [.library(name: "MidiMouse", targets: ["MidiMouse"])],
    targets: [
        .target(
            name: "MidiMouse",
            path: "dropin/swift/Sources/MidiMouse",
            linkerSettings: [.linkedFramework("CoreMIDI")]
        ),
        .testTarget(
            name: "MidiMouseTests",
            dependencies: ["MidiMouse"],
            path: "dropin/swift/Tests/MidiMouseTests"
        ),
    ]
)
