import AppKit
import CoreGraphics
import Foundation

// Generate Neden's macOS icon assets (Neden.icns + Assets.car) from the 1024x1024 master PNG.
// Requires full Xcode (xcrun actool) for Assets.car compilation; ordinary builds use the committed outputs.
// Usage:
//   swift scripts/make_macos_icon.swift [--normalize-master] [master.png] [macos-output-dir]
var normalizeMaster = false
var positional: [String] = []
for arg in CommandLine.arguments.dropFirst() {
    if arg == "--normalize-master" {
        normalizeMaster = true
    } else {
        positional.append(arg)
    }
}

let scriptURL = URL(fileURLWithPath: CommandLine.arguments[0]).standardizedFileURL
let repoRoot = scriptURL.deletingLastPathComponent().deletingLastPathComponent()
let masterURL = positional.count >= 1
    ? URL(fileURLWithPath: positional[0]).standardizedFileURL
    : repoRoot.appendingPathComponent("shared/branding/neden.png")
let outputDir = positional.count >= 2
    ? URL(fileURLWithPath: positional[1], isDirectory: true).standardizedFileURL
    : repoRoot.appendingPathComponent("apps/desktop/macos", isDirectory: true)

let masterData = try Data(contentsOf: masterURL)
guard let srcRep = NSBitmapImageRep(data: masterData), let srcCG = srcRep.cgImage else {
    fputs("Failed to read PNG master: \(masterURL.path)\n", stderr)
    exit(1)
}

func alphaBounds(of rep: NSBitmapImageRep, threshold: CGFloat = 0.5) -> (minX: Int, minY: Int, maxX: Int, maxY: Int) {
    let w = rep.pixelsWide
    let h = rep.pixelsHigh
    var minX = w, minY = h, maxX = -1, maxY = -1
    for y in 0..<h {
        for x in 0..<w {
            if let c = rep.colorAt(x: x, y: y), c.alphaComponent > threshold {
                if x < minX { minX = x }
                if x > maxX { maxX = x }
                if y < minY { minY = y }
                if y > maxY { maxY = y }
            }
        }
    }
    return (minX, minY, maxX, maxY)
}

func writePNG(_ image: CGImage, to url: URL) throws {
    let rep = NSBitmapImageRep(cgImage: image)
    guard let data = rep.representation(using: .png, properties: [:]) else {
        throw NSError(domain: "make_macos_icon", code: 2, userInfo: [NSLocalizedDescriptionKey: "Failed to encode PNG"])
    }
    try data.write(to: url)
}

func runTool(_ executable: String, _ arguments: [String]) throws {
    let process = Process()
    process.executableURL = URL(fileURLWithPath: executable)
    process.arguments = arguments
    try process.run()
    process.waitUntilExit()
    if process.terminationStatus != 0 {
        throw NSError(domain: "make_macos_icon", code: Int(process.terminationStatus),
                      userInfo: [NSLocalizedDescriptionKey: "\(executable) exited with \(process.terminationStatus)"])
    }
}

func replaceFile(at destination: URL, with source: URL, fm: FileManager) throws {
    let stagedCopy = destination.deletingLastPathComponent()
        .appendingPathComponent(".\(destination.lastPathComponent).tmp-\(UUID().uuidString)")
    try fm.copyItem(at: source, to: stagedCopy)
    do {
        _ = try fm.replaceItemAt(destination, withItemAt: stagedCopy)
    } catch {
        try? fm.removeItem(at: stagedCopy)
        throw error
    }
}

let bounds = alphaBounds(of: srcRep)
guard bounds.maxX >= bounds.minX && bounds.maxY >= bounds.minY else {
    fputs("Master PNG contains no opaque pixels: \(masterURL.path)\n", stderr)
    exit(1)
}

let srgb = CGColorSpace(name: CGColorSpace.sRGB)!
let cropRect = CGRect(x: bounds.minX, y: bounds.minY,
                      width: bounds.maxX - bounds.minX + 1,
                      height: bounds.maxY - bounds.minY + 1)
guard let croppedTile = srcCG.cropping(to: cropRect) else {
    fputs("Failed to crop icon tile from master PNG.\n", stderr)
    exit(1)
}

// Apple macOS HIG app icon grid: 824x824 squircle centered inside 1024x1024 (100px margin).
let alreadyNormalized = srcRep.pixelsWide == 1024 && srcRep.pixelsHigh == 1024
    && bounds.minX == 100 && bounds.minY == 100 && bounds.maxX == 923 && bounds.maxY == 923

let master1024: CGImage
if alreadyNormalized {
    master1024 = srcCG
} else {
    let ctx = CGContext(data: nil, width: 1024, height: 1024, bitsPerComponent: 8, bytesPerRow: 0,
                        space: srgb, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    ctx.interpolationQuality = .high
    ctx.draw(croppedTile, in: CGRect(x: 100, y: 100, width: 824, height: 824))
    master1024 = ctx.makeImage()!
}

let fm = FileManager.default
let tempRoot = fm.temporaryDirectory.appendingPathComponent("neden-icon-\(UUID().uuidString)", isDirectory: true)
try fm.createDirectory(at: tempRoot, withIntermediateDirectories: true)
defer { try? fm.removeItem(at: tempRoot) }

let iconsetDir = tempRoot.appendingPathComponent("Neden.iconset", isDirectory: true)
let xcassetsDir = tempRoot.appendingPathComponent("Neden.xcassets", isDirectory: true)
let appiconsetDir = xcassetsDir.appendingPathComponent("Neden.appiconset", isDirectory: true)
let actoolOutDir = tempRoot.appendingPathComponent("actool-out", isDirectory: true)
for dir in [iconsetDir, appiconsetDir, actoolOutDir] {
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
}

var catalogImages: [[String: String]] = []
for pt in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let px = pt * scale
        let ctx = CGContext(data: nil, width: px, height: px, bitsPerComponent: 8, bytesPerRow: 0,
                            space: srgb, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        ctx.interpolationQuality = .high
        if px == 16 {
            // Keep 1px margin at 16px so macOS IconServices renders the tile natively at 16pt.
            ctx.draw(croppedTile, in: CGRect(x: 1, y: 1, width: 14, height: 14))
        } else {
            ctx.draw(master1024, in: CGRect(x: 0, y: 0, width: px, height: px))
        }
        let img = ctx.makeImage()!
        let suffix = scale == 2 ? "@2x" : ""
        let filename = "icon_\(pt)x\(pt)\(suffix).png"
        try writePNG(img, to: iconsetDir.appendingPathComponent(filename))
        try writePNG(img, to: appiconsetDir.appendingPathComponent(filename))
        catalogImages.append([
            "filename": filename,
            "idiom": "mac",
            "scale": "\(scale)x",
            "size": "\(pt)x\(pt)"
        ])
    }
}

let rootCatalog: [String: Any] = ["info": ["author": "xcode", "version": 1]]
let iconCatalog: [String: Any] = ["images": catalogImages, "info": ["author": "xcode", "version": 1]]
try JSONSerialization.data(withJSONObject: rootCatalog, options: [.prettyPrinted, .sortedKeys])
    .write(to: xcassetsDir.appendingPathComponent("Contents.json"))
try JSONSerialization.data(withJSONObject: iconCatalog, options: [.prettyPrinted, .sortedKeys])
    .write(to: appiconsetDir.appendingPathComponent("Contents.json"))

// Stage both generated assets in tempRoot before touching any tracked output.
let stagedIcns = tempRoot.appendingPathComponent("Neden.icns")
try runTool("/usr/bin/iconutil", ["-c", "icns", iconsetDir.path, "-o", stagedIcns.path])

let partialPlist = actoolOutDir.appendingPathComponent("partial.plist")
try runTool("/usr/bin/xcrun", [
    "actool", xcassetsDir.path,
    "--compile", actoolOutDir.path,
    "--platform", "macosx",
    "--minimum-deployment-target", "13.0",
    "--optimization", "space",
    "--app-icon", "Neden",
    "--output-partial-info-plist", partialPlist.path
])
let stagedCar = actoolOutDir.appendingPathComponent("Assets.car")

try fm.createDirectory(at: outputDir, withIntermediateDirectories: true)
if normalizeMaster && !alreadyNormalized {
    let stagedMaster = tempRoot.appendingPathComponent("master.png")
    try writePNG(master1024, to: stagedMaster)
    try replaceFile(at: masterURL, with: stagedMaster, fm: fm)
}
let icnsOut = outputDir.appendingPathComponent("Neden.icns")
let carOut = outputDir.appendingPathComponent("Assets.car")
try replaceFile(at: icnsOut, with: stagedIcns, fm: fm)
try replaceFile(at: carOut, with: stagedCar, fm: fm)
print("Generated \(icnsOut.path) and \(carOut.path)")
