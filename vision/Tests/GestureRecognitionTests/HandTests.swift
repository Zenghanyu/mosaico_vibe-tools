import XCTest
@testable import GestureRecognition

final class HandTests: XCTestCase {
    // Joint coordinates only; mirror the geometry to cover either hand.
    private func classify(_ mask: Int, _ mirror: Double, thumbX: Double? = nil) -> HandInput {
        func p(_ x: Double, _ y: Double) -> Point { Point(x: mirror * x, y: y) }
        let thumb = Digit(base: p(8, 3), hinge: p(13, 4), tip: p(thumbX ?? (mask & 1 != 0 ? 20 : 5), 4))
        let fingers = (0..<4).map { i -> Digit in
            let x = 9 - 6 * Double(i), up = mask & (2 << i) != 0
            return Digit(base: p(x, 10), hinge: p(x, 17), tip: p(x, up ? 24 : 11))
        }
        return handCount(wrist: p(0, -10), thumb: thumb, fingers: fingers)
    }
    func testCountingShapesAndUnsupportedPoses() {
        for side: Double in [1, -1] {
            for (mask, n) in [(1,1), (2,1), (3,2), (6,2), (7,3), (14,3), (28,3)] {
                XCTAssertEqual(classify(mask, side), .count(n))
            }
            for mask in [0, 4, 18, 26, 30] { XCTAssertEqual(classify(mask, side), .unknown) }
            guard case .openPalm(let p) = classify(31, side) else {
                XCTFail("Five extended fingers must not count as an answer")
                continue
            }
            XCTAssertEqual(p.width, 18)
            XCTAssertEqual(classify(2, side, thumbX: 15), .unknown)
        }
    }
    func testAmbiguousAndInterruptedHoldsNeverConfirm() {
        let multi = singleHand([1, 2]) { _ in HandInput.count(2) }
        let none = singleHand([Int]()) { _ in HandInput.count(2) }
        for interrupted in [multi, none, .count(1)] {
            var d = FingerDecision()
            let samples: [HandInput] = [.count(2), .count(2), interrupted, .count(2), .count(2)]
            let events = samples.enumerated().compactMap { d.step($1, at: Double($0) * 0.25) }
            XCTAssertEqual(events, [Event(.candidate, .finger2), Event(.candidate, .finger2)])
        }
    }
    func testBriefUncertaintyCanBridgeButCannotConfirmOnItsOwn() {
        var d = FingerDecision()
        let samples: [HandInput] = [.count(2), .unknown, .count(2), .unknown, .count(2)]
        let events = samples.enumerated().compactMap { d.step($1, at: Double($0) * 0.2) }
        XCTAssertEqual(events, [Event(.candidate, .finger2), Event(.confirm, .finger2)])
        var stale = FingerDecision()
        XCTAssertNil(stale.step(.count(2), at: 0))
        XCTAssertEqual(stale.step(.count(2), at: 0.3), Event(.candidate, .finger2))
        for t in [0.6, 0.9, 1.2] { XCTAssertNil(stale.step(.unknown, at: t)) }
        XCTAssertNil(stale.step(.count(2), at: 1.4))
    }
    func testSustainedHoldMapsOnceAndNeedsReleaseToRearm() {
        for (i, g): (Int, Gesture) in [(1, .finger1), (2, .finger2), (3, .finger3)] {
            var d = FingerDecision()
            let hold = Array(repeating: HandInput.count(i), count: 22)
            let samples = hold + [.unknown, .unknown] + hold + [.absent, .absent, .absent] + hold
            let events = samples.enumerated().compactMap { d.step($1, at: Double($0) * 0.2) }
            XCTAssertEqual(events, [Event(.candidate, g), Event(.confirm, g), Event(.candidate, g), Event(.confirm, g)])
        }
    }
}
