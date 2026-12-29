"""Regression checks for the macOS app bundle icon assets and Dock rendering."""
from __future__ import annotations

import json
from pathlib import Path
import platform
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

_IF_DIRECTIVE = re.compile(r"^\s*#\s*(if|ifdef|ifndef)\b(.*)$")
_ELIF_DIRECTIVE = re.compile(r"^\s*#\s*elif\b(.*)$")
_ELSE_DIRECTIVE = re.compile(r"^\s*#\s*else\b")
_ENDIF_DIRECTIVE = re.compile(r"^\s*#\s*endif\b")
_NOT_MACOS_EXPR = re.compile(r"!\s*defined\s*\(?\s*Q_OS_MACOS\s*\)?")


def _excludes_macos(kind: str, expr: str) -> bool:
    expr = expr.strip()
    if kind == "ifndef":
        return expr.split()[0] == "Q_OS_MACOS" if expr else False
    if kind == "if":
        return bool(_NOT_MACOS_EXPR.fullmatch(expr))
    return False


def _is_macos_only(kind: str, expr: str) -> bool:
    expr = expr.strip()
    if kind == "ifdef":
        return expr.split()[0] == "Q_OS_MACOS" if expr else False
    if kind == "if":
        return bool(re.fullmatch(r"defined\s*\(?\s*Q_OS_MACOS\s*\)?", expr))
    return False


def verify_set_window_icon_excludes_macos(source: str) -> None:
    """Assert every setWindowIcon() call is guarded out on macOS without spanning directives."""
    # Each stack frame records (excludes_macos_in_current_branch, opening_was_macos_only)
    stack: list[tuple[bool, bool]] = []
    calls_found = 0
    for line_no, line in enumerate(source.splitlines(), start=1):
        code = line.split("//", 1)[0]
        if m := _IF_DIRECTIVE.match(code):
            kind, expr = m.group(1), m.group(2)
            stack.append((_excludes_macos(kind, expr), _is_macos_only(kind, expr)))
            continue
        if m := _ELIF_DIRECTIVE.match(code):
            if not stack:
                raise AssertionError(f"Unmatched #elif at line {line_no}")
            _, was_macos_only = stack.pop()
            stack.append((_excludes_macos("if", m.group(1)), was_macos_only))
            continue
        if _ELSE_DIRECTIVE.match(code):
            if not stack:
                raise AssertionError(f"Unmatched #else at line {line_no}")
            _, was_macos_only = stack.pop()
            stack.append((was_macos_only, False))
            continue
        if _ENDIF_DIRECTIVE.match(code):
            if not stack:
                raise AssertionError(f"Unmatched #endif at line {line_no}")
            stack.pop()
            continue

        if "setWindowIcon(" in code:
            calls_found += 1
            if not any(excludes for excludes, _ in stack):
                raise AssertionError(
                    f"setWindowIcon() at line {line_no} is not enclosed in an active #ifndef Q_OS_MACOS guard"
                )

    if calls_found == 0:
        raise AssertionError("Expected a non-macOS setWindowIcon() call in main.cpp")


def verify_asset_catalog_icon_stack(
    car_path: Path,
    *,
    is_darwin: bool | None = None,
    mac_version: str | None = None,
    assetutil_json: str | None = None,
) -> None:
    """Assert Assets.car includes the Icon Composer stack and appropriate host assetutil entries."""
    if b"Neden.iconstack" not in car_path.read_bytes():
        raise AssertionError("Assets.car must contain the compiled Neden.iconstack payload")

    on_darwin = sys.platform == "darwin" if is_darwin is None else is_darwin
    if not on_darwin:
        return

    version_str = platform.mac_ver()[0] if mac_version is None else mac_version
    major = int(version_str.split(".", 1)[0]) if version_str else 0
    raw = (
        subprocess.check_output(["/usr/bin/assetutil", "--info", str(car_path)], text=True)
        if assetutil_json is None
        else assetutil_json
    )
    info = json.loads(raw)
    if major >= 26:
        if not any(
            entry.get("AssetType") == "IconImageStack" and entry.get("Name") == "Neden"
            for entry in info
        ):
            raise AssertionError(
                "Assets.car must include a native IconImageStack named Neden for macOS 26/27"
            )
    else:
        if not any(
            entry.get("AssetType") in ("MultiSized Image", "Icon Image") and entry.get("Name") == "Neden"
            for entry in info
        ):
            raise AssertionError(
                "Assets.car must include macOS 13+ fallback icon entries named Neden"
            )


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

        verify_asset_catalog_icon_stack(CAR_PATH)

        cmake = CMAKE_PATH.read_text()
        self.assertIn("target_sources(NedenQt PRIVATE macos/Neden.icns macos/Assets.car)", cmake)
        self.assertIn(
            "set_source_files_properties(macos/Neden.icns macos/Assets.car PROPERTIES MACOSX_PACKAGE_LOCATION Resources)",
            cmake,
        )

    def test_asset_catalog_icon_stack_checker_handles_macos_versions(self):
        with tempfile.TemporaryDirectory() as directory:
            car = Path(directory) / "Assets.car"
            stack_json = json.dumps([{"AssetType": "IconImageStack", "Name": "Neden"}])
            fallback_json = json.dumps([{"AssetType": "Icon Image", "Name": "Neden"}])

            car.write_bytes(b"header Neden.iconstack footer")
            verify_asset_catalog_icon_stack(
                car, is_darwin=True, mac_version="27.4", assetutil_json=stack_json
            )
            with self.assertRaisesRegex(AssertionError, "IconImageStack"):
                verify_asset_catalog_icon_stack(
                    car, is_darwin=True, mac_version="27.4", assetutil_json=fallback_json
                )
            verify_asset_catalog_icon_stack(
                car, is_darwin=True, mac_version="15.7", assetutil_json=fallback_json
            )

            car.write_bytes(b"legacy catalog without stack")
            with self.assertRaisesRegex(AssertionError, "Neden.iconstack"):
                verify_asset_catalog_icon_stack(
                    car, is_darwin=True, mac_version="15.7", assetutil_json=fallback_json
                )

    def test_macos_does_not_override_dock_icon_at_runtime(self):
        verify_set_window_icon_excludes_macos(MAIN_CPP.read_text())

    def test_runtime_guard_checker_rejects_inverted_or_unguarded_calls(self):
        inverted = """
#ifndef Q_OS_MACOS
#include <QIcon>
#endif
int main() {
#ifdef Q_OS_MACOS
    application.setWindowIcon(QIcon(":/branding/neden.png"));
#endif
}
"""
        with self.assertRaises(AssertionError):
            verify_set_window_icon_excludes_macos(inverted)

        else_branch = """
#ifndef Q_OS_MACOS
#include <QIcon>
#else
    application.setWindowIcon(QIcon(":/branding/neden.png"));
#endif
"""
        with self.assertRaises(AssertionError):
            verify_set_window_icon_excludes_macos(else_branch)

        second_unguarded = """
#ifndef Q_OS_MACOS
    application.setWindowIcon(QIcon(":/branding/neden.png"));
#endif
    application.setWindowIcon(QIcon(":/branding/neden.png"));
"""
        with self.assertRaises(AssertionError):
            verify_set_window_icon_excludes_macos(second_unguarded)

    @unittest.skipUnless(sys.platform == "darwin", "macOS IconServices checks require Darwin")
    def test_icon_geometry_and_native_macos_rendering(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            iconset = tmp / "Neden.iconset"
            subprocess.run(
                ["/usr/bin/iconutil", "-c", "iconset", str(ICNS_PATH), "-o", str(iconset)],
                check=True,
            )
            for pt in (16, 32, 128, 256, 512):
                for scale in (1, 2):
                    suffix = "@2x" if scale == 2 else ""
                    self.assertTrue(
                        (iconset / f"icon_{pt}x{pt}{suffix}.png").is_file(),
                        f"Neden.icns is missing icon_{pt}x{pt}{suffix}.png",
                    )
            icns_1024 = iconset / "icon_512x512@2x.png"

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
for pt in [16, 32, 64, 128, 256, 512] {
    for scale in [1, 2] {
        let px = pt * scale
        let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px,
            bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
            colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0
        )!
        rep.size = NSSize(width: pt, height: pt)
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)!
        icon.draw(in: NSRect(x: 0, y: 0, width: pt, height: pt))
        NSGraphicsContext.restoreGraphicsState()
        let sx = Int(Double(px) * 0.14)
        let sy = px / 2
        let c = rep.colorAt(x: sx, y: sy)!
        precondition(
            c.alphaComponent > 0.5 && c.blueComponent > 0.7 && c.redComponent < 0.3,
            "Rendered icon at \(pt)pt@\(scale)x (\(px)px) rim (\(sx),\(sy)) is not Neden blue: r=\(c.redComponent) g=\(c.greenComponent) b=\(c.blueComponent) a=\(c.alphaComponent)"
        )
    }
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
