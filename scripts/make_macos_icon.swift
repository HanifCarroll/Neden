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

func clamp01(_ x: Double) -> Double {
    min(1.0, max(0.0, x))
}

func ramp(_ val: Double, _ a: Double, _ b: Double) -> Double {
    if val <= a { return 0.0 }
    if val >= b { return 1.0 }
    return 0.5 - 0.5 * cos(Double.pi * (val - a) / (b - a))
}

func polyBasis(_ x: Double, _ y: Double) -> [Double] {
    let u = (x - 512.0) / 412.0
    let v = (y - 512.0) / 412.0
    return [1.0, u, v, u * u, u * v, v * v, u * u * v, v * v * v]
}

func solveLinearSystem(_ aInput: [[Double]], _ bInput: [Double]) -> [Double] {
    let n = bInput.count
    var a = aInput
    var b = bInput
    for col in 0..<n {
        var pivotRow = col
        var maxAbs = abs(a[col][col])
        for row in (col + 1)..<n {
            let val = abs(a[row][col])
            if val > maxAbs {
                maxAbs = val
                pivotRow = row
            }
        }
        guard maxAbs >= 1e-12 else {
            fputs("Singular gradient fit matrix (pivot \(maxAbs) at column \(col)).\n", stderr)
            exit(1)
        }
        if pivotRow != col {
            a.swapAt(col, pivotRow)
            b.swapAt(col, pivotRow)
        }
        let pivot = a[col][col]
        for row in (col + 1)..<n {
            let factor = a[row][col] / pivot
            for j in col..<n {
                a[row][j] -= factor * a[col][j]
            }
            b[row] -= factor * b[col]
        }
    }
    var x = Array(repeating: 0.0, count: n)
    for row in stride(from: n - 1, through: 0, by: -1) {
        var sum = b[row]
        for col in (row + 1)..<n {
            sum -= a[row][col] * x[col]
        }
        x[row] = sum / a[row][row]
    }
    return x
}

func renderRGBA(_ image: CGImage, size: Int, srgb: CGColorSpace) -> [UInt8] {
    var buffer = [UInt8](repeating: 0, count: size * size * 4)
    buffer.withUnsafeMutableBytes { ptr in
        let ctx = CGContext(
            data: ptr.baseAddress, width: size, height: size, bitsPerComponent: 8, bytesPerRow: size * 4,
            space: srgb, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        )!
        ctx.interpolationQuality = .high
        ctx.draw(image, in: CGRect(x: 0, y: 0, width: size, height: size))
    }
    return buffer
}

func makeImage(from buffer: inout [UInt8], size: Int, srgb: CGColorSpace, alphaInfo: CGImageAlphaInfo) -> CGImage {
    buffer.withUnsafeMutableBytes { ptr in
        let ctx = CGContext(
            data: ptr.baseAddress, width: size, height: size, bitsPerComponent: 8, bytesPerRow: size * 4,
            space: srgb, bitmapInfo: alphaInfo.rawValue
        )!
        return ctx.makeImage()!
    }
}

func unpremultipliedRGB(_ buf: [UInt8], offset: Int) -> (r: Double, g: Double, b: Double, a: Double) {
    let a = Double(buf[offset + 3]) / 255.0
    if a <= 0.0 {
        return (0.0, 0.0, 0.0, 0.0)
    }
    return (
        clamp01((Double(buf[offset]) / 255.0) / a),
        clamp01((Double(buf[offset + 1]) / 255.0) / a),
        clamp01((Double(buf[offset + 2]) / 255.0) / a),
        a
    )
}

func sampleBilinear(_ buf: [UInt8], size: Int, x: Double, y: Double) -> (r: Double, g: Double, b: Double) {
    let cx = min(Double(size - 1), max(0.0, x))
    let cy = min(Double(size - 1), max(0.0, y))
    let x0 = Int(floor(cx))
    let y0 = Int(floor(cy))
    let x1 = min(size - 1, x0 + 1)
    let y1 = min(size - 1, y0 + 1)
    let fx = cx - Double(x0)
    let fy = cy - Double(y0)
    let c00 = unpremultipliedRGB(buf, offset: (y0 * size + x0) * 4)
    let c10 = unpremultipliedRGB(buf, offset: (y0 * size + x1) * 4)
    let c01 = unpremultipliedRGB(buf, offset: (y1 * size + x0) * 4)
    let c11 = unpremultipliedRGB(buf, offset: (y1 * size + x1) * 4)
    let w00 = (1.0 - fx) * (1.0 - fy)
    let w10 = fx * (1.0 - fy)
    let w01 = (1.0 - fx) * fy
    let w11 = fx * fy
    return (
        clamp01(c00.r * w00 + c10.r * w10 + c01.r * w01 + c11.r * w11),
        clamp01(c00.g * w00 + c10.g * w10 + c01.g * w01 + c11.g * w11),
        clamp01(c00.b * w00 + c10.b * w10 + c01.b * w01 + c11.b * w11)
    )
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

let size = 1024
let srcBuf = renderRGBA(master1024, size: size, srgb: srgb)

// Snap near-opaque interior alpha (>= 245) to 255 for the legacy ICNS tile while keeping edges intact.
var icnsBuf = srcBuf
for i in stride(from: 0, to: icnsBuf.count, by: 4) {
    let a = icnsBuf[i + 3]
    if a >= 245 && a < 255 {
        let scale = 255.0 / Double(a)
        icnsBuf[i] = UInt8(min(255.0, (Double(icnsBuf[i]) * scale).rounded()))
        icnsBuf[i + 1] = UInt8(min(255.0, (Double(icnsBuf[i + 1]) * scale).rounded()))
        icnsBuf[i + 2] = UInt8(min(255.0, (Double(icnsBuf[i + 2]) * scale).rounded()))
        icnsBuf[i + 3] = 255
    }
}
let icnsMaster1024 = makeImage(from: &icnsBuf, size: size, srgb: srgb, alphaInfo: .premultipliedLast)
let icnsCroppedTile = icnsMaster1024.cropping(to: CGRect(x: 100, y: 100, width: 824, height: 824))!

// Fit an 8-term 2D polynomial to the pure-blue interior of master1024 for a full-bleed Assets.car layer.
let terms = 8
var ata = Array(repeating: Array(repeating: 0.0, count: terms), count: terms)
var atbR = Array(repeating: 0.0, count: terms)
var atbG = Array(repeating: 0.0, count: terms)
var atbB = Array(repeating: 0.0, count: terms)
var sampleCount = 0

for y in stride(from: 125, through: 898, by: 4) {
    for x in stride(from: 125, through: 898, by: 4) {
        if abs(x - 512) > 220 && abs(y - 512) > 220 { continue }
        if x >= 235 && x <= 800 && y >= 280 && y <= 790 { continue }
        let offset = (y * size + x) * 4
        if srcBuf[offset + 3] < 250 { continue }
        let c = unpremultipliedRGB(srcBuf, offset: offset)
        let p = polyBasis(Double(x), Double(y))
        for i in 0..<terms {
            for j in 0..<terms {
                ata[i][j] += p[i] * p[j]
            }
            atbR[i] += p[i] * c.r
            atbG[i] += p[i] * c.g
            atbB[i] += p[i] * c.b
        }
        sampleCount += 1
    }
}

guard sampleCount >= terms else {
    fputs("Insufficient interior samples (\(sampleCount)) for gradient fit.\n", stderr)
    exit(1)
}

let coeffR = solveLinearSystem(ata, atbR)
let coeffG = solveLinearSystem(ata, atbG)
let coeffB = solveLinearSystem(ata, atbB)

func evalPoly(_ x: Double, _ y: Double) -> (r: Double, g: Double, b: Double) {
    let p = polyBasis(x, y)
    var r = 0.0, g = 0.0, b = 0.0
    for i in 0..<terms {
        r += coeffR[i] * p[i]
        g += coeffG[i] * p[i]
        b += coeffB[i] * p[i]
    }
    return (clamp01(r), clamp01(g), clamp01(b))
}

var fullBleedBuf = [UInt8](repeating: 255, count: size * size * 4)
let tileScale = 824.0 / 1024.0
for y in 0..<size {
    for x in 0..<size {
        let sx = 512.0 + (Double(x) - 512.0) * tileScale
        let sy = 512.0 + (Double(y) - 512.0) * tileScale
        let bg = evalPoly(sx, sy)
        let fx = ramp(sx, 185.0, 235.0) * (1.0 - ramp(sx, 795.0, 845.0))
        let fy = ramp(sy, 185.0, 255.0) * (1.0 - ramp(sy, 785.0, 845.0))
        let w = fx * fy
        var r = bg.r, g = bg.g, b = bg.b
        if w > 0.0 {
            let src = sampleBilinear(srcBuf, size: size, x: sx, y: sy)
            r = bg.r * (1.0 - w) + src.r * w
            g = bg.g * (1.0 - w) + src.g * w
            b = bg.b * (1.0 - w) + src.b * w
        }
        let offset = (y * size + x) * 4
        fullBleedBuf[offset] = UInt8((clamp01(r) * 255.0).rounded())
        fullBleedBuf[offset + 1] = UInt8((clamp01(g) * 255.0).rounded())
        fullBleedBuf[offset + 2] = UInt8((clamp01(b) * 255.0).rounded())
        fullBleedBuf[offset + 3] = 255
    }
}
let fullBleedImage = makeImage(from: &fullBleedBuf, size: size, srgb: srgb, alphaInfo: .noneSkipLast)

let fm = FileManager.default
let tempRoot = fm.temporaryDirectory.appendingPathComponent("neden-icon-\(UUID().uuidString)", isDirectory: true)
try fm.createDirectory(at: tempRoot, withIntermediateDirectories: true)
defer { try? fm.removeItem(at: tempRoot) }

let iconsetDir = tempRoot.appendingPathComponent("Neden.iconset", isDirectory: true)
let iconBundleDir = tempRoot.appendingPathComponent("Neden.icon", isDirectory: true)
let iconAssetsDir = iconBundleDir.appendingPathComponent("Assets", isDirectory: true)
let actoolOutDir = tempRoot.appendingPathComponent("actool-out", isDirectory: true)
for dir in [iconsetDir, iconAssetsDir, actoolOutDir] {
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
}

for pt in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let px = pt * scale
        let ctx = CGContext(data: nil, width: px, height: px, bitsPerComponent: 8, bytesPerRow: 0,
                            space: srgb, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        ctx.interpolationQuality = .high
        if px == 16 {
            // Keep 1px margin at 16px so macOS IconServices renders the tile natively at 16pt.
            ctx.draw(icnsCroppedTile, in: CGRect(x: 1, y: 1, width: 14, height: 14))
        } else {
            ctx.draw(icnsMaster1024, in: CGRect(x: 0, y: 0, width: px, height: px))
        }
        let img = ctx.makeImage()!
        let suffix = scale == 2 ? "@2x" : ""
        let filename = "icon_\(pt)x\(pt)\(suffix).png"
        try writePNG(img, to: iconsetDir.appendingPathComponent(filename))
    }
}

try writePNG(fullBleedImage, to: iconAssetsDir.appendingPathComponent("neden.png"))
let topStop = evalPoly(512.0, 100.0)
let bottomStop = evalPoly(512.0, 923.0)
func formatSRGB(_ c: (r: Double, g: Double, b: Double)) -> String {
    String(format: "srgb:%.5f,%.5f,%.5f,1.00000", c.r, c.g, c.b)
}
let iconSpec: [String: Any] = [
    "fill": ["linear-gradient": [formatSRGB(topStop), formatSRGB(bottomStop)]],
    "groups": [["layers": [["image-name": "neden.png", "name": "Neden"]]]],
    "supported-platforms": ["squares": ["macOS"]]
]
try JSONSerialization.data(withJSONObject: iconSpec, options: [.prettyPrinted, .sortedKeys])
    .write(to: iconBundleDir.appendingPathComponent("icon.json"))

// Stage both generated assets in tempRoot before touching any tracked output.
let stagedIcns = tempRoot.appendingPathComponent("Neden.icns")
try runTool("/usr/bin/iconutil", ["-c", "icns", iconsetDir.path, "-o", stagedIcns.path])

let partialPlist = actoolOutDir.appendingPathComponent("partial.plist")
try runTool("/usr/bin/xcrun", [
    "actool", iconBundleDir.path,
    "--compile", actoolOutDir.path,
    "--platform", "macosx",
    "--minimum-deployment-target", "13.0",
    "--optimization", "space",
    "--app-icon", "Neden",
    "--output-partial-info-plist", partialPlist.path
])
let stagedCar = actoolOutDir.appendingPathComponent("Assets.car")
let carAttrs = try? fm.attributesOfItem(atPath: stagedCar.path)
guard let carSize = carAttrs?[.size] as? NSNumber, carSize.intValue > 0 else {
    fputs("actool did not produce a non-empty Assets.car at \(stagedCar.path)\n", stderr)
    exit(1)
}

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
print("Generated \(icnsOut.path) and \(carOut.path) (\(sampleCount) gradient samples)")
