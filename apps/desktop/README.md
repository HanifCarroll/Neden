# Neden Desktop

Standalone C++17, Qt Quick, and libmpv desktop player for watching local videos with dual subtitles, contextual word cards, stem-and-suffix breakdowns, and AI line explanations.

Read the [desktop architecture](../../docs/desktop/ARCHITECTURE.md) and [development conventions](../../docs/development.md) before changing module boundaries or platform code.

On first open, put subtitles next to the video using the same filename before the extension. For example, `Episode.tr.srt` and `Episode.en.srt` load in that order for `Episode.webm`. A single match goes in track one. Dropping your own files or reopening a video with saved choices takes priority. With more than two matches, choose tracks manually.

## How the desktop app is structured

QML views stay focused on presentation and dispatch user actions into C++ coordinators. Those coordinators own playback state, subtitle synchronization, request cancellation, and local persistence:

```text
QML views (ui/Main.qml)
  ├── LearningSession (app/learning_session.h)
  │     ├── PlaybackEngine / MpvPlayback (playback/mpv_playback.h)
  │     ├── SubtitleTimeline (subtitles/subtitle_timeline.h)
  │     └── MediaHistory & RecentVideos (app/media_history.h)
  └── StudyInteraction (study/study_interaction.h)
        ├── WordLookup, ExplanationSession & GlossParts (study/)
        ├── AiClient (study/ai_client.h) or HostedAccount (account/hosted_account.h)
        └── ProfileStore & FlashcardDeck (app/profile_store.h, study/flashcard_deck.h)
```

## Directory map

| Directory | Responsibility | Starting files |
| --- | --- | --- |
| `app/` | Composition root, settings, profile persistence, history, shortcuts, and session coordination | [`desktop_application.h`](app/desktop_application.h), [`learning_session.h`](app/learning_session.h), [`profile_store.h`](app/profile_store.h) |
| `playback/` | `libmpv` adapter, video surface, queue, thumbnail decoder, and playback preferences | [`playback_engine.h`](playback/playback_engine.h), [`mpv_playback.h`](playback/mpv_playback.h), [`thumbnail_service.h`](playback/thumbnail_service.h) |
| `subtitles/` | SRT/WebVTT decoding, two-track timeline, embedded extraction, translation, and downloads | [`subtitle_timeline.h`](subtitles/subtitle_timeline.h), [`subtitle_tools.h`](subtitles/subtitle_tools.h), [`subtitle_service.h`](subtitles/subtitle_service.h) |
| `study/` | Frozen study snapshots, word lookup, streaming explanations, suffix-gloss validation, AI client, and flashcards | [`study_interaction.h`](study/study_interaction.h), [`word_lookup.h`](study/word_lookup.h), [`gloss_parts.cpp`](study/gloss_parts.cpp), [`ai_client.h`](study/ai_client.h) |
| `account/` | Optional Neden Cloud OAuth/PKCE sign-in, token lifecycle, allowances, and hosted transport | [`hosted_account.h`](account/hosted_account.h), [`hosted_context.h`](account/hosted_context.h) |
| `platform/` | macOS, Windows, and Linux credential stores, fullscreen tracking, motion preferences, and media-session bridges | [`credentials.h`](platform/credentials.h), [`fullscreen_controller.h`](platform/fullscreen_controller.h) |
| `ui/` | QML views, design tokens, custom controls, dialogs, and shortcut focus policy | [`Main.qml`](ui/Main.qml), [`Theme.qml`](ui/Theme.qml), [`SubtitleText.qml`](ui/SubtitleText.qml), [`ExplanationPane.qml`](ui/ExplanationPane.qml) |
| `tests/` | Portable logic tests (`core-test`), offscreen QML interaction checks, and opt-in native display checks | [`native_ui_checks.cpp`](tests/native_ui_checks.cpp) |
| `macos/` | macOS app bundle `Info.plist` template and application icon | [`Info.plist.in`](macos/Info.plist.in) |
| `cmake/` | CMake dependency integration for QtKeychain and subtitle decoders | [`QtKeychain.cmake`](cmake/QtKeychain.cmake), [`SubtitleDecoder.cmake`](cmake/SubtitleDecoder.cmake) |

## Quick commands (macOS)

Run from the repository root after exporting `CMAKE_PREFIX_PATH="$(brew --prefix qt)"` and adding Qt's `bin` directory to `PATH`:

```sh
# Portable logic tests without libmpv or Qt WebView
sh scripts/desktop.sh core-test

# Fetch the pinned macOS playback runtime, then run full tests, QML lint, and launch
python3 scripts/fetch_macos_runtime.py
sh scripts/desktop.sh test
sh scripts/desktop.sh lint
sh scripts/desktop.sh run

# Package and install locally without launching
python3 scripts/install_desktop.py --no-launch
```

See the [installation guide](../../docs/desktop/INSTALLATION.md) for signing, isolated native display checks, and Windows/Linux notes.
