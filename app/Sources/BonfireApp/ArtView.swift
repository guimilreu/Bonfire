import ImageIO
import SwiftUI

/// Game art, read from disk off the main thread.
struct ArtView: View {
    let url: URL?
    /// Longest side in pixels: art is decoded at the size it is shown.
    let maxPixel: Int

    @State private var image: CGImage?

    var body: some View {
        Color.clear
            .overlay {
                if let image {
                    Image(decorative: image, scale: 1)
                        // The small icons of old games are drawn pixel by pixel, and blur when they grow.
                        .interpolation(image.width < 64 ? .none : .high)
                        .resizable()
                        .aspectRatio(contentMode: .fill)
                        .transition(.opacity)
                }
            }
            .clipped()
            .task(id: url) {
                guard let url else {
                    image = nil
                    return
                }
                if let ready = ArtLoader.cached(url, maxPixel: maxPixel) {
                    image = ready
                    return
                }
                image = nil
                let loaded = await ArtLoader.load(url, maxPixel: maxPixel)
                guard !Task.isCancelled else { return }
                withAnimation(.easeOut(duration: 0.2)) { image = loaded }
            }
    }
}

enum ArtLoader {
    /// NSCache is safe to use from any thread, and gives memory back when a game needs it.
    private nonisolated(unsafe) static let cache: NSCache<NSString, CGImage> = {
        let cache = NSCache<NSString, CGImage>()
        cache.totalCostLimit = 96 << 20
        return cache
    }()

    private static func key(_ url: URL, _ maxPixel: Int) -> NSString { "\(url.path)#\(maxPixel)" as NSString }

    static func cached(_ url: URL, maxPixel: Int) -> CGImage? {
        cache.object(forKey: key(url, maxPixel))
    }

    @concurrent static func load(_ url: URL, maxPixel: Int) async -> CGImage? {
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceShouldCacheImmediately: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: maxPixel,
        ]
        guard !Task.isCancelled, let source = CGImageSourceCreateWithURL(url as CFURL, nil),
            let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
        else { return nil }
        cache.setObject(image, forKey: key(url, maxPixel), cost: image.bytesPerRow * image.height)
        return image
    }
}
