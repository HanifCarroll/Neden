# Playback, click and focus paths in Neden

Entry points for bugs where a click, shortcut, or sidebar action fails to play, pause, or close something. Use them to name leads in a coder's brief; check them against the current code first, since files move.

## The click on the picture

- `apps/desktop/ui/VideoStage.qml`, `videoClickArea`: `onClicked` calls `stage.forceActiveFocus()` and restarts the `singleClick` Timer (interval `mouseDoubleClickInterval`); the timer emits `videoClicked`. `onDoubleClicked` stops it and requests fullscreen, so every single click resolves late, after the double-click window.
- Layers above that MouseArea can take the click first: the two `SubtitleText` editors (full row width), the Explain line `ActionButton` and its `explainFootprint` HoverHandler item (z 1), the floating `wordCard`, and the 28 px window-drag strip on macOS.
- `apps/desktop/ui/Main.qml`, `onVideoClicked`: when `session.paused && transcriptOpen`, it closes the word card, calls `closeSelection()` (`session.closeDefinition()`, `stage.deselect()`, `contentItem.forceActiveFocus()`), hides the inspector, and calls `session.setPlaying()`; otherwise `session.toggle()`. `transcriptOpen` is true for every inspector mode except Hidden, including Explanation and Dictionary.
- `openExplanation()` focuses the follow-up question field through `Qt.callLater`; `explanationEditing`/`textEntryActive` follow that field's focus.

## Who pauses and resumes

- `apps/desktop/app/learning_session.h/.cpp`: `setPlaying()` and `toggle()` both call `resetInteraction()` first; `toggle()` only stops replay when `replayActive`.
- `apps/desktop/study/study_interaction.cpp`: `select()` pauses and records `resumeAfterExplanation`; `explainCue()` = `select()` + `explainSelection()`; `lookupWordAt()` pauses and records `resumeAfterWordCard`; `closeDefinition()` stops the stream and may resume; `closeWordCard(resume)`; `reset()`.
- `apps/desktop/playback/mpv_playback.cpp`, `setPaused`: sets mpv `pause` and updates `isPaused` synchronously.

## Hypotheses for "sometimes the first click doesn't work, the second does"

Ask the coder to rule each in or out and fix the root cause, never with a retry or a second timer:

- The first click lands on a layer above the MouseArea, or only moves focus out of a text field.
- The click pairs with an earlier click as a double-click.
- The handler takes the `toggle()` branch because `paused`, `transcriptOpen`, or replay state differs from what the UI shows.
- Playback resumes and something re-pauses right after: a late signal from an explanation stream still running at the click, a delayed word lookup, or `explanationRequested` reopening the sidebar.

## Tests that reproduce gestures

Offscreen UI checks live in `apps/desktop/tests/native_ui_checks.cpp`; session-level tests with fake playback in `session_tests.cpp` and `study_tests.cpp`. Reproduce the exact sequence the user describes (play, Explain line, sidebar opens, one click), including the timing variant that matches the cause (stream still running versus finished). Report what could only be checked offscreen, since native macOS presentation stays untested.
