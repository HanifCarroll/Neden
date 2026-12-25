# Desktop design system

`apps/desktop/ui/Theme.qml` is the source of truth for colors, type sizes, spacing, and corner radii. Use its tokens when adding or changing a surface. Do not add tiny all-caps category headings, emoji, or decorative labels above titles.

- Typography: Inter, 12 px captions, 14 px body/controls, 20 px section titles, 24 px page headings. Use regular for body copy and semibold for headings.
- Spacing: 4, 8, 12, 16, 24, 32 px. Panels use 16 or 24 px padding; related controls use 8 or 12 px gaps.
- Shape: 6 px icon controls, 8 px form controls, 12 px dialogs/cards. The video and transcript meet flush, without outer cards, decorative borders, or blur effects.
- Controls: `IconButton`, `InspectorTab`, `ActionButton`, `SearchField`, `ChoiceBox`, `ControlSlider`, and `SegmentButton`. ChoiceBox explicitly sets both highlighted text and background colors; do not mix default light delegates into the dark UI. Delegates resolve labels with `textAt(index)` so object models honor `textRole`. Named-track popups widen within the window and wrap longer filenames without hiding their language suffix; rows and scrolling adapt to the content.
- Native menus: File, Playback, Subtitles, Study, View. macOS uses the system menu bar; other platforms display Qt's menu bar. Keep playback, volume, and seeking near the video. Put secondary actions in menus.

`SubtitleText.qml` shares one text layout for the visible outline and selectable text, for both tracks. The default is white semibold text, a dark outline, a 28 px primary line, a 24 px secondary line, and a 36 px bottom margin. There is no background by default. Settings offers independent sizes, margin, color, outline, weight, and an optional compact background; appearance lives in `appearance.ini`, separately from recent videos. Remember each video’s two selected file paths and reload them in their original roles when that video is resumed. Do not apply language presets across videos.

Subtitle parsing removes recognized SRT presentation tags (`i`, `b`, `u`, `s`, `font`, and line breaks) and decodes common named entities. It does not execute HTML or load resources; unknown tags remain inert literal text. This intentionally applies the user's chosen typography uniformly, instead of honoring italics or colors embedded in a subtitle file.

Selection pauses playback immediately. A completed mouse selection or Shift-key selection opens the Meaning tab and makes one explanation request. Draft highlight changes stop an in-flight response but retain its phrase and answer until the new selection is committed. The Meaning heading follows the frozen request subject, never the live highlight or changing subtitle. Switching back to Transcript restores the previous playback state. Explanations include a natural translation and breakdown; there is no separate Translate action. Explain appears only before an answer, Try again after failure/interruption, and Stop during a request. A retry uses the original selected text and context. Network errors retain partial answers as incomplete, give a recovery action, and require an explicit retry.

## Selected player layout

The selected Native Inspector direction uses a neutral charcoal/blue-gray palette: background `#10151b`, inspector/transport `#171d25`, text `#e6eaf2`, muted text `#9aa7b5`, and blue accent `#429df5`. Keep the film dominant; do not restore the large logo banner, repeated title, permanent search settings, tutorial sentence, card counter, or status footer.

The native Mac titlebar contains the filename and two inspector buttons. Other platforms and instant fullscreen use a compact toolbar; fullscreen accounts for the Mac camera safe area. The right inspector is 27.5% of window width, bounded to 280–352 px. Transcript and Meaning tabs sit at its bottom. In windowed mode, a single 72 px transport bar spans the full window under the film and inspector. In either fullscreen mode it overlays only the video area, leaving the sidebar full-height and unobstructed. Showing or hiding controls keeps the video geometry fixed; subtitles clear the visible overlay.

Previous subtitle, Play/Pause, Next subtitle, and Replay subtitle are separate icon controls before the timeline. Previous/Next play the chosen cue once, then pause near its end, keeping its subtitle visible. Replay plays the current cue once, then pauses near its end, keeping the subtitle visible. A second Replay press stops at the current position and remains paused. Pending seek targets make repeated rapid steps advance through the track rather than repeating the same seek. Transcript row clicks also seek and pause. Keyboard shortcuts are Command/Ctrl–Left, Command/Ctrl–Right, and Command/Ctrl–R. Plain Left/Right seek five seconds and M toggles mute. The speed picker returns focus to playback after selection; Space on the closed speed control toggles playback. These shortcuts never consume search-field text.

The transcript follows the active cue until manually scrolled. Its search icon reveals the existing search and language controls. English/secondary previews use the greatest timing overlap with each primary row; this pairing does not alter either track's independent on-video timing or repair out-of-sync files. Meaning reuses the same functional learning component as the Study drawer, rather than maintaining a second explanation implementation.

Icons are the pinned, ISC-licensed Lucide SVGs in `shared/icons/lucide`; preserve their license. The runtime needs Qt's SVG image plugin, which the Mac installer deploys alongside the SecureTransport backend. Avoid adding handcrafted canvas glyphs or another icon family.

The transcript header has visible Primary and Secondary buttons for loading or replacing two independent tracks. The welcome screen uses a centered 640 px column, the selected A2 icon, Open video, and compact clickable rows under Continue watching and History. Finished videos leave Continue watching but retain their settings in History; their rows say Play again. Rows offer Mark as finished (or Mark unfinished) and Remove. File paths appear only in tooltips. The app icon master is `shared/branding/neden.png`; its native macOS bundle assets are `apps/desktop/macos/Assets.car` and `apps/desktop/macos/Neden.icns`.

The Explanation follow-up composer is the last row at the bottom of the pane. Its input starts at one line, grows to two lines, then scrolls internally. Send stays one line high, aligned to the bottom. Save flashcard sits beside the source phrase's Replay line action; these actions wrap in narrow panes, with save feedback directly beneath them.

Double-clicking the picture toggles the selected fullscreen mode; selectable subtitle text stays above that hit area. Hovering the subtitle area, including either track and the space between them, reveals Explain line for the primary cue, placed beside the text when it fits and above the stack otherwise; hovering alone never sends a request. Clicking it pauses and submits the entire multiline cue. Space and M work while read-only subtitles or explanations have focus, while search fields retain text entry. Clicking the picture returns keyboard focus to playback. Fullscreen controls reserve no video space.

Conversation controls use the same spacing and type tokens as the inspector. Keep the frozen phrase and source-cue disclosure separate from the scrollable conversation. Follow-up editing owns text keys; read-only answers must not consume playback shortcuts. Previewed subtitle appearance stays reversible until explicitly applied.

The explanation subject uses the plugin’s compact source-card treatment: a 15 px semibold white phrase, 1.4 line height, and quiet replay/disclosure actions on the sidebar surface, separated from the conversation by a thin rule. Do not use a large accent-colored heading or an eyebrow. Show the full-subtitle disclosure only when the selected phrase differs from its full cue.

The hover action belongs to the video overlay, outside the selectable text items. One passive video-level pointer handler measures the union of the entire subtitle area and button; moving between them must keep the action visible. Its position stays inside the video, and a 180 ms exit grace prevents flicker during small pointer or layout changes. Text selection retains its own pointer handling. Do not restore a narrow hover handler inside the text editor.

## Playback options and settings

Playback options contains five stable categories: Audio, Picture, Subtitles, Queue, and File info. Use `PlayerOptions.Page` names in menu routes rather than numeric positions. The selected category has an accent underline and a persistent label; keyboard navigation uses Qt's TabBar/TabButton behavior. Reset the panel's scroll position when changing category.

Keep adjustments to the current video here. Put persistent fullscreen, history and speed preferences in Settings → Playback; subtitle appearance and AI/services have their own Settings categories. Remember the most recently visited Settings category during the app session. Opening Settings must not apply unsaved service drafts or subtitle appearance previews.

Use `OptionsDialog` for shared dialog chrome, with a compact trailing Done button and an accessible close control. Use `SettingsGroup` to group related rows, `SettingsRow` to align labels and controls, and `TimingControl` for delays. Rows stack their labels above controls at narrow widths. Keep content scrollable while category navigation and closing controls remain visible. Track choices use labeled pickers, including Off, rather than repeating action buttons for every available track. Primary and secondary choices each keep their own delay and file-open action.

File info is a curated read-only view. Display resolution in pixels, sample rate in kHz, codec names and decoder status with explicit Unavailable values when metadata is missing. Keep raw backend objects out of the interface. `MediaDetails` owns this presentation separately from playback operations.

The transport bar remains focused on frequent playback actions. The native menu bar retains the less frequent adjustments; adding settings categories does not add another row of player buttons.

Design references consulted for this layout (20 October 2026):

- [Apple: Settings](https://developer.apple.com/design/human-interface-guidelines/settings) separates task-specific adjustments from general, infrequently changed preferences, and recommends stable pane navigation and restoring the last pane.
- [Apple: Toolbars](https://developer.apple.com/design/human-interface-guidelines/toolbars) recommends deliberate item selection, logical grouping and menu-bar access to toolbar commands. Applied here by keeping secondary configuration out of the transport bar.
- [Nielsen Norman Group: Tabs, Used Right](https://www.nngroup.com/articles/tabs-used-right/) recommends concise labels, clear selection, consistent behavior and a single visible row. Applied to the five playback categories and separate Settings categories.

## Flat surfaces

Group content with headings, spacing and occasional single separators rather than nested cards or bordered section boxes. Settings groups, explanation subjects, queue entries and study cards share their parent surface. Tabs use an underline instead of filled segments. Secondary action buttons are transparent at rest, with hover, pressed and keyboard-focus feedback; primary actions may retain an accent fill. Input fields and floating dialogs/word popovers keep their own visible boundaries because they represent editable controls or separate layers. Keep these exceptions shallow; do not place decorative boxes inside them.

## Keyboard customization

The shortcut editor uses searchable command rows, direct key recording, explicit conflict messages and per-command/all-command reset. Only overrides are persisted. This follows the discoverability and conflict-resolution patterns in [VS Code's keyboard editor](https://code.visualstudio.com/docs/configure/keybindings) and [IntelliJ's keymap editor](https://www.jetbrains.com/help/idea/configuring-keyboard-and-mouse-shortcuts.html). Native editing shortcuts remain available in text fields.

Floating word cards show the clicked form, the meaning here, a brief contextual note, word form (part of speech, base form and morphology), and optional Other senses and Other uses sections. Senses are distinct meanings of the lemma; uses are related expressions sharing the current sense. Each example has a translation and identifies any change of word form. Empty sections are hidden. Explain line is a separate, filled video-overlay action: either caption words or the button's footprint reveals it. The Explanation sidebar has a single close action in its top navigation.


## Sidebar motion

`SlidingSidebar` slides horizontally for 180 ms with cubic ease-out. Reserve the sidebar width immediately when opening and release it after closing, so the video resizes once per transition instead of on every frame. Reversing the command interrupts the slide at its current position. `MotionPreferences` reads macOS Reduce Motion and observes live accessibility changes; reduced motion settles immediately. Other platforms default to no animation until their accessibility preference is integrated.
