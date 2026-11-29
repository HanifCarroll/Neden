"""Build and run the offscreen NativeUiChecks recipe on the Atlas Mac."""
import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
RECIPE = ROOT / "apps/desktop/tests/atlas"
BUILD = ROOT / "build/atlas"
VIEWPORT = (1280, 756)


def run(command, *, timeout, env=None):
    with subprocess.Popen(command, cwd=ROOT, env=env, stdout=sys.stderr, start_new_session=True) as child:
        try:
            return child.wait(timeout=timeout)
        except BaseException:
            # Ninja and the native harness can have children of their own.
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            child.wait()
            raise


def checked_run(command, *, timeout):
    if run(command, timeout=timeout):
        raise RuntimeError(f"{command[0]} failed; see stderr above")


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def copy_private(source, destination):
    shutil.copyfile(source, destination)
    os.chmod(destination, 0o600)


def build(local_frameworks):
    main = Path(git("rev-parse", "--path-format=absolute", "--git-common-dir")).parent
    cache = Path(os.environ.get("ATLAS_ENV_DIR", main)).resolve() / ".cache"
    frameworks = cache / "playback-frameworks"
    if not (frameworks / "Mpv.framework/Mpv").is_file():
        raise RuntimeError("ATLAS_ENV_DIR lacks the reviewed .cache/playback-frameworks")
    archives = cache / "release-sources/macos/archives"
    pins = {"qtkeychain.source": "qtkeychain.tar.gz", "ffmpeg-macos.source": "ffmpeg-6.0.tar.xz"}
    for name in pins:
        if not (archives / name).is_file():
            raise RuntimeError(f"ATLAS_ENV_DIR lacks the pinned macOS source archive {name}")
    # These are public archives. CMake still verifies its existing pinned hashes.
    local_archives = BUILD / "source-archives"
    local_archives.mkdir(parents=True, exist_ok=True)
    for name, filename in pins.items():
        shutil.copyfile(archives / name, local_archives / filename)
    shutil.copytree(frameworks, local_frameworks, symlinks=True, copy_function=copy_private, dirs_exist_ok=True)
    qt = subprocess.check_output(["brew", "--prefix", "qt"], text=True).strip()
    checked_run(["cmake", "-S", "apps/desktop", "-B", BUILD, "-G", "Ninja",
                 "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={qt}",
                 "-DNEDEN_NATIVE_UI_CHECKS=ON", f"-DNEDEN_MPV_FRAMEWORKS={local_frameworks}",
                 f"-DNEDEN_CACHED_SOURCE_ARCHIVES={local_archives}"], timeout=240)
    checked_run(["cmake", "--build", BUILD, "--target", "NedenNativeChecks", "--parallel", "1"], timeout=900)


def png_size(path):
    try:
        with path.open("rb") as file:
            header = file.read(24)
    except FileNotFoundError:
        return None
    if len(header) == 24 and header[:16] == b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR":
        return struct.unpack(">II", header[16:])
    return None


def capture_attempt(ids, images, out, scratch):
    with tempfile.TemporaryDirectory(dir=scratch) as temp:
        work = Path(temp)
        media, shots = work / "media", work / "shots"
        media.mkdir()
        shots.mkdir()
        checked_run(["bash", RECIPE / "capture-media.sh", media], timeout=15)
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software",
                   QT_SCALE_FACTOR="1", QT_FORCE_STDERR_LOGGING="1", NEDEN_CHECK_HEADLESS="1",
                   NEDEN_ATLAS_MEDIA=str(media), NEDEN_ATLAS_STATES=",".join(ids),
                   NEDEN_CHECK_ARTIFACTS=str(shots), TMPDIR=temp,
                   NO_PROXY="127.0.0.1,localhost", no_proxy="127.0.0.1,localhost")
        env.pop("QT_SCREEN_SCALE_FACTORS", None)
        try:
            status = run([BUILD / "NedenNativeChecks", "captureAtlas"], env=env, timeout=60)
            if status:
                print(f"Native capture exited with status {status}", file=sys.stderr)
        except subprocess.TimeoutExpired:
            print("Native capture timed out", file=sys.stderr)
        if not (shots / "setup-ready").is_file():
            raise RuntimeError("native window or loopback fixture did not initialize; see stderr above")

        captured = set()
        for state in ids:
            shot = shots / f"{state}.png"
            if png_size(shot) == VIEWPORT:
                image = out / images[state]
                image.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(shot, image)
                captured.add(state)
        return captured


def capture(requested, images, out, scratch):
    known = [state for state in requested if state in images]
    captured = capture_attempt(known, images, out, scratch) if known else set()
    # Retry only the missing states, each with its own clean profile and fixtures.
    for state in known:
        if state not in captured:
            captured.update(capture_attempt([state], images, out, scratch))
    return {
        "commit": git("rev-parse", "HEAD"),
        "captured": [state for state in requested if state in captured],
        "failed": [
            {"id": state, "reason": "no valid 1280x756 PNG after retry" if state in images else "unknown state"}
            for state in requested if state not in captured
        ],
    }


def capture_from_args(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--only", metavar="ID,ID,...")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return 1 if error.code else 0
    manifest = json.loads((ROOT / "atlas/atlas.json").read_text(encoding="utf-8"))
    images = {state["id"]: state["image"] for state in manifest["states"]}
    requested = list(images) if args.only is None else list(dict.fromkeys(args.only.split(",")))
    out = args.out.resolve()
    # Keep paths short in Qt's fallback file picker.
    with tempfile.TemporaryDirectory(prefix="neden-atlas-", dir="/tmp") as temp:
        scratch = Path(temp)
        if any(state in images for state in requested):
            # A stable framework path lets Ninja reuse object files on selective runs.
            local_frameworks = BUILD / "playback-frameworks"
            BUILD.mkdir(parents=True, exist_ok=True)
            if local_frameworks.exists():
                shutil.rmtree(local_frameworks)
            local_frameworks.mkdir(mode=0o700)
            try:
                build(local_frameworks)
                result = capture(requested, images, out, scratch)
            finally:
                shutil.rmtree(local_frameworks)
        else:
            result = capture(requested, images, out, scratch)
    out.mkdir(parents=True, exist_ok=True)
    (out / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return 2 if result["failed"] else 0


def interrupted(signum, frame):
    raise KeyboardInterrupt


def main(argv=None):
    try:
        return capture_from_args(argv)
    except KeyboardInterrupt:
        return 130
    except (OSError, RuntimeError, subprocess.SubprocessError, ValueError) as error:
        print(f"Atlas capture setup failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, interrupted)
    sys.exit(main())
