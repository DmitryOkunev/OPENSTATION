# feat(mobile): add OpenStation Mobile Android companion app

## What

Adds a universal Android companion app for OpenStation Max in `mobile/`.

The app is a native setup shell around the station's existing web UI:

- first-run screen asks for the station IP/host and port;
- checks `GET /api/status` before opening the panel, with a fallback to `/`;
- remembers stations in a local list and supports mDNS discovery (`_http._tcp.`);
- opens the full web panel in a WebView: all 7 sections, WebSocket, APK upload,
  downloads, JS dialogs;
- provides an error screen with retry/change-station actions;
- adapts to phone screens: scrollable top/bottom bars, responsive full/mini player,
  marquee for long track titles, swipe between sections while keeping the icons
  tappable.

## Why

The web panel is already the canonical UI (~180 KB JS + WebSocket). A native
rewrite would duplicate all sections and break on every firmware update. The
companion app keeps 100% parity with the station UI, works on different station
revisions and SoCs, and adds only a thin native shell for connection/errors/files.

## Scope / compatibility

- **App-only**: no firmware, daemon, web UI or station settings are changed.
- Android 6+ (minSdk 23), targetSdk 34, universal APK (no native libs).
- Station side: any OpenStation build exposing `/` and optionally `/api/status`.
- Supported station revisions: 0008/00052 (Intel), 00053 (Realtek/Unisoc);
  app is hardware-agnostic.
- Web UI additions are injected at runtime into the WebView, so the station's
  current 1.6.x UI works without reflashing.

## Testing

- `gradlew.bat assembleDebug` — success.
- `gradlew.bat testDebugUnitTest` — 11/11 tests (address parsing: IPv4,
  hostname, IPv6, full URL, ports, invalid input).
- `lintDebug` — 0 errors.
- APK installs on Android 9 / arm64 (Yandex Station Max).
- Local 360/320 px layout checks: no horizontal page overflow, scrollable bars,
  adaptive player, swipe switches active icon.
- APK is not committed; attach it to the GitHub Release.

## Notes

- The station panel has no password; the app is intended for a trusted LAN/VPN.
- HTTP cleartext is allowed for the station; self-signed HTTPS is rejected.
- Please confirm the project license before merging.
