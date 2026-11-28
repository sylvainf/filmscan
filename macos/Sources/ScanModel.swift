import SwiftUI
import AppKit

@MainActor
final class ScanModel: ObservableObject {
    // Scanner
    @Published var devices: [ScanDevice] = []
    @Published var selectedDeviceID: String = ""
    @Published var geometry = DeviceGeometry()

    // Scan settings
    @Published var filmType: FilmType = .colorNegative { didSet { renderPreview() } }
    @Published var resolution: Int = 1800
    @Published var format: OutputFormat = .tiff16
    @Published var outputFolder: URL
    @Published var filePrefix: String = "scan"

    // Image adjustments
    @Published var adj = Adjustments() { didSet { if adj != oldValue { adjustmentsChanged(from: oldValue) } } }

    // Preview state
    @Published var previewImage: CGImage?
    @Published var crop: CGRect?   // normalised, in displayed-image coordinates
    { didSet { if crop != oldValue { renderPreview() } } }

    // Activity
    @Published var busy = false
    @Published var progress: Double = 0
    @Published var status = "Prêt."
    @Published var lastSaved: URL?

    static let previewResolution = 600
    private let service = ScannerService()
    private var previewRaw: RawImage?
    private var renderGeneration = 0

    init() {
        let pictures = FileManager.default.urls(for: .picturesDirectory, in: .userDomainMask).first
            ?? FileManager.default.homeDirectoryForCurrentUser
        if let saved = UserDefaults.standard.string(forKey: "outputFolder") {
            outputFolder = URL(fileURLWithPath: saved)
        } else {
            outputFolder = pictures.appendingPathComponent("FilmScan")
        }
    }

    var selectedDevice: ScanDevice? { devices.first { $0.id == selectedDeviceID } }

    var resolutionChoices: [Int] {
        [300, 600, 900, 1200, 1800, 2400, 3600, 7200].filter { $0 <= geometry.maxResolution }
    }

    // MARK: Devices

    func refreshDevices() {
        guard !busy else { return }
        busy = true
        status = "Recherche des scanners…"
        Task {
            defer { busy = false }
            do {
                let found = try await service.listDevices()
                devices = found
                if !found.contains(where: { $0.id == selectedDeviceID }) {
                    selectedDeviceID = found.first?.id ?? ""
                }
                if let device = selectedDevice {
                    geometry = await service.geometry(of: device)
                    if !resolutionChoices.contains(resolution) { resolution = resolutionChoices.last ?? 300 }
                    status = "Scanner prêt : \(device.label)"
                } else {
                    status = "Aucun scanner détecté. Vérifiez le branchement et l'alimentation."
                }
            } catch {
                status = error.localizedDescription
            }
        }
    }

    // MARK: Preview

    func runPreview() {
        guard let device = selectedDevice, !busy else { return }
        busy = true
        progress = 0
        status = "Aperçu en cours…"
        Task {
            defer { busy = false }
            do {
                let url = try await service.scan(device: device, geometry: geometry,
                                                 resolution: Self.previewResolution, area: nil) { [weak self] p in
                    Task { @MainActor in self?.progress = p }
                }
                defer { try? FileManager.default.removeItem(at: url) }
                let raw = try await Task.detached { try loadPNM(url) }.value
                previewRaw = raw
                crop = nil
                renderPreview()
                status = "Aperçu terminé. Tracez un cadre sur l'image pour recadrer, puis lancez le scan."
            } catch {
                status = error.localizedDescription
            }
        }
    }

    private func adjustmentsChanged(from old: Adjustments) {
        if old.rotation != adj.rotation || old.flipH != adj.flipH {
            crop = nil // the crop was drawn for the previous orientation
        }
        renderPreview()
    }

    /// Area used to measure film base and density on a full-frame image: skip the holder edges.
    nonisolated private static let defaultStatsInset = CGRect(x: 0.05, y: 0.05, width: 0.9, height: 0.9)

    private var rawCrop: CGRect? {
        crop.map { displayRectToRaw($0, rotation: adj.rotation, flipH: adj.flipH) }
    }

    func renderPreview() {
        guard let raw = previewRaw else { return }
        renderGeneration += 1
        let generation = renderGeneration
        let film = filmType, adj = adj
        let cropped = rawCrop
        let region = cropped ?? Self.defaultStatsInset
        Task.detached(priority: .userInitiated) {
            let rendered = render(raw, film: film, adj: adj, statsRegion: region, excludeOpaque: cropped == nil)
            let image = try? makeCGImage(rendered)
            await MainActor.run {
                guard generation == self.renderGeneration else { return }
                self.previewImage = image
            }
        }
    }

    // MARK: Final scan

    func runScan() {
        guard let device = selectedDevice, !busy else { return }
        busy = true
        progress = 0
        status = "Scan à \(resolution) dpi en cours…"
        let film = filmType, adj = adj, format = format, dpi = resolution
        let area = rawCrop
        let folder = outputFolder, prefix = filePrefix.isEmpty ? "scan" : filePrefix
        Task {
            defer { busy = false }
            do {
                let url = try await service.scan(device: device, geometry: geometry,
                                                 resolution: dpi, area: area) { [weak self] p in
                    Task { @MainActor in self?.progress = p }
                }
                defer { try? FileManager.default.removeItem(at: url) }
                status = "Traitement de l'image…"
                let saved = try await Task.detached { () -> URL in
                    let raw = try loadPNM(url)
                    // A cropped scan is measured as a whole; a full frame skips the holder edges.
                    let region: CGRect? = area == nil ? Self.defaultStatsInset : nil
                    let rendered = render(raw, film: film, adj: adj, statsRegion: region, excludeOpaque: area == nil)
                    try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                    let destination = Self.nextFileURL(in: folder, prefix: prefix, ext: format.fileExtension)
                    try saveImage(rendered, to: destination, format: format, dpi: dpi)
                    return destination
                }.value
                lastSaved = saved
                status = "Enregistré : \(saved.lastPathComponent)"
            } catch {
                status = error.localizedDescription
            }
        }
    }

    func cancel() {
        service.cancel()
        status = "Annulation…"
    }

    nonisolated static func nextFileURL(in folder: URL, prefix: String, ext: String) -> URL {
        var index = 1
        while true {
            let candidate = folder.appendingPathComponent(String(format: "%@_%04d.%@", prefix, index, ext))
            if !FileManager.default.fileExists(atPath: candidate.path) { return candidate }
            index += 1
        }
    }

    // MARK: Misc

    func chooseOutputFolder() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.canCreateDirectories = true
        panel.directoryURL = outputFolder
        panel.prompt = "Choisir"
        if panel.runModal() == .OK, let url = panel.url {
            outputFolder = url
            UserDefaults.standard.set(url.path, forKey: "outputFolder")
        }
    }

    func revealLastSaved() {
        if let url = lastSaved { NSWorkspace.shared.activateFileViewerSelecting([url]) }
    }

    /// Analyses the preview and sets brightness, contrast and colour balance automatically.
    func autoEnhance() {
        guard let raw = previewRaw else {
            status = "Faites d'abord un aperçu."
            return
        }
        let film = filmType, current = adj
        let cropped = rawCrop
        let region = cropped ?? Self.defaultStatsInset
        Task.detached(priority: .userInitiated) {
            let proposed = autoAdjust(raw, film: film, current: current,
                                      statsRegion: region, excludeOpaque: cropped == nil)
            await MainActor.run {
                self.adj = proposed
                self.status = "Amélioration automatique appliquée."
            }
        }
    }

    var hasPreview: Bool { previewImage != nil }

    func resetAdjustments() {
        let rotation = adj.rotation, flip = adj.flipH
        var fresh = Adjustments()
        fresh.rotation = rotation
        fresh.flipH = flip
        adj = fresh
    }
}
