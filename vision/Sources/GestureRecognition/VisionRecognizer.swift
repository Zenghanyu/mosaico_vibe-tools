import Foundation
import ImageIO
import UniformTypeIdentifiers
import Vision

public enum RecognitionError: Error { case invalidJPEG }

// The only image entry point: bounded JPEG data supplied by the pipe owner.
// ImageIO's cache policy applies to both the source and the decoded image.
func decodeJPEG(_ data: Data) throws -> CGImage {
    let options = [kCGImageSourceShouldCache: false] as CFDictionary
    guard (4...FrameReader.limit).contains(data.count), data.starts(with: [0xff, 0xd8]),
          data.suffix(2).elementsEqual([0xff, 0xd9]),
          let src = CGImageSourceCreateWithData(data as CFData, options),
          CGImageSourceGetType(src) as String? == UTType.jpeg.identifier,
          CGImageSourceGetCount(src) == 1,
          let props = CGImageSourceCopyPropertiesAtIndex(src, 0, options) as? [CFString: Any],
          let w = props[kCGImagePropertyPixelWidth] as? Int, let h = props[kCGImagePropertyPixelHeight] as? Int,
          (1...4096).contains(w), (1...4096).contains(h), w * h <= 4_194_304,
          CGImageSourceGetStatus(src) == .statusComplete,
          let image = CGImageSourceCreateImageAtIndex(src, 0, options),
          CGImageSourceGetStatusAtIndex(src, 0) == .statusComplete else { throw RecognitionError.invalidJPEG }
    return image
}

// Decision entry points accept single observations only. Even a low-confidence
// second person/hand makes identity ambiguous; do not filter then take first.
func singleHand<T>(_ observations: [T], classify: (T) throws -> HandInput) rethrows -> HandInput {
    if observations.isEmpty { return .absent }
    guard observations.count == 1 else { return .multiple }
    return try classify(observations[0])
}
func singleFace<T>(_ observations: [T], classify: (T) throws -> Pose?) rethrows -> Pose? {
    guard observations.count == 1 else { return nil }
    return try classify(observations[0])
}

private func classifyHand(_ hand: VNHumanHandPoseObservation, _ image: CGImage) throws -> HandInput {
    guard hand.confidence >= 0.65 else { return .unknown }
    let points = try hand.recognizedPoints(.all)
    func point(_ name: VNHumanHandPoseObservation.JointName) -> Point? {
        guard let p = points[name], p.confidence >= 0.45, p.x.isFinite, p.y.isFinite else { return nil }
        return Point(x: p.x * Double(image.width), y: p.y * Double(image.height))
    }
    func digit(_ a: VNHumanHandPoseObservation.JointName, _ b: VNHumanHandPoseObservation.JointName,
               _ c: VNHumanHandPoseObservation.JointName) -> Digit? {
        guard let base = point(a), let hinge = point(b), let tip = point(c) else { return nil }
        return Digit(base: base, hinge: hinge, tip: tip)
    }
    guard let wrist = point(.wrist), let thumb = digit(.thumbMP, .thumbIP, .thumbTip),
          let index = digit(.indexMCP, .indexPIP, .indexTip),
          let middle = digit(.middleMCP, .middlePIP, .middleTip),
          let ring = digit(.ringMCP, .ringPIP, .ringTip),
          let little = digit(.littleMCP, .littlePIP, .littleTip) else { return .unknown }
    return handCount(wrist: wrist, thumb: thumb, fingers: [index, middle, ring, little])
}

private func center(_ region: VNFaceLandmarkRegion2D?) -> CGPoint? {
    guard let region, region.pointCount > 0 else { return nil }
    let sum = region.normalizedPoints.reduce(CGPoint.zero) { CGPoint(x: $0.x + $1.x, y: $0.y + $1.y) }
    return CGPoint(x: sum.x / Double(region.pointCount), y: sum.y / Double(region.pointCount))
}

private func facePose(_ face: VNFaceObservation, handler: VNImageRequestHandler) throws -> Pose? {
    let box = face.boundingBox
    guard face.confidence >= 0.75, min(box.width, box.height) > 0.08,
          abs(face.roll?.doubleValue ?? 0) < 0.32 else { return nil }
    var pitch = face.pitch?.doubleValue, yaw = face.yaw?.doubleValue
    let sources = (pitch == nil ? 0 : 1) | (yaw == nil ? 0 : 2)
    if pitch == nil || yaw == nil {
        let request = VNDetectFaceLandmarksRequest()
        request.inputFaceObservations = [face]
        try handler.perform([request])
        guard let results = request.results, results.count == 1, let lm = results[0].landmarks,
              lm.confidence >= 0.65, let l = center(lm.leftEye), let r = center(lm.rightEye),
              let nose = lm.nose?.normalizedPoints.min(by: { $0.y < $1.y }), let mouth = center(lm.outerLips)
        else { return nil }
        let eye = CGPoint(x: (l.x + r.x) / 2, y: (l.y + r.y) / 2)
        let span = abs(l.x - r.x), height = eye.y - mouth.y
        guard span > 0.12, height > 0.12, abs(l.y - r.y) < 0.25 * span else { return nil }
        yaw = yaw ?? (nose.x - eye.x) / span * 1.8
        pitch = pitch ?? ((eye.y - nose.y) / height - 0.60) * 2.1
    }
    guard let pitch, let yaw, pitch.isFinite, yaw.isFinite else { return nil }
    return Pose(pitch: pitch, yaw: yaw, center: Point(x: box.midX, y: box.midY), size: max(box.width, box.height), sources: sources)
}

public struct VisionRecognizer {
    private let mode: Mode
    private var finger = FingerDecision(), head = HeadDecision(), palmScroll = PalmScroll()
    private let hands = VNDetectHumanHandPoseRequest()
    private let diagnostics = ProcessInfo.processInfo.environment["MOSAICO_GESTURE_DIAG"] == "1"
    public init(mode: Mode) {
        self.mode = mode
        hands.maximumHandCount = 2
    }

    public mutating func process(_ jpeg: Data, at now: Double) throws -> Event? {
        let image = try decodeJPEG(jpeg)
        let handler = VNImageRequestHandler(cgImage: image, orientation: .up, options: [:])
        try handler.perform([hands])
        let hand = try singleHand(hands.results ?? []) { try classifyHand($0, image) }
        let scroll = palmScroll.step(hand, at: now)
        if palmScroll.isTracking {
            _ = finger.step(.multiple, at: now)
            _ = head.step(nil, at: now)
            return scroll
        }
        switch mode {
        case .choices:
            if diagnostics {
                let state: String
                switch hand {
                case .absent: state = "no_hand"
                case .multiple: state = "multiple"
                case .unknown: state = "ambiguous"
                case .count(let n): state = "count_\(n)"
                case .openPalm: state = "open_palm"
                }
                FileHandle.standardError.write(Data("gesture: \(state)\n".utf8))
            }
            return finger.step(hand, at: now)
        case .yesno:
            let request = VNDetectFaceRectanglesRequest()
            request.revision = VNDetectFaceRectanglesRequestRevision3
            try handler.perform([request])
            let pose = try singleFace(request.results ?? []) { try facePose($0, handler: handler) }
            return head.step(pose, at: now)
        }
    }
}
