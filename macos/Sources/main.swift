import SwiftUI

struct FilmScanApp: App {
    var body: some Scene {
        WindowGroup("FilmScan") {
            ContentView()
        }
        .commands {
            CommandGroup(replacing: .newItem) {}
        }
    }
}

// Command-line conversion of an existing raw scan, without the interface:
//   FilmScan --convert input.pnm output.tif [color|bw|slide] [auto]
let arguments = CommandLine.arguments
if arguments.count >= 4, arguments[1] == "--convert" {
    let film: FilmType
    switch arguments.count > 4 ? arguments[4] : "color" {
    case "bw": film = .bwNegative
    case "slide": film = .slide
    default: film = .colorNegative
    }
    do {
        let raw = try loadPNM(URL(fileURLWithPath: arguments[2]))
        let region = CGRect(x: 0.05, y: 0.05, width: 0.9, height: 0.9)
        var adj = Adjustments()
        if arguments.count > 5, arguments[5] == "auto" {
            adj = autoAdjust(raw, film: film, current: adj, statsRegion: region, excludeOpaque: true)
            print(String(format: "auto: luminosité %.2f, contraste %.2f, température %.2f, teinte %.2f",
                         adj.brightness, adj.contrast, adj.temperature, adj.tint))
        }
        let rendered = render(raw, film: film, adj: adj, statsRegion: region, excludeOpaque: true)
        let output = URL(fileURLWithPath: arguments[3])
        let format: OutputFormat
        switch output.pathExtension.lowercased() {
        case "png": format = .png8
        case "jpg", "jpeg": format = .jpeg
        default: format = .tiff16
        }
        try saveImage(rendered, to: output, format: format, dpi: 300)
        print("\(rendered.width)x\(rendered.height) -> \(output.path)")
        exit(0)
    } catch {
        FileHandle.standardError.write(Data("\(error.localizedDescription)\n".utf8))
        exit(1)
    }
}

// Command-line scan through the same code path as the interface:
//   FilmScan --scan output.tif [resolution] [color|bw|slide]
if arguments.count >= 3, arguments[1] == "--scan" {
    let output = URL(fileURLWithPath: arguments[2])
    let resolution = arguments.count > 3 ? Int(arguments[3]) ?? 600 : 600
    let film: FilmType
    switch arguments.count > 4 ? arguments[4] : "color" {
    case "bw": film = .bwNegative
    case "slide": film = .slide
    default: film = .colorNegative
    }
    let done = DispatchSemaphore(value: 0)
    var code: Int32 = 0
    Task.detached {
        do {
            let service = ScannerService()
            let devices = try await service.listDevices()
            guard let device = devices.first else { throw ScanError.failed("Aucun scanner détecté.") }
            let geometry = await service.geometry(of: device)
            print("\(device.label) — \(geometry.widthMM) x \(geometry.heightMM) mm, max \(geometry.maxResolution) dpi")
            let url = try await service.scan(device: device, geometry: geometry, resolution: resolution, area: nil) { p in
                FileHandle.standardError.write(Data(String(format: "\r%3.0f %%", p * 100).utf8))
            }
            defer { try? FileManager.default.removeItem(at: url) }
            let raw = try loadPNM(url)
            let rendered = render(raw, film: film, adj: Adjustments(),
                                  statsRegion: CGRect(x: 0.05, y: 0.05, width: 0.9, height: 0.9), excludeOpaque: true)
            try saveImage(rendered, to: output, format: output.pathExtension.lowercased() == "png" ? .png8 : .tiff16, dpi: resolution)
            print("\n\(rendered.width)x\(rendered.height) -> \(output.path)")
        } catch {
            FileHandle.standardError.write(Data("\n\(error.localizedDescription)\n".utf8))
            code = 1
        }
        done.signal()
    }
    done.wait()
    exit(code)
}

FilmScanApp.main()
