// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "MosaicoVision",
    platforms: [.macOS(.v12)],
    products: [.executable(name: "mosaico-vision", targets: ["MosaicoVision"])],
    targets: [
        .target(name: "GestureRecognition"),
        .executableTarget(name: "MosaicoVision", dependencies: ["GestureRecognition"]),
        .testTarget(name: "GestureRecognitionTests", dependencies: ["GestureRecognition"])
    ]
)
