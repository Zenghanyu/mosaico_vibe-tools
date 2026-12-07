import Foundation

struct Point: Equatable {
    var x, y: Double
    static func - (lhs: Self, rhs: Self) -> Self { .init(x: lhs.x - rhs.x, y: lhs.y - rhs.y) }
    func dot(_ other: Self) -> Double { x * other.x + y * other.y }
    var length: Double { hypot(x, y) }
}

struct Digit {
    // Pixel coordinates (not independently normalized x and y).
    let base, hinge, tip: Point
}

struct Palm: Equatable { let center: Point; let width: Double }
enum HandInput: Equatable { case absent, multiple, unknown, count(Int), openPalm(Palm) }

// Classify only deliberately recognizable counting shapes. Never treat an
// uncertain/occluded finger as folded. Distances use the hand's own scale;
// axes move with the hand and are independent of mirror/handedness.
func handCount(wrist: Point, thumb: Digit, fingers: [Digit]) -> HandInput {
    guard fingers.count == 4 else { return .unknown }
    let across = fingers[0].base - fingers[3].base
    let width = across.length
    guard width >= 12 else { return .unknown }
    let lateral = (thumb.tip - fingers[0].base).dot(across) / (width * width)
    let thumbSegment = thumb.hinge - thumb.base, thumbEnd = thumb.tip - thumb.hinge
    let thumbLength = thumbSegment.length * thumbEnd.length
    guard thumbLength > 0 else { return .unknown }
    var mask: Int
    if lateral > 0.44 && thumbSegment.dot(thumbEnd) / thumbLength > 0.66 {
        mask = 1
    } else if lateral < 0.23 {
        mask = 0
    } else { return .unknown }

    for (i, f) in fingers.enumerated() {
        let proximal = f.hinge - f.base, distal = f.tip - f.hinge
        let palm = f.base - wrist
        let plen = proximal.length, dlen = distal.length
        guard plen > 0, dlen > 0, palm.length > 0 else { return .unknown }
        let outward = distal.dot(palm) / (width * palm.length)
        if outward > 0.20 && proximal.dot(distal) / (plen * dlen) > 0.74 {
            mask |= 1 << (i + 1)
        } else if outward > -0.07 && (f.tip - f.base).length > 0.25 * width {
            return .unknown
        }
    }
    switch mask {
    case 0b00001, 0b00010: return .count(1) // thumb OR index
    case 0b00011, 0b00110: return .count(2) // thumb+index OR V
    case 0b00111, 0b01110, 0b11100: return .count(3)
    case 0b11111:
        let knuckles = fingers[0].base, far = fingers[3].base
        return .openPalm(Palm(center: Point(x: (knuckles.x+far.x+2*wrist.x)/4,
                                            y: (knuckles.y+far.y+2*wrist.y)/4), width: width))
    default: return .unknown
    }
}
