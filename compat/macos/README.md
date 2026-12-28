# macOS Native Shell (`compat/macos/`)

Native macOS desktop host reusing `compat/common/`, `compat/native_runtime/`, and shared Clay/SDL2/OpenGL UI modules.

## Supported OS Range & Stack
- **Architectures**: `arm64` (Apple Silicon), `x86_64` (Intel), or Universal (`arm64;x86_64`)
- **Minimum OS**:
  - **Intel `x86_64` / Universal**: **macOS 10.14 Mojave** (`LSMinimumSystemVersion=10.14`; live-verified on `10.14.6` without Xcode/CLT/Homebrew)
  - **Apple Silicon `arm64`**: **macOS 11.0 Big Sur** (`LSMinimumSystemVersion=11.0`)
- **Maximum / Latest Tested OS**: **macOS 15 Sequoia / macOS 26 Tahoe** (no hard upper cap as long as OpenGL 2.1 Compatibility remains supported; live-verified on `14.8.9 Sonoma` Intel + `macos-15` Apple Silicon CI)
- **Cross-Version Intel Bundles**: When distributing an `x86_64` `.app` across macOS 10.14–15+, compile bundled Frameworks dylibs with `MACOSX_DEPLOYMENT_TARGET=10.14` (all 7 runtime dylibs checked via `otool -l` for `minos 10.14`)
- **Window & Input**: SDL2 + Cocoa Objective-C bridge (`NSOpenPanel`, `NSWorkspace`, dark mode appearance detection)
- **Rendering**: Desktop OpenGL 2.1 Compatibility (shared shaders with `#ifdef GL_ES` precision guards)
- **Runtime / AOT**: W^X `.zcaot` raw bundles loaded via `MAP_JIT` (`pthread_jit_write_protect_np` on `arm64`, `sys_icache_invalidate`) with automatic `zc_x86_patch_exec.c` interpreter fallback
- **Audio**: SDL2 Audio + dynamic `libopenmpt` (`.mo3` BGM)
- **Packaging**: Self-contained `ZuCompleluxe.app` (zero PopCap assets inside bundle)

## Build
```bash
# Install dependencies via Homebrew
brew install cmake pkg-config sdl2 freetype jpeg-turbo libpng giflib webp libopenmpt

# Build Full edition for current architecture
bash compat/macos/build_macos.sh --full

# Build Lite edition
bash compat/macos/build_macos.sh --lite

# Build Universal binary (Apple Silicon + Intel)
bash compat/macos/build_macos.sh --full --universal
```
