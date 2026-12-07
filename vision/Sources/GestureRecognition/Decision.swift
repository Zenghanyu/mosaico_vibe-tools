import Foundation

public enum Mode: String { case choices, yesno }
public enum Gesture: String, Encodable { case finger1, finger2, finger3, yes, no, up, down }
public enum Phase: String, Encodable { case candidate, confirm, scroll }
public struct Event: Encodable, Equatable {
    public let phase: Phase
    public let gesture: Gesture
    init(_ phase: Phase, _ gesture: Gesture) { self.phase = phase; self.gesture = gesture }
}

// Radians, or scaled landmark displacements. Do not compare a landmark
// estimate against an angle baseline if Vision changes what it can measure.
struct Pose {
    var pitch, yaw: Double
    var center: Point
    var size: Double
    var sources: Int
    func continuous(with other: Pose) -> Bool {
        sources == other.sources && (center - other.center).length < 0.35 * other.size
            && size > other.size * 0.72 && size < other.size * 1.4
    }
    var frontal: Bool { abs(pitch) <= 0.23 && abs(yaw) <= 0.23 }
}

private struct Dwell {
    let start: Double
    var frames = 1
    func elapsed(_ now: Double, _ seconds: Double, _ minimum: Int) -> Bool {
        frames >= minimum && now - start >= seconds
    }
}

struct FingerDecision {
    private var current: Gesture?
    private var dwell: Dwell?
    private var highlighted = false
    private var locked = false
    private var release: Dwell?
    private var coolUntil = -Double.infinity
    private var last = -Double.infinity
    private var lastMatch = -Double.infinity

    mutating func step(_ hand: HandInput, at now: Double) -> Event? {
        let gap = now - last
        last = now
        if gap <= 0 || gap > 0.65 { current = nil; release = nil }
        if locked {
            if hand == .absent && now >= coolUntil {
                if release == nil { release = Dwell(start: now) } else { release?.frames += 1 }
                if release!.elapsed(now, 0.32, 2) { locked = false; release = nil }
            } else { release = nil }
            return nil
        }
        let g: Gesture
        switch hand {
        case .count(1): g = .finger1
        case .count(2): g = .finger2
        case .count(3): g = .finger3
        case .unknown where now - lastMatch <= 0.55: return nil
        default: current = nil; return nil
        }
        if now - lastMatch > 0.65 { current = nil }
        lastMatch = now
        if g != current { current = g; dwell = Dwell(start: now); highlighted = false }
        else { dwell?.frames += 1 }
        if !highlighted && dwell!.elapsed(now, 0.18, 2) { highlighted = true; return Event(.candidate, g) }
        if highlighted && dwell!.elapsed(now, 0.48, 3) {
            current = nil; locked = true; coolUntil = now + 1.5
            return Event(.confirm, g)
        }
        return nil
    }
}

struct HeadDecision {
    private enum State {
        case acquire
        case steady(Pose, Dwell)
        case ready(Pose, Double) // baseline and last neutral sample time
        case moving(Pose, Gesture, Double, Dwell)
        case returning(Pose, Gesture, Double, Double, Dwell?) // sign, deadline, neutral dwell
    }
    private var state = State.acquire
    private var last = -Double.infinity
    private var coolUntil = -Double.infinity

    mutating func step(_ pose: Pose?, at now: Double) -> Event? {
        let gap = now - last
        last = now
        if gap <= 0 || gap > 0.65 { state = .acquire }
        guard now >= coolUntil, let p = pose else { state = .acquire; return nil }
        switch state {
        case .acquire:
            if p.frontal { state = .steady(p, Dwell(start: now)) }
        case .steady(let base, var d):
            guard p.frontal, p.continuous(with: base), abs(p.pitch - base.pitch) < 0.08,
                  abs(p.yaw - base.yaw) < 0.08 else { state = .acquire; return nil }
            d.frames += 1
            state = d.elapsed(now, 0.55, 4) ? .ready(base, now) : .steady(base, d)
        case .ready(let base, let lastNeutral):
            guard p.continuous(with: base) else { state = .acquire; return nil }
            let dy = p.pitch - base.pitch, dx = p.yaw - base.yaw
            if abs(dx) < 0.095 && abs(dy) < 0.095 { state = .ready(base, now) }
            else if now - lastNeutral > 0.8 || (abs(dx) > 0.14 && abs(dy) > 0.14) { state = .acquire }
            else if abs(dy) >= 0.27 { state = .moving(base, .yes, dy.signumValue, Dwell(start: now)) }
            else if abs(dx) >= 0.31 { state = .moving(base, .no, dx.signumValue, Dwell(start: now)) }
        case .moving(let base, let g, let sign, var d):
            let (along, across) = axes(p, base, g)
            guard p.continuous(with: base), along * sign >= (g == .yes ? 0.24 : 0.28),
                  abs(across) < 0.14, now - d.start <= 0.9 else { state = .acquire; return nil }
            d.frames += 1
            if d.elapsed(now, 0.12, 2) {
                state = .returning(base, g, sign, d.start + 1.8, nil)
                return Event(.candidate, g)
            }
            state = .moving(base, g, sign, d)
        case .returning(let base, let g, let sign, let deadline, var d):
            let (along, across) = axes(p, base, g)
            guard p.continuous(with: base), now <= deadline, along * sign >= -0.10,
                  abs(across) < 0.14 else { state = .acquire; return nil }
            if abs(along) <= 0.095 && abs(across) <= 0.095 {
                if d == nil { d = Dwell(start: now) } else { d?.frames += 1 }
                if d!.elapsed(now, 0.18, 2) {
                    coolUntil = now + 1.5; state = .acquire
                    return Event(.confirm, g)
                }
            } else if d != nil { state = .acquire; return nil }
            state = .returning(base, g, sign, deadline, d)
        }
        return nil
    }
    private func axes(_ p: Pose, _ base: Pose, _ g: Gesture) -> (Double, Double) {
        let dp = p.pitch - base.pitch, dy = p.yaw - base.yaw
        return g == .yes ? (dp, dy) : (dy, dp)
    }
}

private extension Double { var signumValue: Double { self >= 0 ? 1 : -1 } }
