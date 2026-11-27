# Linux Native `x86_64` Runtime & `.AppImage` (`compat/linux/`)

Zero Wine, zero Box64, zero runtime JIT (`0 RWX`) compatibility layer running retail 32-bit x86 *Zuma Deluxe* (`Zuma.exe`) and all ZuCompleluxe sidecar DLLs natively on Linux `x86_64`.

## Architecture
- **Desktop GUI (`zucompleluxe-gui`, `zuma_linux_gui.c`)**:
  - Default entry point when double-clicking the `.AppImage` (`780x756` stacked `< 1040px` / side-by-side `>= 1040px`, window title `"ZuCompleluxe"` / `"ZuCompleluxe Lite"`, `17` Full / `13` Lite sidecars). Renders the shared `nicbarker/clay` UI over SDL2 + OpenGL ES 2.0 / GL 2.1 (`zc_clay_gles.c` + 1:1 pixel-hinted 5-strike FreeType2 `zc_font_atlas_ft.c`) with Windows-exact menu bar (separators, right-aligned shortcuts, `Theme` & `Auto-Update` submenus), Light/Dark/System themes, Full-Game / Patch-Only modes, Official/Legacy extra spheres selector, customizable `App Name:` (`<App Name>.AppImage`), inline `W x H` & component toggles, interactive About dialog (`Developer: Rizky Bayuu` with clickable GitHub & GitLab vector icons), Preferences, Presets, Diagnostic Console (`Copy`/`Clear`), on-demand Auto-Root escalation (`pkexec` / `kdesu`) for protected folders & AppImage self-updates, one-click **Patch Zuma Deluxe**, **Restore Original**, **Launch Game** / **Quit Game**, and `.desktop` launcher creation.
- **Pre-Launch Module & Dependency Checker (`zuma_linux_checker_ui.c`)**:
  - Launched automatically by `zucompleluxe-runner` (unless `--skip-checker` is passed or `zumadllchecker.dll=0` in `properties/zucomplexconf.ini`) in a fixed `656x616` window titled `"ZuCompleluxe v0.8.0.1 - Module & Dependency Checker"` with the extracted Zuma icon: displays PE version/publisher metadata, patched resolution/aspect ratio, `Developer: Rizky Bayuu` with clickable GitHub & GitLab vector icons, and interactive `[Sidecars]` toggles matching Windows `zumadllchecker.dll`.
- **Standalone Game `.AppImage` Builder (`zc_zuma_appimage_builder.c`) & CLI Patcher (`zuma_linux_patcher.c`)**:
  - Dynamically patches any retail/publisher `Zuma.exe` in pure C, scales custom-resolution assets, deploys sidecars/assets into the game directory (`Full-Game` or `Patch-Only`), preserves non-destructive `bak/` restore state, compiles `Zuma.exe` into a W^X ELF64 shared library (`libzuma_aot.so`) via `zc_aot_compiler`, extracts `RT_ICON` (`zuma_icon.png`), and packages a **completely standalone native `<App Name>.AppImage`** inside the game folder (default `<game_dir>/Zuma Deluxe.AppImage`, customizable via GUI `App Name:` or CLI `--name`), mirroring into `~/.local/share/ZuCompleluxe/apps/` when the game lives on a `noexec`/NTFS mount and optionally installing an XDG `.desktop` entry.
- **Runner (`zucompleluxe-runner`, `zuma_linux_runner.c`)**:
  - Loads `libzuma_aot.so` + Win32/DirectDraw/DirectSound/BASS compatibility shim (`compat/native_runtime/`), presents frames via hardware-accelerated SDL2 (`SDL_PIXELFORMAT_ABGR8888`, resizable aspect-preserved letterboxing + `F11` / `Alt+Enter` borderless fullscreen), syncs 32-bit ARGB custom game cursors (`SDL_CreateColorCursor`), maps keyboard/mouse/wheel events, dispatches external URLs via `xdg-open`, and supports headless smoke testing (`--headless-frames N --dump-ppm`).
- **Audio (`zc_audio_sdl2.c`)**:
  - 8-slot `.mo3` tracker playback via runtime `dlopen("libopenmpt.so.0")` + 256-voice interpolated DirectSound stereo SFX mixer outputting float32 audio through SDL2 Audio (PipeWire / PulseAudio / ALSA).

## Prerequisites

### Void Linux (`x86_64` glibc)
```bash
sudo xbps-install -S gcc cmake pkg-config SDL2-devel freetype-devel MesaLib-devel libwebp-devel libjpeg-turbo-devel libpng-devel giflib-devel zlib-devel libopenmpt squashfs-tools
```

### Debian / Ubuntu (`x86_64`)
```bash
sudo apt install build-essential cmake pkg-config libsdl2-dev libfreetype-dev libgles-dev libwebp-dev libjpeg-dev libpng-dev libgif-dev zlib1g-dev libopenmpt0 squashfs-tools
```

## Build & `.AppImage` Usage
```bash
# Optional non-root Void Linux header bootstrap (auto-invoked by build_linux.sh if SDL2/giflib -devel headers are missing):
bash compat/linux/setup_void_local_deps.sh

# Build both Full (122M) and Lite (7.5M) clickable .AppImage bundles
# (auto-builds in /tmp/zc_linux_build if repo sits on non-exec NTFS and copies executables to ~/ZuCompleluxe-Linux/):
bash compat/linux/build_linux.sh --all --appimage

# Double-click or run with no arguments to open the Desktop GUI:
~/ZuCompleluxe-Linux/ZuCompleluxe.AppImage

# Run without FUSE installed (e.g., containers / WSL 2):
./compat/linux/build/ZuCompleluxe.AppImage --appimage-extract-and-run --version

# CLI Patch + AOT ELF64 + Standalone Zuma Deluxe.AppImage (+ optional custom --name / --install-desktop):
~/ZuCompleluxe-Linux/ZuCompleluxe.AppImage patch ~/Games/ZumaDeluxe --full-game --res 1200x675 --install-desktop

# Launch patched standalone game directly (shows Pre-Launch Checker unless --skip-checker):
~/Games/ZumaDeluxe/"Zuma Deluxe.AppImage"

# Headless smoke test (no X11/Wayland display needed; skips checker):
~/Games/ZumaDeluxe/"Zuma Deluxe.AppImage" --headless-frames 10 --timeout 120

# Restore clean original game (removes standalone .AppImage, mirrors, libzuma_aot.so, and patch assets):
~/ZuCompleluxe-Linux/ZuCompleluxe.AppImage restore ~/Games/ZumaDeluxe
```

See [docs/LINUX_COMPAT_BLUEPRINT_AND_HANDOFF.md](../../docs/LINUX_COMPAT_BLUEPRINT_AND_HANDOFF.md) for the complete technical architecture, VoidHostX64 environment notes, and live testing checklist.
