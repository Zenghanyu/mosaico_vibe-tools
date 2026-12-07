import Foundation

public struct FrameReader {
    static let limit = 1 << 20
    enum Failure: Error { case truncated, invalidLength }
    private let read: (Int) throws -> Data?
    public init(input: FileHandle) { read = { try input.read(upToCount: $0) } }
    init(read: @escaping (Int) throws -> Data?) { self.read = read }

    private func exactly(_ n: Int, allowEOF: Bool = false) throws -> Data? {
        guard var data = try read(n), !data.isEmpty else {
            if allowEOF { return nil }
            throw Failure.truncated
        }
        if data.count < n { data.reserveCapacity(n) }
        while data.count < n {
            guard let part = try read(n - data.count), !part.isEmpty else { throw Failure.truncated }
            data.append(part)
        }
        return data
    }
    public func next() throws -> Data? {
        guard let header = try exactly(4, allowEOF: true) else { return nil }
        let n = header.reduce(0) { $0 << 8 | Int($1) }
        guard (1...Self.limit).contains(n) else { throw Failure.invalidLength }
        return try exactly(n)
    }
}
