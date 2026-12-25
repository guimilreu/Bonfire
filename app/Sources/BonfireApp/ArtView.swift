import ImageIO
import SwiftUI

/// Game art, read from disk off the main thread.
struct ArtView: View {
    let url: URL?
    /// Longest side in pixels; thumbnail art does not need to be decoded in full.
    var maxPixel: Int?
    var alignment: Alignment = .center
    var contentMode: ContentMode = .fill

    @State private var image: CGImage?

    var body: some View {
        Color.clear
            .overlay(alignment: alignment) {
                if let image {
                    Image(decorative: image, scale: 1)
                        .resizable()
                        .aspectRatio(contentMode: contentMode)
                        .transition(.opacity)
                }
            }
            .clipped()
            .task(id: url) {
                image = nil
                guard let url else { return }
                let loaded = await ArtLoader.shared.image(at: url, maxPixel: maxPixel)
                withAnimation(.easeOut(duration: 0.25)) {
                    image = loaded
                }
            }
    }
}

actor ArtLoader {
    static let shared = ArtLoader()

    private var cache: [String: CGImage] = [:]

    func image(at url: URL, maxPixel: Int?) -> CGImage? {
        let key = "\(url.path)#\(maxPixel ?? 0)"
        if let cached = cache[key] { return cached }
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil) else { return nil }
        var options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceShouldCacheImmediately: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
        ]
        // Without a limit, the "thumbnail" comes out at the original size, already decoded.
        options[kCGImageSourceThumbnailMaxPixelSize] = maxPixel ?? 4096
        let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
        cache[key] = image
        return image
    }
}
