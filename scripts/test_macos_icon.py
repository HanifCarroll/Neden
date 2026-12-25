"""Regression checks for the macOS app bundle icon assets and Dock rendering."""
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent
MACOS_DIR = ROOT / "apps/desktop/macos"
MASTER_PNG = ROOT / "shared/branding/neden.png"
ICNS_PATH = MACOS_DIR / "Neden.icns"
CAR_PATH = MACOS_DIR / "Assets.car"
INFO_PLIST_IN = MACOS_DIR / "Info.plist.in"
CMAKE_PATH = ROOT / "apps/desktop/CMakeLists.txt"
MAIN_CPP = ROOT / "apps/desktop/app/main.cpp"


class MacosIconTests(unittest.TestCase):
    def test_bundle_metadata_declares_icns_and_asset_catalog(self):
        rendered = (
            INFO_PLIST_IN.read_text()
            .replace("${MACOSX_BUNDLE_GUI_IDENTIFIER}", "io.github.hanifcarroll.neden.qt-lab")
            .replace("${PROJECT_VERSION}", "0.2.0")
        )
        plist = plistlib.loads(rendered.encode("utf-8"))
        self.assertEqual(plist.get("CFBundleIconFile"), "Neden")
        self.assertEqual(plist.get("CFBundleIconName"), "Neden")
        self.assertTrue(ICNS_PATH.is_file() and ICNS_PATH.stat().st_size > 0)
        self.assertTrue(CAR_PATH.is_file() and CAR_PATH.stat().st_size > 0)

        cmake = CMAKE_PATH.read_text()
        self.assertIn("macos/Neden.icns macos/Assets.car", cmake)

    def test_macos_does_not_override_dock_icon_at_runtime(self):
        source = MAIN_CPP.read_text()
        pattern = re.compile(
            r"#ifndef\s+Q_OS_MACOS\b[\s\S]*?application\.setWindowIcon\([\s\S]*?#endif",
            re.MULTILINE,
        )
        self.assertRegex(
            source,
            pattern,
            "application.setWindowIcon() must stay guarded with #ifndef Q_OS_MACOS",
        )

    @unittest.skipUnless(sys.platform == "darwin", "macOS IconServices checks require Darwin")
    def test_icon_geometry_and_native_macos_rendering(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            iconset = tmp / "Neden.iconset"
            subprocess.run(
                ["/usr/bin/iconutil", "-c", "iconset", str(ICNS_PATH), "-o", str(iconset)],
                check=True,
            )
            icns_1024 = iconset / "icon_512x512@2x.png"
            self.assertTrue(icns_1024.is_file())

            app_bundle = tmp / "NedenIconCheck.app"
            (app_bundle / "Contents/Resources").mkdir(parents=True)
            (app_bundle / "Contents/MacOS").mkdir(parents=True)
            (app_bundle / "Contents/MacOS/Neden").write_text("#!/bin/sh\n")
            shutil.copy2(ICNS_PATH, app_bundle / "Contents/Resources/Neden.icns")
            shutil.copy2(CAR_PATH, app_bundle / "Contents/Resources/Assets.car")
            rendered_plist = (
                INFO_PLIST_IN.read_text()
                .replace("${MACOSX_BUNDLE_GUI_IDENTIFIER}", "io.github.hanifcarroll.neden.icon-check")
                .replace("${PROJECT_VERSION}", "0.2.0")
            )
            (app_bundle / "Contents/Info.plist").write_text(rendered_plist)

            swift_check = r"""
import AppKit
import Foundation

let masterPath = CommandLine.arguments[1]
let icns1024Path = CommandLine.arguments[2]
let appPath = CommandLine.arguments[3]

func checkBounds(_ label: String, _ imgPath: String) {
    let rep = NSBitmapImageRep(data: try! Data(contentsOf: URL(fileURLWithPath: imgPath)))!
    precondition(rep.pixelsWide == 1024 && rep.pixelsHigh == 1024, "\(label) must be 1024x1024")
    var minX = 1024, minY = 1024, maxX = -1, maxY = -1
    for y in 0..<1024 {
        for x in 0..<1024 {
            if rep.colorAt(x: x, y: y)!.alphaComponent > 0.5 {
                if x < minX { minX = x }
                if x > maxX { maxX = x }
                if y < minY { minY = y }
                if y > maxY { maxY = y }
            }
        }
    }
    precondition(
        minX == 100 && minY == 100 && maxX == 923 && maxY == 923,
        "\(label) opaque bounds (\(minX),\(minY))-(\(maxX),\(maxY)) must match Apple 824x824 grid (100,100)-(923,923)"
    )
}

checkBounds("shared/branding/neden.png", masterPath)
checkBounds("Neden.icns@1024", icns1024Path)

let icon = NSWorkspace.shared.icon(forFile: appPath)
for sz in [16, 32, 64, 128, 256, 512] {
    let rep = NSBitmapImageRep(
        bitmapDataPlanes: nil, pixelsWide: sz, pixelsHigh: sz,
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0
    )!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)!
    icon.draw(in: NSRect(x: 0, y: 0, width: sz, height: sz))
    NSGraphicsContext.restoreGraphicsState()
    let sx = Int(Double(sz) * 0.14)
    let sy = sz / 2
    let c = rep.colorAt(x: sx, y: sy)!
    precondition(
        c.blueComponent > 0.7 && c.redComponent < 0.3,
        "Rendered icon at \(sz)px rim (\(sx),\(sy)) is not Neden blue: r=\(c.redComponent) g=\(c.greenComponent) b=\(c.blueComponent)"
    )
}
"""
            subprocess.run(
                ["/usr/bin/swift", "-", str(MASTER_PNG), str(icns_1024), str(app_bundle)],
                input=swift_check,
                text=True,
                check=True,
            )


if __name__ == "__main__":
    unittest.main()
