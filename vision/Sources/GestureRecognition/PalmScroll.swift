import Foundation

struct PalmScroll {
    private enum State {
        case seeking
        case settling(Palm, Double)
        case ready(Palm, neutralAt: Double)
        case returning(Palm)
    }
    private var state = State.seeking
    private var lastPalm = -Double.infinity

    var isTracking: Bool {
        if case .seeking = state { return false }
        return true
    }

    mutating func step(_ hand: HandInput, at now: Double) -> Event? {
        let gap = now - lastPalm
        if gap <= 0 || gap > 0.65 { state = .seeking }
        guard case .openPalm(let palm) = hand else {
            // A brief uncertain frame neither fires nor unblocks a return stroke.
            if hand != .unknown { state = .seeking }
            return nil
        }
        lastPalm = now
        switch state {
        case .seeking:
            state = .settling(palm, now)
        case .settling(let origin, let since):
            if !isNear(palm, origin) { state = .settling(palm, now) }
            else if now - since >= 0.18 { state = .ready(origin, neutralAt: now) }
        case .ready(let origin, let neutralAt):
            if isNear(palm, origin) {
                state = .ready(origin, neutralAt: now)
                return nil
            }
            let delta = palm.center - origin.center
            if !sameScale(palm, origin) || abs(delta.x) > max(9, origin.width * 0.60) || now-neutralAt > 1.25 {
                state = .settling(palm, now)
                return nil
            }
            if abs(delta.y) >= max(18, origin.width * 0.85) && abs(delta.y) >= 1.6 * abs(delta.x) {
                state = .returning(origin)
                // Vision uses bottom-left coordinates: increasing Y means up.
                return Event(.scroll, delta.y > 0 ? .up : .down)
            }
        case .returning(let origin):
            if isNear(palm, origin) { state = .settling(palm, now) }
        }
        return nil
    }

    private func sameScale(_ palm: Palm, _ origin: Palm) -> Bool {
        palm.width >= 0.72 * origin.width && palm.width <= 1.4 * origin.width
    }

    private func isNear(_ palm: Palm, _ origin: Palm) -> Bool {
        sameScale(palm, origin) && (palm.center - origin.center).length <= max(7, origin.width * 0.3)
    }
}
