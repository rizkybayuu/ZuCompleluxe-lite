# iOS / iPadOS Native Shell (`compat/ios/`)

Unified single-app iOS/iPadOS shell reusing `compat/common/`, `compat/native_runtime/`, and shared Clay UI.

## Supported OS Range & Stack
- **Architectures**: `arm64` (iPhone & iPad; unsigned/sideloadable `.ipa` for device, `arm64` `.app` for Simulator)
- **Minimum OS**: **iOS / iPadOS 13.0** (`MinimumOSVersion=13.0`)
- **Maximum / Latest Tested OS**: **iOS / iPadOS 18 / 26** (latest — no hard upper cap; verified on `macos-15` Xcode/iOS Simulator)
- **Window & Input**: UIKit + `CAEAGLLayer` (`EAGLContext` OpenGL ES 2.0) + multi-touch aiming/shooting + two-finger/button ball swap
- **Runtime / Zero-JIT Policy**: Stock non-jailbroken iOS automatically runs in strict **W^X Zero-JIT mode** (`zc_x86_patch_exec.c` + native C blitter/WebP acceleration). When `CS_DEBUGGED` is detected (AltJIT, SideStore, StikJIT, Xcode debugger, or Simulator), `.zcaot` bundles activate via `MAP_JIT`
- **Audio**: CoreAudio `AudioQueue` (`AudioToolbox`) + optional embedded `libopenmpt`
- **Storage**: `UIDocumentPickerViewController` with persistent security-scoped bookmarks + Files app sharing (`UIFileSharingEnabled=YES`, zero bundled PopCap assets)

## Build
```bash
# Unsigned device .ipa (sideload via AltStore, SideStore, Sideloadly, TrollStore, or Xcode)
bash compat/ios/build_ios.sh --full --device

# iOS Simulator .app (launch with xcrun simctl)
bash compat/ios/build_ios.sh --full --sim
```
