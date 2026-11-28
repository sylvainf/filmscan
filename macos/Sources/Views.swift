import SwiftUI

struct ContentView: View {
    @StateObject private var model = ScanModel()

    var body: some View {
        HSplitView {
            SettingsPanel(model: model)
                .frame(minWidth: 290, idealWidth: 310, maxWidth: 360)
            VStack(spacing: 0) {
                PreviewArea(model: model)
                Divider()
                StatusBar(model: model)
            }
            .frame(minWidth: 480)
        }
        .frame(minWidth: 860, minHeight: 600)
        .onAppear { model.refreshDevices() }
    }
}

// MARK: - Settings

struct SettingsPanel: View {
    @ObservedObject var model: ScanModel

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                GroupBox("Scanner") {
                    VStack(alignment: .leading, spacing: 8) {
                        HStack {
                            Picker("Scanner", selection: $model.selectedDeviceID) {
                                if model.devices.isEmpty { Text("Aucun scanner").tag("") }
                                ForEach(model.devices) { device in
                                    Text(device.label).tag(device.id)
                                }
                            }
                            .labelsHidden()
                            Button { model.refreshDevices() } label: { Image(systemName: "arrow.clockwise") }
                                .help("Rechercher les scanners")
                        }
                        Picker("Film", selection: $model.filmType) {
                            ForEach(FilmType.allCases) { Text($0.label).tag($0) }
                        }
                        Picker("Résolution", selection: $model.resolution) {
                            ForEach(model.resolutionChoices, id: \.self) { Text("\($0) dpi").tag($0) }
                        }
                    }
                    .padding(4)
                }

                GroupBox("Image") {
                    VStack(alignment: .leading, spacing: 8) {
                        Button {
                            model.autoEnhance()
                        } label: {
                            Label("Amélioration auto", systemImage: "wand.and.stars").frame(maxWidth: .infinity)
                        }
                        .disabled(!model.hasPreview)
                        .help("Règle automatiquement luminosité, contraste et couleurs d'après l'aperçu")
                        AdjustSlider(label: "Luminosité", value: $model.adj.brightness, range: -1...1)
                        AdjustSlider(label: "Contraste", value: $model.adj.contrast, range: -1...1)
                        AdjustSlider(label: "Point noir", value: $model.adj.blackClip, range: 0...5, unit: " %")
                        AdjustSlider(label: "Point blanc", value: $model.adj.whiteClip, range: 0...5, unit: " %")
                        if model.filmType != .bwNegative {
                            AdjustSlider(label: "Température", value: $model.adj.temperature, range: -1...1)
                            AdjustSlider(label: "Teinte", value: $model.adj.tint, range: -1...1)
                        }
                        HStack {
                            Button { model.adj.rotation = (model.adj.rotation + 3) % 4 } label: {
                                Image(systemName: "rotate.left")
                            }.help("Pivoter à gauche")
                            Button { model.adj.rotation = (model.adj.rotation + 1) % 4 } label: {
                                Image(systemName: "rotate.right")
                            }.help("Pivoter à droite")
                            Toggle(isOn: $model.adj.flipH) {
                                Image(systemName: "arrow.left.and.right.righttriangle.left.righttriangle.right")
                            }
                            .toggleStyle(.button)
                            .help("Miroir horizontal (film inséré à l'envers)")
                            Spacer()
                            Button("Réinitialiser") { model.resetAdjustments() }
                        }
                    }
                    .padding(4)
                }

                GroupBox("Enregistrement") {
                    VStack(alignment: .leading, spacing: 8) {
                        Picker("Format", selection: $model.format) {
                            ForEach(OutputFormat.allCases) { Text($0.label).tag($0) }
                        }
                        HStack {
                            Text("Nom")
                            TextField("scan", text: $model.filePrefix)
                        }
                        HStack {
                            Text(model.outputFolder.path)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .lineLimit(2)
                                .truncationMode(.middle)
                            Spacer()
                            Button("Dossier…") { model.chooseOutputFolder() }
                        }
                    }
                    .padding(4)
                }

                HStack {
                    Button {
                        model.runPreview()
                    } label: {
                        Label("Aperçu", systemImage: "eye").frame(maxWidth: .infinity)
                    }
                    .controlSize(.large)
                    Button {
                        model.runScan()
                    } label: {
                        Label("Scanner", systemImage: "scanner").frame(maxWidth: .infinity)
                    }
                    .controlSize(.large)
                    .buttonStyle(.borderedProminent)
                }
                .disabled(model.busy || model.selectedDevice == nil)
            }
            .padding(12)
        }
    }
}

struct AdjustSlider: View {
    let label: String
    @Binding var value: Double
    let range: ClosedRange<Double>
    var unit: String = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(label)
                Spacer()
                Text(String(format: "%.2f", value) + unit)
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
            Slider(value: $value, in: range)
        }
    }
}

// MARK: - Preview with crop selection

struct PreviewArea: View {
    @ObservedObject var model: ScanModel
    @State private var dragStart: CGPoint?

    var body: some View {
        GeometryReader { geo in
            ZStack {
                Color(nsColor: .underPageBackgroundColor)
                if let image = model.previewImage {
                    let rect = fitted(imageSize: CGSize(width: image.width, height: image.height), in: geo.size)
                    Image(decorative: image, scale: 1)
                        .resizable()
                        .interpolation(.high)
                        .frame(width: rect.width, height: rect.height)
                        .position(x: rect.midX, y: rect.midY)
                    if let crop = model.crop {
                        CropOverlay(imageRect: rect, crop: crop)
                    }
                    Color.clear
                        .contentShape(Rectangle())
                        .gesture(cropGesture(imageRect: rect))
                        .onTapGesture(count: 2) { model.crop = nil }
                } else {
                    VStack(spacing: 8) {
                        Image(systemName: "film")
                            .font(.system(size: 48))
                            .foregroundStyle(.tertiary)
                        Text("Insérez le film puis cliquez sur Aperçu.")
                            .foregroundStyle(.secondary)
                    }
                }
            }
        }
    }

    private func fitted(imageSize: CGSize, in container: CGSize) -> CGRect {
        let margin: CGFloat = 16
        let available = CGSize(width: max(container.width - 2 * margin, 1), height: max(container.height - 2 * margin, 1))
        let scale = min(available.width / imageSize.width, available.height / imageSize.height)
        let size = CGSize(width: imageSize.width * scale, height: imageSize.height * scale)
        return CGRect(x: (container.width - size.width) / 2, y: (container.height - size.height) / 2,
                      width: size.width, height: size.height)
    }

    private func cropGesture(imageRect: CGRect) -> some Gesture {
        DragGesture(minimumDistance: 4)
            .onChanged { value in
                func normalised(_ p: CGPoint) -> CGPoint {
                    CGPoint(x: min(max((p.x - imageRect.minX) / imageRect.width, 0), 1),
                            y: min(max((p.y - imageRect.minY) / imageRect.height, 0), 1))
                }
                let a = normalised(value.startLocation), b = normalised(value.location)
                let rect = CGRect(x: min(a.x, b.x), y: min(a.y, b.y), width: abs(a.x - b.x), height: abs(a.y - b.y))
                if rect.width > 0.03 && rect.height > 0.03 { model.crop = rect }
            }
    }
}

struct CropOverlay: View {
    let imageRect: CGRect
    let crop: CGRect

    var body: some View {
        let frame = CGRect(x: imageRect.minX + crop.minX * imageRect.width,
                           y: imageRect.minY + crop.minY * imageRect.height,
                           width: crop.width * imageRect.width,
                           height: crop.height * imageRect.height)
        ZStack {
            Path { path in
                path.addRect(imageRect)
                path.addRect(frame)
            }
            .fill(Color.black.opacity(0.45), style: FillStyle(eoFill: true))
            Path { $0.addRect(frame) }
                .stroke(Color.white, style: StrokeStyle(lineWidth: 1, dash: [5, 3]))
        }
        .allowsHitTesting(false)
    }
}

// MARK: - Status bar

struct StatusBar: View {
    @ObservedObject var model: ScanModel

    var body: some View {
        HStack(spacing: 10) {
            if model.busy {
                ProgressView(value: model.progress)
                    .frame(width: 140)
                Button("Annuler") { model.cancel() }
            }
            Text(model.status)
                .lineLimit(2)
                .foregroundStyle(.secondary)
            Spacer()
            if model.crop != nil {
                Button("Effacer le cadrage") { model.crop = nil }
            }
            if model.lastSaved != nil {
                Button("Afficher dans le Finder") { model.revealLastSaved() }
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 8)
    }
}
