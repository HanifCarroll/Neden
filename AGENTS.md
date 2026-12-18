# Neden repository guidance

Read `docs/development.md`, `CONTRIBUTING.md`, and `docs/desktop/ARCHITECTURE.md` before changing application code.

## Local build and checks (macOS / Pro)

```sh
export CMAKE_PREFIX_PATH="$(brew --prefix qt)"
export PATH="$CMAKE_PREFIX_PATH/bin:$PATH"
sh scripts/desktop.sh test
sh scripts/desktop.sh lint
sh scripts/desktop.sh core-test
```

- Format new C++ files and changed ranges of existing files with `/Library/Developer/CommandLineTools/usr/bin/clang-format`.
- Run `git diff --cached --check` and `gitleaks stdin --redact` before committing. Never commit media, commercial subtitles, profiles, or `.env`.
- Use fake playback, temporary profiles, and loopback fixtures for `StudyInteraction` tests (cover word batches emitting validated entries before stream end, cache-hit, and Details gestures).

## Architecture invariants

- **Subtitle-dependent UI decisions:** Decide sidebar visibility or subtitle picker state at `LearningSession::mediaOpened(bool hasPrimarySubtitle)`, never in QML `onMediaChanged` (`mediaChanged` fires before saved/dropped tracks restore). For native (mpv) subtitles, decide only after the primary `sub-add` reply settles and inspect mpv's real `current-tracks/sub/id`, ignoring replies from superseded opens. Cover no subtitles, restored primary, missing saved primary, secondary-only, rejected native file, retained embedded track, and late reply from a prior video.
- **Click, focus, and play/pause paths:** See [docs/desktop/playback-interaction-paths.md](docs/desktop/playback-interaction-paths.md).
- **Network allowlist (`StudyTarget::json()`):** Keep local media identity and frozen history-only cue fields out of `StudyTarget::json()`.
- **Turkish suffix breakdown prompts:** Keep desktop and hosted prompt copies in sync per [docs/desktop/turkish-suffix-breakdown.md](docs/desktop/turkish-suffix-breakdown.md).
- **Study profile persistence:** `ProfileStore` writes `study.json` under `~/Library/Application Support/Neden Qt Lab/`; `lookupHistoryEnabled` is an opt-in Boolean under `study.json` → `learning`, with lookup JSONL beside it (never an INI/QSettings path). The `learning` object may be absent in older profiles.

**Atlas.** This app's screens are mapped in `atlas/atlas.json` and captured by `atlas/capture.sh` (contract: the Atlas repo's `docs/app-contract.md`). A change that adds, removes, or visibly changes a screen or state updates `atlas/atlas.json` (the state, its `sources`, and its flow steps) and the capture code in the same PR, and keeps the atlas test passing. Visual proof can link to the state's Atlas page, `https://atlas.hanifcarroll.com/#/neden/states/<state-id>`. Never commit screenshots or capture metadata; the nightly job publishes them.
