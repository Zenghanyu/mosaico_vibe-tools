import Darwin
import Foundation
import GestureRecognition

guard CommandLine.arguments.count == 2, let mode = Mode(rawValue: CommandLine.arguments[1]) else {
    fputs("usage: mosaico-vision choices|yesno\n", stderr)
    exit(64)
}
// No frame files, debug dumps, external commands or camera-device access.
var coreLimit = rlimit(rlim_cur: 0, rlim_max: 0)
guard setrlimit(RLIMIT_CORE, &coreLimit) == 0 else { exit(1) }
let frames = FrameReader(input: .standardInput)
var recognizer = VisionRecognizer(mode: mode)
let encoder = JSONEncoder()
do {
    while try autoreleasepool(invoking: { () throws -> Bool in
        guard let data = try frames.next() else { return false }
        if let event = try recognizer.process(data, at: ProcessInfo.processInfo.systemUptime) {
            var message = try encoder.encode(event)
            message.append(0x0a)
            try FileHandle.standardOutput.write(contentsOf: message)
        }
        return true
    }) {}
} catch {
    fputs("mosaico-vision: frame processing stopped\n", stderr)
    exit(1)
}
