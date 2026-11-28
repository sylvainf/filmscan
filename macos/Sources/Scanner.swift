import Foundation
import CoreGraphics

struct ScanDevice: Identifiable, Hashable {
    let id: String      // SANE backend name, e.g. pieusb
    let label: String
}

struct DeviceGeometry {
    var widthMM: Double = 37.6767
    var heightMM: Double = 24.2993
    var maxResolution: Int = 3600
}

enum ScanError: LocalizedError {
    case scanimageMissing(String)
    case failed(String)
    case cancelled

    var errorDescription: String? {
        switch self {
        case .scanimageMissing(let path):
            return "scanimage introuvable : \(path)"
        case .failed(let message):
            return message.isEmpty ? "Le scan a échoué." : message
        case .cancelled:
            return "Scan annulé."
        }
    }
}

/// Thin wrapper around SANE's `scanimage` command-line tool.
final class ScannerService: @unchecked Sendable {
    /// Resolution order: $FILMSCAN_SCANIMAGE, the `scanimagePath` user default
    /// (`defaults write local.filmscan scanimagePath /path/to/scanimage`), the copy bundled in
    /// the application, the patched build installed by sane/build-sane.sh
    /// (~/.local/sane-pieusb), then the usual install locations.
    static var scanimagePath: String {
        if let env = ProcessInfo.processInfo.environment["FILMSCAN_SCANIMAGE"], !env.isEmpty { return env }
        if let saved = UserDefaults.standard.string(forKey: "scanimagePath"), !saved.isEmpty { return saved }
        if let bundled = Bundle.main.url(forResource: "scanimage", withExtension: nil)?.path,
           FileManager.default.isExecutableFile(atPath: bundled) { return bundled }
        let home = FileManager.default.homeDirectoryForCurrentUser.path
        let candidates = [
            home + "/.local/sane-pieusb/bin/scanimage",
            "/opt/homebrew/bin/scanimage",
            "/usr/local/bin/scanimage",
        ]
        return candidates.first { FileManager.default.isExecutableFile(atPath: $0) } ?? candidates[0]
    }

    private let lock = NSLock()
    private var current: Process?
    private var cancelRequested = false

    private func run(_ args: [String], onStderr: ((String) -> Void)? = nil) async throws -> (status: Int32, out: String, err: String) {
        let path = Self.scanimagePath
        guard FileManager.default.isExecutableFile(atPath: path) else { throw ScanError.scanimageMissing(path) }

        let process = Process()
        process.executableURL = URL(fileURLWithPath: path)
        process.arguments = args
        let outPipe = Pipe(), errPipe = Pipe()
        process.standardOutput = outPipe
        process.standardError = errPipe

        let errBox = Box()
        errPipe.fileHandleForReading.readabilityHandler = { handle in
            let data = handle.availableData
            guard !data.isEmpty, let text = String(data: data, encoding: .utf8) else { return }
            errBox.append(text)
            onStderr?(text)
        }

        lock.withLock {
            current = process
            cancelRequested = false
        }

        return try await withCheckedThrowingContinuation { continuation in
            process.terminationHandler = { [self] p in
                errPipe.fileHandleForReading.readabilityHandler = nil
                let out = String(data: outPipe.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
                lock.lock()
                let wasCancelled = cancelRequested
                current = nil
                lock.unlock()
                if wasCancelled {
                    continuation.resume(throwing: ScanError.cancelled)
                } else {
                    continuation.resume(returning: (p.terminationStatus, out, errBox.value))
                }
            }
            do {
                try process.run()
            } catch {
                process.terminationHandler = nil
                errPipe.fileHandleForReading.readabilityHandler = nil
                continuation.resume(throwing: error)
            }
        }
    }

    func cancel() {
        lock.lock()
        cancelRequested = true
        let p = current
        lock.unlock()
        p?.interrupt() // SIGINT lets scanimage call sane_cancel and park the scanner
    }

    func listDevices() async throws -> [ScanDevice] {
        let result = try await run(["-f", "%d|%v %m (%t)%n"])
        let all: [ScanDevice] = result.out.split(separator: "\n").compactMap { line -> ScanDevice? in
            let parts = line.split(separator: "|", maxSplits: 1).map(String.init)
            guard parts.count == 2, !parts[0].isEmpty else { return nil }
            // libusb device numbers (pieusb:libusb:000:006) change between invocations on macOS,
            // so address the scanner by backend name: SANE then opens that backend's first device.
            let backend = parts[0].split(separator: ":").first.map(String.init) ?? parts[0]
            return ScanDevice(id: backend, label: parts[1])
        }
        var unique: [ScanDevice] = []
        for device in all where !unique.contains(where: { $0.id == device.id }) { unique.append(device) }
        return unique
    }

    /// Reads the scan area and maximum resolution advertised by the device.
    func geometry(of device: ScanDevice) async -> DeviceGeometry {
        var g = DeviceGeometry()
        guard let result = try? await run(["-d", device.id, "-A"]) else { return g }
        func firstMatch(_ pattern: String) -> Double? {
            guard let re = try? NSRegularExpression(pattern: pattern),
                  let m = re.firstMatch(in: result.out, range: NSRange(result.out.startIndex..., in: result.out)),
                  let r = Range(m.range(at: 1), in: result.out) else { return nil }
            return Double(result.out[r])
        }
        if let w = firstMatch(#"-x 0\.\.([0-9.]+)mm"#) { g.widthMM = w }
        if let h = firstMatch(#"-y 0\.\.([0-9.]+)mm"#) { g.heightMM = h }
        if let r = firstMatch(#"--resolution [0-9]+\.\.([0-9]+)dpi"#) { g.maxResolution = Int(r) }
        return g
    }

    /// Scans to a temporary 16-bit PNM file and returns its URL.
    /// `area` is a normalised rectangle (0...1) in raw scan coordinates, or nil for the full frame.
    func scan(device: ScanDevice, geometry: DeviceGeometry, resolution: Int, area: CGRect?,
              progress: @escaping @Sendable (Double) -> Void) async throws -> URL {
        let output = FileManager.default.temporaryDirectory
            .appendingPathComponent("filmscan-\(UUID().uuidString).pnm")
        var args = ["-d", device.id,
                    "--mode", "Color", "--depth", "16",
                    "--resolution", String(resolution),
                    "--advance=no",
                    "--format=pnm", "-p", "-o", output.path]
        if let a = area?.intersection(CGRect(x: 0, y: 0, width: 1, height: 1)), a.width > 0.02, a.height > 0.02 {
            args += ["-l", String(format: "%.3f", Double(a.minX) * geometry.widthMM),
                     "-t", String(format: "%.3f", Double(a.minY) * geometry.heightMM),
                     "-x", String(format: "%.3f", Double(a.width) * geometry.widthMM),
                     "-y", String(format: "%.3f", Double(a.height) * geometry.heightMM)]
        }

        let re = try NSRegularExpression(pattern: #"Progress: ([0-9.]+)%"#)
        let result: (status: Int32, out: String, err: String)
        do {
            result = try await run(args) { text in
                let matches = re.matches(in: text, range: NSRange(text.startIndex..., in: text))
                if let last = matches.last, let r = Range(last.range(at: 1), in: text), let value = Double(text[r]) {
                    progress(value / 100)
                }
            }
        } catch {
            try? FileManager.default.removeItem(at: output)
            throw error
        }
        guard result.status == 0 else {
            try? FileManager.default.removeItem(at: output)
            let message = result.err
                .replacingOccurrences(of: "\r", with: "\n")
                .split(separator: "\n")
                .filter { !$0.hasPrefix("Progress:") && !$0.trimmingCharacters(in: .whitespaces).isEmpty }
                .suffix(3)
                .joined(separator: "\n")
            throw ScanError.failed(message)
        }
        return output
    }
}

private final class Box: @unchecked Sendable {
    private let lock = NSLock()
    private var text = ""
    func append(_ s: String) { lock.lock(); text += s; lock.unlock() }
    var value: String { lock.lock(); defer { lock.unlock() }; return text }
}
