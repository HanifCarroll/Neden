# Neden app icon

`neden.png` is the project's app icon: an inset white lowercase n on an azure rounded-square tile centered on Apple's 824×824 macOS app-icon grid inside a 1024×1024 canvas. It was generated with OpenAI's image-generation tool for Neden.

The desktop app embeds this PNG for its welcome screen (and non-macOS window icon). On macOS, the bundle ships `apps/desktop/macos/Assets.car` (`CFBundleIconName = Neden`) and `apps/desktop/macos/Neden.icns` (`CFBundleIconFile = Neden`) so IconServices renders the same native icon while launching, running, and browsing in Finder. `scripts/make_macos_icon.swift` keeps `neden.png` unchanged, compiles a full-bleed opaque `Neden.icon` Icon Composer bundle into `Assets.car` (`IconImageStack` plus macOS 13+ fallback renditions) so macOS 26/27 does not place the icon inside a gray container, and writes a full 10-size `Neden.icns` via `iconutil` with near-opaque interior alpha snapped to 255. To regenerate both macOS icon files from the master PNG (requires full Xcode for `xcrun actool`; ordinary builds use the committed files), run `swift scripts/make_macos_icon.swift` (pass `--normalize-master` if updating `neden.png` from an unaligned source image).

Exploration sheets are not runtime assets and are not stored in this repository.
