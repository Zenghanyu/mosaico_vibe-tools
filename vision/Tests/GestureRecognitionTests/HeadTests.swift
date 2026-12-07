import XCTest
@testable import GestureRecognition

final class HeadTests: XCTestCase {
    private let neutral = Pose(pitch: 0, yaw: 0, center: Point(x: 0.5, y: 0.5), size: 0.4, sources: 3)
    private func run(_ poses: [Pose?]) -> [Event] {
        var state = HeadDecision()
        return poses.enumerated().compactMap { i, p in state.step(p, at: Double(i) * 0.2) }
    }
    private func moved(_ pitch: Double, _ yaw: Double) -> Pose {
        var p = neutral; p.pitch = pitch; p.yaw = yaw; return p
    }
    private var still: [Pose?] { Array(repeating: neutral, count: 5) }
    func testStaticFrontalAngledAndAbsentFacesNeverAnswer() {
        for p: Pose? in [neutral, moved(0.36, 0), moved(0, -0.4), nil] {
            XCTAssertEqual(run(Array(repeating: p, count: 30)), [])
        }
        XCTAssertEqual(run(Array(repeating: moved(0.36, 0), count: 5) + still), [])
        XCTAssertEqual(run(still + Array(repeating: moved(0.36, 0), count: 20) + still), [Event(.candidate, .yes)])
    }
    func testNodAndShakeNeedExcursionAndStableReturn() {
        for (p, g): (Pose, Gesture) in [(moved(-0.36, 0.03), .yes), (moved(0.01, 0.42), .no), (moved(0, -0.42), .no)] {
            XCTAssertEqual(run(still + [p, p, neutral]), [Event(.candidate, g)])
            XCTAssertEqual(run(still + [p, p, neutral, neutral]), [Event(.candidate, g), Event(.confirm, g)])
        }
    }
    func testAmbiguityInterruptsHeadMotion() {
        let p = moved(0, -0.43), diagonal = moved(0.32, 0.32)
        var switched = neutral; switched.sources = 1
        var jumped = neutral; jumped.center.x = 0.9
        let multiple = singleFace([neutral, neutral]) { $0 }
        let absent = singleFace([Pose]()) { $0 }
        for bad in [multiple, absent, diagonal, switched, jumped] {
            XCTAssertEqual(run(still + [p, p, bad] + still), [Event(.candidate, .no)])
        }
        XCTAssertEqual(run(still + [diagonal, diagonal] + still), [])
        XCTAssertEqual(run(still + [p] + still), [])
    }
    func testCooldownAndRearming() {
        let p = moved(0.4, 0), motion: [Pose?] = [p, p, neutral, neutral]
        let answer = [Event(.candidate, .yes), Event(.confirm, .yes)]
        XCTAssertEqual(run(still + motion + still + motion), answer)
        XCTAssertEqual(run(still + motion + Array(repeating: neutral, count: 14) + motion), answer + answer)
    }
    func testLargeGapBreaksMovement() {
        var state = HeadDecision()
        let samples = still + [moved(0, 0.41), moved(0, 0.41)]
        for (i, p) in samples.enumerated() { _ = state.step(p, at: 0.2 * Double(i)) }
        XCTAssertNil(state.step(neutral, at: 4)); XCTAssertNil(state.step(neutral, at: 4.3))
    }
    func testSlowDriftDoesNotArmAnswer() {
        let drift = Array(repeating: moved(0.17, 0), count: 8)
        XCTAssertEqual(run(still + drift + [moved(0.35, 0), moved(0.35, 0)] + still), [])
    }
}
