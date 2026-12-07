import XCTest
@testable import GestureRecognition

final class PalmScrollTests: XCTestCase {
    private func palm(_ y: Double, x: Double = 0, width: Double = 32) -> HandInput {
        .openPalm(Palm(center: Point(x:x, y:y), width:width))
    }

    func testOneStepPerStrokeAndQuietReturn() {
        var swipe = PalmScroll()
        for (t, y) in [(0.0, 0.0), (0.25, 0), (0.5, -17)] {
            XCTAssertNil(swipe.step(palm(y), at:t))
        }
        XCTAssertEqual(swipe.step(palm(-35), at:0.75), Event(.scroll, .down))
        for (t, y) in [(1.0, -35.0), (1.25, -42), (1.5, -16), (1.75, 1), (2.0, 1)] {
            XCTAssertNil(swipe.step(palm(y), at:t))
        }
        XCTAssertEqual(swipe.step(palm(32), at:2.25), Event(.scroll, .up))
    }

    func testDiagonalDepthAndSlowDriftDoNotScroll() {
        for ending in [palm(32, x:24), palm(32, width:50)] {
            var swipe = PalmScroll()
            XCTAssertNil(swipe.step(palm(0), at:0))
            XCTAssertNil(swipe.step(palm(0), at:0.25))
            XCTAssertNil(swipe.step(ending, at:0.5))
        }
        var slow = PalmScroll()
        for (i, y) in [0.0, 0, 10, 14, 18, 21, 25, 30, 38].enumerated() {
            XCTAssertNil(slow.step(palm(y), at:Double(i)*0.25))
        }
    }

    func testAmbiguityOrFrameGapCannotCompleteAStroke() {
        for interruption: HandInput in [.absent, .multiple, .count(2)] {
            var swipe = PalmScroll()
            XCTAssertNil(swipe.step(palm(0), at:0))
            XCTAssertNil(swipe.step(palm(0), at:0.25))
            XCTAssertNil(swipe.step(interruption, at:0.5))
            XCTAssertFalse(swipe.isTracking)
            XCTAssertNil(swipe.step(palm(35), at:0.75))
        }
        var swipe = PalmScroll()
        XCTAssertNil(swipe.step(palm(0), at:0))
        XCTAssertNil(swipe.step(palm(0), at:0.25))
        XCTAssertNil(swipe.step(palm(35), at:1.0))
    }

    func testOneUncertainFrameDoesNotDisarmReturn() {
        var swipe = PalmScroll()
        XCTAssertNil(swipe.step(palm(0), at:0))
        XCTAssertNil(swipe.step(palm(0), at:0.25))
        XCTAssertEqual(swipe.step(palm(35), at:0.5), Event(.scroll, .up))
        XCTAssertNil(swipe.step(.unknown, at:0.75))
        XCTAssertTrue(swipe.isTracking)
        XCTAssertNil(swipe.step(palm(0), at:1.0))
        XCTAssertNil(swipe.step(palm(-32), at:1.25))
    }
}
