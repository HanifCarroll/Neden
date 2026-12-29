"""Build, verify, install, and launch the local macOS Neden app."""
import argparse
import json
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time

from check_playback_licenses import REVIEWED_FRAMEWORKS

ROOT = Path(__file__).resolve().parent.parent
BUNDLE_ID = "io.github.hanifcarroll.neden.qt-lab"
MACHO_HEADERS = {b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
                 b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca", b"\xca\xfe\xba\xbf", b"\xbf\xba\xfe\xca"}


def run(*arguments, env=None):
    subprocess.run([str(argument) for argument in arguments], check=True, env=env)


def binaries(bundle):
    found = set()
    for path in bundle.rglob("*"):
        if not path.is_file() or path.is_symlink():
            continue
        with path.open("rb") as file:
            if file.read(4) in MACHO_HEADERS:
                found.add(path)
    return sorted(found)


def local_signing_identity():
    cache = (ROOT / "build/desktop/CMakeCache.txt").read_text()
    for line in cache.splitlines():
        if line.startswith("NEDEN_SIGNING_IDENTITY:STRING="):
            return line.split("=", 1)[1]
    raise SystemExit("No signing identity in the configured desktop build")


def stage_module(source, destination):
    destination.mkdir(parents=True, exist_ok=True)
    for item in sorted(source.iterdir()):
        target = destination / item.name
        if item.is_dir():
            if not (item / "qmldir").is_file():
                stage_module(item, target)
        elif item.is_file():
            shutil.copy2(item, target)


def stage_native_qml(bundle):

    # 1. Ask Qt which imports the app uses, preserving their normal directory layout.
    qtpaths = os.environ.get("NEDEN_QTPATHS", shutil.which("qtpaths"))
    if not qtpaths:
        raise SystemExit("qtpaths is required to locate this Qt installation")
    def qt_directory(name):
        return Path(subprocess.check_output([qtpaths, "--query", name], text=True).strip())

    sdk = qt_directory("QT_INSTALL_QML")
    scanner = qt_directory("QT_INSTALL_LIBEXECS") / "qmlimportscanner"
    rows = json.loads(subprocess.check_output([str(scanner), "-rootPath", str(ROOT / "apps/desktop/ui"),
                                              "-importPath", str(sdk)], text=True))
    qml = bundle / "Contents/Resources/qml"
    for row in rows:
        name = row.get("name", "")
        if name.startswith(("QtWebEngine", "QtWebChannel")) or not row.get("path"):
            continue
        source = Path(row["path"])
        if row.get("type") == "module" and source.is_relative_to(sdk):
            stage_module(source, qml / source.relative_to(sdk))

    # 2. Select the Mac's WKWebView backend instead of the SDK's optional Chromium imports.
    metadata = qml / "QtWebView/qmldir"
    text = metadata.read_text()
    optional_dependency = "depends QtWebEngine auto\n"
    if text.count(optional_dependency) > 1:
        raise SystemExit("QtWebView metadata changed; review its native deployment")
    metadata.write_text(text.replace(optional_dependency, ""))
    plugins = list(qml.rglob("*.dylib"))
    for relative in ("platforms/libqcocoa.dylib", "webview/libqtwebview_darwin.dylib",
                     "tls/libqsecuretransportbackend.dylib", "imageformats/libqsvg.dylib"):
        source = qt_directory("QT_INSTALL_PLUGINS") / relative
        destination = bundle / "Contents/PlugIns" / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
        plugins.append(destination)
    return plugins, qt_directory("QT_INSTALL_LIBS")


def prepare_bundle(destination, release_notices=None):

    # 1. Copy only the selected app and its reviewed playback frameworks into staging.
    source = ROOT / "build/desktop/Neden.app"
    run("ditto", source, destination)
    runtime = Path(os.environ.get("NEDEN_MPV_FRAMEWORKS", ROOT / ".cache/playback-frameworks")).resolve()
    run(sys.executable, ROOT / "scripts/check_playback_licenses.py", runtime)
    frameworks = destination / "Contents/Frameworks"
    frameworks.mkdir(exist_ok=True)
    for name in sorted(REVIEWED_FRAMEWORKS):
        run("ditto", runtime / f"{name}.framework", frameworks / f"{name}.framework")

    # 2. Let Qt collect its QML imports, platform plugins, and dynamic dependencies.
    deploy = os.environ.get("NEDEN_MACDEPLOYQT", shutil.which("macdeployqt"))
    if not deploy:
        raise SystemExit("macdeployqt is required to prepare the installed app")
    plugins, qt_libraries = stage_native_qml(destination)
    # Older Qt versions sign only when requested; newer versions can sign automatically.
    # macdeployqt returns 1 for help, including on supported Qt versions.
    deploy_help = subprocess.run([deploy, "-help"], capture_output=True, text=True, check=False)
    if "Usage: macdeployqt" not in deploy_help.stdout + deploy_help.stderr:
        raise SystemExit("Could not read macdeployqt deployment options")
    signing_options = ["-no-codesign"] if "-no-codesign" in deploy_help.stdout + deploy_help.stderr else []
    run(deploy, destination, "-no-plugins", *signing_options, "-no-strip", f"-libpath={qt_libraries}",
        f"-libpath={runtime}", *[f"-executable={plugin}" for plugin in plugins])
    (destination / "Contents/Resources/qt.conf").write_text(
        "[Paths]\nPrefix=.\nPlugins=PlugIns\nQmlImports=Resources/qml\nLibraries=Frameworks\n")
    files = binaries(destination)
    for binary in files:
        load_commands = subprocess.check_output(["otool", "-l", str(binary)], text=True).splitlines()
        if any(line.strip() == "cmd LC_ID_DYLIB" for line in load_commands):
            library_id = "@rpath/" + str(binary.relative_to(frameworks)) if binary.is_relative_to(frameworks) \
                else "@loader_path/" + binary.name
            run("install_name_tool", "-id", library_id, binary)
        for index, line in enumerate(load_commands):
            if line.strip() != "cmd LC_RPATH":
                continue
            path = load_commands[index + 2].strip().split(" (offset ")[0].removeprefix("path ")
            if path.startswith("/"):
                run("install_name_tool", "-delete_rpath", path, binary)
        linkage = subprocess.check_output(["otool", "-L", str(binary)], text=True)
        for line in linkage.splitlines():
            if not line.startswith("\t"):
                continue
            dependency = line.strip().split(" (compatibility version ")[0]
            if dependency.startswith("/") and not dependency.startswith(("/System/Library/", "/usr/lib/")):
                parts = Path(dependency).parts
                framework_index = next((index for index, part in enumerate(parts) if part.endswith(".framework")), None)
                relative = Path(*parts[framework_index:]) if framework_index is not None else Path(dependency).name
                if not (frameworks / relative).exists():
                    raise SystemExit(f"Unbundled library dependency in {binary.name}: {dependency}")
                replacement = "@rpath/" + str(relative)
                run("install_name_tool", "-change", dependency, replacement, binary)
                dependency = replacement
            if dependency.startswith("@rpath/") and not (frameworks / dependency.removeprefix("@rpath/")).exists():
                raise SystemExit(f"Missing bundled dependency in {binary.name}: {dependency}")
            if dependency.startswith("@loader_path/") and not (binary.parent / dependency.removeprefix("@loader_path/")).exists():
                raise SystemExit(f"Missing loader-relative dependency in {binary.name}: {dependency}")

    if release_notices is not None:
        shutil.copytree(release_notices, destination / "Contents/Resources/licenses/dependencies")

    # 3. Sign with the configured identity after all binary edits are complete.
    info_path = destination / "Contents/Info.plist"
    info = plistlib.loads(info_path.read_bytes())
    revision = subprocess.check_output(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, text=True).strip()
    if subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT):
        revision += "-dirty"
    info.update(CFBundleIdentifier=BUNDLE_ID, CFBundleName="Neden", CFBundleDisplayName="Neden", CFBundleExecutable="Neden",
                NedenSourceRevision=revision)
    info_path.write_bytes(plistlib.dumps(info))
    notices = destination / "Contents/Resources/licenses"
    notices.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / "LICENSE", notices / "Neden-MIT.txt")
    shutil.copy2(ROOT / "shared/fonts/LICENSE.txt", notices / "Inter-OFL.txt")
    shutil.copy2(ROOT / "docs/desktop/DEPENDENCIES.md", notices / "Dependencies.md")
    shutil.copy2(ROOT / "shared/icons/lucide/LICENSE", notices / "Lucide-ISC.txt")
    sign_bundle(destination, local_signing_identity())
    return revision


def sign_bundle(bundle, identity):
    """Sign every binary, framework, and the bundle itself, then verify the result."""
    if not identity:
        raise SystemExit("Configure NEDEN_SIGNING_IDENTITY before installing")
    frameworks = bundle / "Contents/Frameworks"
    for binary in binaries(bundle):
        run("codesign", "--force", "--sign", identity, "--timestamp=none", binary)
    for framework in sorted(frameworks.glob("*.framework")):
        run("codesign", "--force", "--sign", identity, "--timestamp=none", framework)
    run("codesign", "--force", "--sign", identity, "--identifier", BUNDLE_ID, "--timestamp=none", bundle)
    run("codesign", "--verify", "--deep", "--strict", bundle)
    run(sys.executable, ROOT / "scripts/check_playback_licenses.py", frameworks)


def version_tuple(text):
    parts = [int(part) for part in text.split(".")]
    while len(parts) > 1 and parts[-1] == 0:
        parts.pop()
    return tuple(parts)


def signature_intact(bundle):
    """True when the package still matches the signature the build Mac gave it (nothing missing or changed)."""
    result = subprocess.run(["codesign", "--verify", "--deep", "--strict", str(bundle)],
                            capture_output=True, text=True, check=False)
    return result.returncode == 0


def minimum_macos(bundle):
    """Return the highest macOS version any binary in the bundle requires."""
    highest = (0,)
    for binary in binaries(bundle):
        load_commands = subprocess.check_output(["otool", "-l", str(binary)], text=True).splitlines()
        command = None
        for line in load_commands:
            fields = line.split()
            if len(fields) != 2:
                continue
            if fields[0] == "cmd":
                command = fields[1]
            elif (command, fields[0]) in {("LC_BUILD_VERSION", "minos"), ("LC_VERSION_MIN_MACOSX", "version")}:
                highest = max(highest, version_tuple(fields[1]))
    return highest


class PrebuiltRejected(SystemExit):
    """The package does not match this checkout or Mac; the caller may build from source instead."""
    status = 4


class InstalledAppRunning(SystemExit):
    """--no-quit found the installed app open, so nothing was replaced."""
    status = 3


def ensure_closed(bundle):
    if running_pids(bundle):
        raise InstalledAppRunning(f"{bundle} is open; it was left running and not replaced")


def close_for_replacement(bundle, no_quit):
    """Quit the installed app before replacing it, or under --no-quit refuse instead of quitting."""
    if no_quit:
        ensure_closed(bundle)
    else:
        stop_installed_app(bundle)


def roll_back(destination, backup, no_quit):
    """Put the previous app back after a failed replacement. Under --no-quit, never quit a copy
    someone has opened meanwhile: leave it running and keep the previous app beside it."""
    if destination.exists():
        if no_quit and running_pids(destination):
            if backup.exists():
                kept = destination.with_name(f"{destination.stem} (previous {int(time.time())}){destination.suffix}")
                backup.rename(kept)
                print(f"{destination} was opened during a failed update; the previous app is at {kept}", file=sys.stderr)
            return
        if not no_quit:
            stop_installed_app(destination)
        shutil.rmtree(destination)
    if backup.exists():
        backup.rename(destination)


def check_prebuilt(bundle, repository=ROOT, host_version=None):
    """Accept a bundle packaged elsewhere only when it was built from this checkout's exact HEAD."""
    info_path = bundle / "Contents/Info.plist"
    if bundle.is_symlink() or not info_path.is_file():
        raise PrebuiltRejected(f"{bundle} is not a packaged Neden app")
    # The build Mac signed the package after its last edit, so a copy that is incomplete or changed
    # fails here, before re-signing would hide it.
    if not signature_intact(bundle):
        raise PrebuiltRejected(f"{bundle} does not match its build signature; the copy is incomplete or changed")
    info = plistlib.loads(info_path.read_bytes())
    if info.get("CFBundleIdentifier") != BUNDLE_ID:
        raise PrebuiltRejected(f"{bundle} is not Neden ({info.get('CFBundleIdentifier')})")
    revision = info.get("NedenSourceRevision", "")
    if not revision or revision.endswith("-dirty"):
        raise PrebuiltRejected(f"Prebuilt app has no clean source revision ({revision or 'none'})")
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=repository, text=True).strip()
    built = subprocess.run(["git", "rev-parse", "--verify", "--quiet", f"{revision}^{{commit}}"],
                           cwd=repository, capture_output=True, text=True, check=False).stdout.strip()
    if built != head:
        raise PrebuiltRejected(f"Prebuilt app is from {revision}, but this checkout is at {head[:12]}")
    if host_version is None:
        host_version = version_tuple(platform.mac_ver()[0])
    required = minimum_macos(bundle)
    if required > host_version:
        needed = ".".join(str(part) for part in required)
        raise PrebuiltRejected(f"Prebuilt app needs macOS {needed}; this Mac runs an older version")
    return revision


def running_pids(bundle):
    executable = str(bundle / "Contents/MacOS/Neden")
    rows = subprocess.check_output(["ps", "-axo", "pid=,comm="], text=True).splitlines()
    return [int(row.strip().split(None, 1)[0]) for row in rows
            if len(row.strip().split(None, 1)) == 2 and row.strip().split(None, 1)[1] == executable]


def stop_installed_app(bundle):
    if not running_pids(bundle):
        return

    # Ask the app to quit normally so its final playback position reaches disk.
    script = """ObjC.import('AppKit');
function run(arguments) {
    const app = $.NSRunningApplication.runningApplicationWithProcessIdentifier(Number(arguments[0]));
    if (app) app.terminate;
}"""
    for pid in running_pids(bundle):
        run("osascript", "-l", "JavaScript", "-e", script, str(pid))
    deadline = time.monotonic() + 15
    while running_pids(bundle) and time.monotonic() < deadline:
        time.sleep(0.2)
    if running_pids(bundle):
        raise SystemExit("Neden did not quit normally; the installed app was not replaced")


def validate_install_destination(destination, identity):
    if destination.suffix != ".app" or destination.is_symlink():
        raise SystemExit("Choose an app bundle path ending in .app, not a symbolic link")
    if destination.exists():
        installed_info = plistlib.loads((destination / "Contents/Info.plist").read_bytes())
        if installed_info.get("CFBundleIdentifier") != BUNDLE_ID:
            raise SystemExit(f"Another application occupies {destination}")
        signature = subprocess.run(["codesign", "-dvv", str(destination)], capture_output=True, text=True, check=True)
        if identity == "-" and "Authority=" in signature.stderr:
            raise SystemExit("This installation uses a signing certificate. Set NEDEN_SIGNING_IDENTITY to that "
                             "certificate before updating, or choose a separate --destination for an ad hoc build.")


PRODUCTION_CLOUD_ORIGINS = {
    "NEDEN_CLOUD_API_ORIGIN": "https://neden-api.hanifcarroll.com",
    "NEDEN_CLOUD_WEBSITE_ORIGIN": "https://neden.hanifcarroll.com",
}


def build_for_install():
    run("sh", ROOT / "scripts/desktop.sh", "test", env={**os.environ, **PRODUCTION_CLOUD_ORIGINS})
    cache = (ROOT / "build/desktop/CMakeCache.txt").read_text().splitlines()
    if any(f"{name}:STRING={origin}" not in cache for name, origin in PRODUCTION_CLOUD_ORIGINS.items()):
        raise SystemExit("The desktop build did not use Neden Cloud production origins.")
    run("cmake", "--build", ROOT / "build/desktop", "--target", "NedenQt_qmllint")


def package(directory):
    """Build, test, and package the app for another Mac to sign and install with --prebuilt."""
    output = directory.expanduser().absolute() / "Neden.app"
    if output.exists():
        raise SystemExit(f"{output} already exists")
    if subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT):
        raise SystemExit("Commit or stash changes first; --prebuilt accepts only packages from a clean checkout")
    build_for_install()
    output.parent.mkdir(parents=True, exist_ok=True)
    (ROOT / ".cache").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="neden-package-", dir=ROOT / ".cache") as staging:
        staged = Path(staging) / "Neden.app"
        revision = prepare_bundle(staged)
        run("ditto", staged, output)
    print(f"Packaged {output} from source {revision}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-launch", action="store_true", help="Install without opening the app")
    parser.add_argument("--no-quit", action="store_true",
                        help="If the installed app is open, leave it running and exit with status 3 without replacing it")
    parser.add_argument("--destination", type=Path, default=Path("/Applications/Neden.app"),
                        help="Destination app bundle, for example ~/Applications/Neden.app")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--package", type=Path, metavar="DIRECTORY",
                        help="Build, test, and package the app as DIRECTORY/Neden.app without installing it")
    source.add_argument("--prebuilt", type=Path, metavar="APP",
                        help="Skip the build: re-sign and install an app that --package built from this checkout's HEAD")
    args = parser.parse_args()
    if sys.platform != "darwin":
        raise SystemExit("This installer is for macOS")
    if args.package:
        package(args.package)
        return

    # 1. Build and run the checks, or accept a package built and checked from this exact revision,
    #    before touching the installed version.
    destination = args.destination.expanduser().absolute()
    if args.no_quit:
        ensure_closed(destination)
    if args.prebuilt:
        if not (ROOT / "build/desktop/CMakeCache.txt").is_file():
            raise PrebuiltRejected("This checkout has no configured build to read the signing identity from; "
                                   "build from source instead")
        prebuilt = args.prebuilt.expanduser().absolute()
        check_prebuilt(prebuilt)
    else:
        build_for_install()
    # Read the identity only after the build has configured the cache.
    identity = local_signing_identity()
    validate_install_destination(destination, identity)
    destination.parent.mkdir(parents=True, exist_ok=True)
    (ROOT / ".cache").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="neden-install-", dir=ROOT / ".cache") as staging:
        staged = Path(staging) / "Neden.app"
        if args.prebuilt:
            run("ditto", prebuilt, staged)
            revision = check_prebuilt(staged)
            sign_bundle(staged, identity)
        else:
            revision = prepare_bundle(staged)

        # 2. Stage on the destination volume and retain the old app until replacement succeeds.
        with tempfile.TemporaryDirectory(prefix=".neden-update-", dir=destination.parent) as update:
            replacement = Path(update) / "Neden.app"
            backup = Path(update) / "Previous.app"
            run("ditto", staged, replacement)
            run("codesign", "--verify", "--deep", "--strict", replacement)
            close_for_replacement(destination, args.no_quit)
            if destination.exists():
                installed_info = plistlib.loads((destination / "Contents/Info.plist").read_bytes())
                if installed_info.get("CFBundleIdentifier") != BUNDLE_ID:
                    raise SystemExit(f"Another application occupies {destination}")
                destination.rename(backup)
            try:
                replacement.rename(destination)
                os.utime(destination, None)
                run("codesign", "--verify", "--deep", "--strict", destination)
                register = "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
                run(register, "-f", destination)
                if not args.no_launch:
                    run("open", destination)
                    deadline = time.monotonic() + 10
                    while not running_pids(destination) and time.monotonic() < deadline:
                        time.sleep(0.2)
                    time.sleep(1)
                    if not running_pids(destination):
                        raise RuntimeError("The installed app did not stay running")
            except BaseException:
                roll_back(destination, backup, args.no_quit)
                raise
    print(f"Installed {destination} from source {revision} with the configured signing identity.")


def entry_point():
    """Run the installer; a rejected package exits 4 and an open app under --no-quit exits 3."""
    try:
        main()
    except (PrebuiltRejected, InstalledAppRunning) as error:
        print(error, file=sys.stderr)
        return error.status
    return 0


if __name__ == "__main__":
    sys.exit(entry_point())
