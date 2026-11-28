"""Fast checks for Neden's desktop-only Atlas contract."""
import json
from pathlib import Path
import re
import struct
import tempfile
import unittest
from unittest.mock import patch

from atlas import capture


ROOT = Path(__file__).resolve().parents[1]


class AtlasManifestTest(unittest.TestCase):
    def check_ids(self, entries):
        ids = [entry["id"] for entry in entries]
        self.assertEqual(len(ids), len(set(ids)), "Duplicate IDs")
        for name in ids:
            self.assertRegex(name, r"\A[a-z0-9]+(?:-[a-z0-9]+)*\Z")
            self.assertLessEqual(len(name), 80)
        return set(ids)

    def test_manifest_matches_native_capture(self):
        text = (ROOT / "atlas/atlas.json").read_text(encoding="utf-8")
        manifest = json.loads(text)
        self.assertEqual(manifest["version"], 1)
        self.assertEqual(manifest["app"], {"id": "neden", "name": "Neden"})
        self.assertNotRegex(text, r'"capture"\s*:')
        self.assertEqual(manifest["legacyViewports"], {"desktop": {"width": 1280, "height": 756, "scale": 1}})
        areas = self.check_ids(manifest["areas"])
        states = self.check_ids(manifest["states"])
        self.check_ids(manifest["flows"])
        for state in manifest["states"]:
            with self.subTest(state=state["id"]):
                self.assertIn(state["area"], areas)
                self.assertEqual(state["viewport"], "desktop")
                self.assertNotIn("phone", state)
                self.assertEqual(state["image"], f'shots/desktop/{state["id"]}.png')
                sources = state["sources"]
                self.assertIsInstance(sources, list)
                self.assertTrue(sources)
                self.assertLessEqual(len(sources), 100)
                self.assertEqual(len(set(sources)), len(sources))
                if state["id"].startswith("sidebar-"):
                    self.assertIn("apps/desktop/ui/SubtitleTrackPicker.qml", sources)
                    self.assertIn("shared/icons/lucide/search.svg", sources)
                if state["id"] == "find-subtitles":
                    self.assertIn("apps/desktop/app/app_settings.h", sources)
                if state["id"] == "settings-playback":
                    self.assertFalse({"apps/desktop/ui/SegmentBar.qml",
                                      "apps/desktop/ui/SegmentButton.qml"}.difference(sources))
                if state["id"] == "word-hover":
                    self.assertFalse({"apps/desktop/study/word_lookup.cpp",
                                      "apps/desktop/study/word_lookup.h"}.difference(sources))
                for path in sources:
                    if path.startswith("shared/icons"):
                        self.assertRegex(path, r"\Ashared/icons/lucide/[a-z0-9-]+\.svg\Z")
                    self.assertNotRegex(path, r'\\|(?:^|/)\.{1,2}(?:/|$)')
                    self.assertTrue(all(path.split("/")), path)
                    self.assertTrue((ROOT / path).exists(), path)
                    self.assertTrue((ROOT / path).resolve().is_relative_to(ROOT), path)
        for flow in manifest["flows"]:
            with self.subTest(flow=flow["id"]):
                self.assertIn(flow["area"], areas)
                steps = flow["steps"]
                self.assertTrue(steps)
                for previous, following in zip(steps, steps[1:]):
                    self.assertEqual(previous["to"], following["from"])
                for edge in steps + flow["branches"]:
                    self.assertIn(edge["from"], states)
                    self.assertIn(edge["to"], states)
                    self.assertTrue(edge["action"].strip())
                for branch in flow["branches"]:
                    self.assertIn(branch["kind"], {"alt", "error", "empty"})
        first_play = next(flow for flow in manifest["flows"] if flow["id"] == "first-play")
        self.assertEqual([step["to"] for step in first_play["steps"][:3]],
                         ["open-video", "sidebar-empty", "playing-no-subtitles"])
        recipe = (ROOT / "apps/desktop/tests/atlas/capture.inc").read_text(encoding="utf-8")
        self.check_capture_ids(recipe, states)

    def check_capture_ids(self, recipe, states):
        # Leave comment-like text in string and character literals alone.
        recipe = re.sub(r'''("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|//[^\n]*|/\*[\s\S]*?\*/''',
                        lambda token: token[1] or " ", recipe.replace("\\\n", ""))
        shots = re.findall(r'\bsnap\s*\(\s*"([^"\n]+)"', recipe)
        self.assertEqual(len(shots), len(re.findall(r"\bsnap\s*\(", recipe)), "Capture IDs must be literal")
        self.assertCountEqual(shots, states)

    def test_commented_out_capture_is_missing(self):
        for disabled in ('// if (snap("disabled")) return;', '/*\nif (snap("disabled"))\n    return;\n*/'):
            with self.subTest(disabled=disabled):
                recipe = 'const char *url = "https://example.invalid/*"; snap("active");\n' + disabled
                self.check_capture_ids(recipe, ["active"])
                with self.assertRaisesRegex(AssertionError, "disabled"):
                    self.check_capture_ids(recipe, ["active", "disabled"])

    def test_native_setup_status_controls_retries(self):
        known = ["first-launch", "open-video"]
        for ready in (False, True):
            with self.subTest(ready=ready), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                out = root / "output"

                def fail_native(command, *, env, timeout):
                    if ready:
                        (Path(env["NEDEN_CHECK_ARTIFACTS"]) / "setup-ready").touch()
                    return 1

                with patch.object(capture, "BUILD", root / "build"), patch.object(capture, "build"), patch.object(
                    capture, "checked_run"
                ), patch.object(capture, "run", side_effect=fail_native) as native:
                    result = capture.main(["--out", str(out), "--only", ",".join(known)])
                self.assertEqual(result, 2 if ready else 1)
                attempts = [call.kwargs["env"]["NEDEN_ATLAS_STATES"] for call in native.call_args_list]
                self.assertEqual(attempts, [",".join(known), *known] if ready else [",".join(known)])
                self.assertEqual((out / "result.json").exists(), ready)
                self.assertFalse((root / "build/playback-frameworks").exists())

    def test_replaces_and_cleans_leftover_frameworks(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out = root / "output"
            frameworks = root / "build/playback-frameworks"
            frameworks.mkdir(parents=True)
            (frameworks / "stale").touch()

            def check_staging(path):
                self.assertEqual(path, frameworks)
                self.assertEqual(list(path.iterdir()), [])

            with patch.object(capture, "BUILD", frameworks.parent), patch.object(
                capture, "build", side_effect=check_staging
            ), patch.object(capture, "capture", return_value={"failed": []}):
                self.assertEqual(capture.main(["--out", str(out), "--only", "first-launch"]), 0)
            self.assertFalse(frameworks.exists())

    def test_retries_only_missing_known_states(self):
        known = ["finished-on-first-attempt", "recovered", "still-failed"]
        images = {state: f"shots/desktop/{state}.png" for state in known}
        with patch.object(capture, "git", return_value="a" * 40), patch.object(
            capture, "capture_attempt", side_effect=[{known[0]}, {known[1]}, set()]
        ) as attempt:
            result = capture.capture([*known, "unknown"], images, None, None)
        self.assertEqual([call.args[0] for call in attempt.call_args_list], [known, [known[1]], [known[2]]])
        self.assertEqual(result["captured"], known[:2])
        self.assertEqual([failure["id"] for failure in result["failed"]], [known[2], "unknown"])
        self.assertEqual(result["failed"][1]["reason"], "unknown state")

    def test_reads_only_png_header_dimensions(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "shot.png"
            self.assertIsNone(capture.png_size(path))
            path.write_bytes(b"not a png")
            self.assertIsNone(capture.png_size(path))
            path.write_bytes(b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR" + struct.pack(">II", 1280, 756))
            self.assertEqual(capture.png_size(path), (1280, 756))
