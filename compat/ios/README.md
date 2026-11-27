# iOS Native Shell (`compat/ios/`)

Thin iOS / iPadOS shell linking against `compat/common/` and `compat/engine/`.

## Planned Stack
- **Window & Input**: UIKit (`CAMetalLayer` / `CAEAGLLayer` + multi-touch aiming/swapping)
- **Rendering**: Metal / OpenGL ES (33 **Affinity blend modes** shaders)
- **Audio**: `libopenmpt` (`.mo3`) + `AVAudioEngine` / CoreAudio
- **Storage**: `UIDocumentPickerViewController` (folder access via security-scoped bookmarks to the user's PC *Zuma Deluxe* folder in Files / iCloud Drive, zero bundled PopCap assets)
