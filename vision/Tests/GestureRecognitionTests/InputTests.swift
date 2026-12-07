import XCTest
import ImageIO
import UniformTypeIdentifiers
@testable import GestureRecognition

final class InputTests: XCTestCase {
    private func stream(_ bytes: [UInt8]) -> FrameReader {
        var cursor = 0
        return FrameReader { size in
            let end = min(bytes.count, cursor + min(2, size))
            defer { cursor = end }
            return Data(bytes[cursor..<end])
        }
    }
    func testFragmentedFramesAndCleanEOF() throws {
        let reader = stream([0,0,0,3,1,2,3,0,0,0,1,4])
        XCTAssertEqual(try reader.next(), Data([1,2,3])); XCTAssertEqual(try reader.next(), Data([4]))
        XCTAssertNil(try reader.next())
    }
    func testMalformedOrTruncatedFramesReject() {
        for bytes: [UInt8] in [[0,0], [0,0,0,0], [0,0,0,2,1], [0,16,0,1], [255,255,255,255]] {
            XCTAssertThrowsError(try stream(bytes).next())
        }
        XCTAssertThrowsError(try decodeJPEG(Data([0xff,0xd8,0xff,0xd9])))
    }
    func testVisionRejectsBlankSceneInBothModes() throws {
        // Entirely in memory. No captured pixels or fixture/image files.
        let ctx = try XCTUnwrap(CGContext(data: nil, width: 160, height: 120, bitsPerComponent: 8, bytesPerRow: 160,
                                          space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue))
        ctx.setFillColor(gray: 0.5, alpha: 1); ctx.fill(CGRect(x: 0, y: 0, width: 160, height: 120))
        let image = try XCTUnwrap(ctx.makeImage()), data = NSMutableData()
        let dest = try XCTUnwrap(CGImageDestinationCreateWithData(data, UTType.jpeg.identifier as CFString, 1, nil))
        CGImageDestinationAddImage(dest, image, nil)
        XCTAssertTrue(CGImageDestinationFinalize(dest))
        for mode: Mode in [.choices, .yesno] {
            var recognizer = VisionRecognizer(mode: mode)
            XCTAssertNil(try recognizer.process(data as Data, at: 0))
        }
    }
}
