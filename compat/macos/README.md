# macOS Native Shell (`compat/macos/`)

Thin macOS desktop shell linking against `compat/common/` and `compat/engine/`.

## Planned Stack
- **Architecture**: Universal binary (`arm64` Apple Silicon + `x86_64` Intel)
- **Window & Input**: SDL2 / Cocoa (`NSOpenPanel` for selecting the PC *Zuma Deluxe* folder)
- **Rendering**: OpenGL / Metal (33 **Affinity blend modes** shaders)
- **Audio**: `libopenmpt` (`.mo3`) + CoreAudio (`AudioUnit` / `miniaudio`)
- **Packaging**: Self-contained `ZuCompleluxe.app` via `build_macos.command` (zero PopCap assets inside bundle)
