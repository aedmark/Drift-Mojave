<p align="center">
  <img src="Drift_icon.png" alt="Drift Mojave icon" width="128" height="128">
</p>

<h1 align="center">Drift Mojave</h1>

<p align="center">
  <strong>“What happens in the timeline, stays in the timeline.”</strong>
</p>

<p align="center">
  <a href="https://github.com/aedmark/Drift-Mojave/releases/tag/v2.7.0"><img src="https://img.shields.io/badge/version-2.7.0--mojave-feb504?style=flat&labelColor=28272f" alt="Version 2.7.0 Mojave"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-feb504?style=flat&labelColor=28272f" alt="License: GPL-3.0"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20%7C%20Windows%20%7C%20macOS%20%7C%20Android-feb504?style=flat&labelColor=28272f" alt="Platform: Linux | Windows | macOS | Android">
  <img src="https://img.shields.io/badge/interchange-Sony%20%2F%20MAGIX%20VEGAS%20(.veg)-feb504?style=flat&labelColor=28272f" alt="VEGAS Pro Interchange">
</p>

<p align="center">
  <a href="https://oopismcgoopis.com/drift-mojave/">Website</a> ·
  <a href="https://github.com/aedmark/Drift-Mojave/releases/tag/v2.7.0">Download v2.7.0</a> ·
  <a href="docs/ROADMAP.md">Roadmap</a> ·
  <a href="#building-from-source">Build from Source</a>
</p>

---

**Drift Mojave** is a high-velocity, cross-platform fork of [Drift](https://github.com/CutWire-Studios/Drift) built for editors who want native **Sony / MAGIX VEGAS Pro (`.veg`)** compatibility, edit-friendly **Apple ProRes 422** intra-frame workflows, and classic VEGAS timeline muscle memory—paired with Drift's GPU compositor, 3D scene layers, on-device Whisper AI, beat-matched music remixing, and MCP agent automation.

No subscriptions, no accounts, no watermarks, no cloud lock-in.

---

## Download Prebuilt Binaries (`v2.7.0`)

| Platform | Package | Link |
|---|---|---|
| **Linux (x86_64)** | AppImage + `.zsync` | [Drift-2.7.0-x86_64.AppImage](https://github.com/aedmark/Drift-Mojave/releases/download/v2.7.0/Drift-2.7.0-x86_64.AppImage) · [`.zsync`](https://github.com/aedmark/Drift-Mojave/releases/download/v2.7.0/Drift-2.7.0-x86_64.AppImage.zsync) |
| **Windows (x64)** | Installer (`.exe`) | [Drift-Setup-2.7.0-x64.exe](https://github.com/aedmark/Drift-Mojave/releases/download/v2.7.0/Drift-Setup-2.7.0-x64.exe) |
| **Windows (x64)** | Portable Archive (`.zip`) | [Drift-Portable-2.7.0-x64.zip](https://github.com/aedmark/Drift-Mojave/releases/download/v2.7.0/Drift-Portable-2.7.0-x64.zip) |
| **macOS (Apple Silicon)** | Disk Image (`.dmg`) | [Drift-2.7.0-arm64.dmg](https://github.com/aedmark/Drift-Mojave/releases/download/v2.7.0/Drift-2.7.0-arm64.dmg) |
| **Verification** | Checksums | [SHA256SUMS](https://github.com/aedmark/Drift-Mojave/releases/download/v2.7.0/SHA256SUMS) |

---

## What Makes Mojave Different

### 1. Native Sony / MAGIX VEGAS Pro Binary Interchange (`.veg`)
Open and edit VEGAS Pro projects directly inside Drift Mojave without intermediate XML or EDL exports:
- **In-Engine Compound RIFF Binary Parser**: Reads VEGAS 14–21 `.veg` streams natively (`VegasReader`).
- **Sample-Accurate Timing**: Translates VEGAS 100ns internal ticks to microsecond timeline positions.
- **Nested Timelines & Project Nesting**: Imports nested `.veg`, `.drift`, or `.json` timelines onto the active timeline as reusable `Composite` clips.
- **Titles, Generators, FX, Pan/Crop & Overlays**: Extracts RTF titles, Credit Roll text with full-height roll-up scroll, built-in VEGAS Media Generators mapped to native generators, RGBA still-image overlays (`Image` clips with alpha), Levels (mapped to Drift's built-in `color.grade` `curveMaster`), 3-Way Color Corrector, Vignette, Softlight & Starburst Glow, Sharpen FX, Event Pan/Crop motion, Event Levels, Subclip offsets, Velocity & Track Envelopes, Event Fade Curve Shapes, Audio Normalize Gain & ExpressFX, Bezier Masks, Event Mute/Lock flags, Video Track Solo/Mute compositing, Blend Modes & Opacity, Markers, and Regions—with pre-Glaze Mojave v35 save compatibility.
- **Event Grouping & Companion Linking**: Reconstructs symmetric multi-track audio/video link groups (`G` / `U` / `Ctrl+Shift+U`).

### 2. Lossless Stream Copy, Long-GOP Smart Render & Apple ProRes 422 Pipeline
- **GOP I/P/B Timeline Visualization & Keyframe Snapping**: Demux-only cached GOP indexer (`GopIndex` + `GopIndexStore`) renders zoom-adaptive keyframe/P/B tick overlays and cut-safety indicators on timeline tracks, with magnetic keyframe snapping and playhead keyframe stepping.
- **Multi-Segment Lossless Stream Copy**: Cuts and joins unmodified H.264, HEVC, AV1, VP9, MPEG-2, and ProRes streams (`MP4`/`MKV`/`MOV`) at keyframe boundaries (`previous`/`next`/`strict` alignment) with PTS/DTS rebasing and zero re-encoding.
- **Long-GOP & ProRes Smart Render**: Copies untouched interior H.264, H.265/HEVC, and Apple ProRes 422 GOPs straight through while re-encoding only partial boundary GOPs and composited/effected spans.
- **Zero-Prompt Intra-Frame Detection, Broadcast `.mxf` & ProRes Batch Transcoder**: Automatically recognizes ProRes, DNxHD/HR, FFV1, and uncompressed codecs; software-decodes XDCAM HD422 `.mxf` dual-mono PCM; parallel batch ProRes 422 transcoder with subdirectory collision protection and automatic timeline relinking.

### 3. Classic VEGAS Pro Timeline Muscle Memory & Multi-NLE Keymaps
- **Multi-NLE Keymap Presets**: Ships with **VEGAS Pro** as the Mojave default alongside **Drift Classic**, **Premiere Pro**, **DaVinci Resolve**, **Final Cut Pro**, **CapCut**, **Kdenlive**, and **Shotcut** in Settings.
- **Drag-to-Crossfade & Curve Shapes**: Overlap clips to create transitions with 6 curve shapes (*Linear*, *Smooth/Spline*, *Fast*, *Slow*, *Sharp*, *Hold*).
- **Elastic Time-Stretching, Razor Split & 4-Up Slip Monitor**: `Ctrl+drag` clip edges to stretch with SoundTouch pitch preservation; tap `S` for cursorless split; `Alt+drag` to slip source bounds with a live 4-up preview (`Prev Out`, `Slip In`, `Slip Out`, `Next In`); `D` cycles *Select → Cut → Slip → Roll (`Shift+R`) → Slide (`Shift+Y`)*.
- **Main-Timeline J/K/L Shuttle, Frame Ruler, Waveform Zoom & Wheel Zoom**: Variable shuttle (`±1x` to `±8x` with reverse frame stepping and a clickable preview transport speed pill), VEGAS waveform zoom (`Shift+Up`/`Down`, `0.25x`–`16.0x`), frame-level timeline ruler ticks, mouse-wheel zoom, arrow-key frame jog, `Shift+B` Dynamic RAM Preview in the default keymap, Auto-Ripple track envelope shifting, and desktop track header blend-mode & `FX N` badges.
- **Expanded Edit Mode (`F5`)**: A/B roll split-track cut inspection with `-1f / +1f` cut trimming.
- **Event Lock (`Alt+Shift+L`), Event Mute (`Alt+Shift+Q`) & Frame Quantize (`Alt+F8`)**.
- **Catch-Up Frame Skipping & Headless Benchmark**: Drops disposable H.264/HEVC non-reference packets when catching up past a 4-frame safety margin, throttles read-ahead on decoder-bound clips, exposes `perf_stats` via MCP, and runs `drift --headless --bench [--json]`.

### 4. Pro Audio, Mixing & Beat-Matched Music Auto-Remix
- **Beat-Matched Music Auto-Remix**: Automatically re-sequences music beds to hit a target duration using beat detection, 12-bin chroma + log-spectral timbre similarity, 4-beat context matching, and 20 ms equal-power crossfades without changing pitch or tempo (`Remix to duration…` / `remix_clip` MCP).
- **Track & Clip Automation Envelopes**: Track Volume (`Shift+V`), Pan (`Shift+P`), Composite Level (`Alt+Shift+V`), Mute (`Alt+Shift+M`), and interactive on-clip Audio Gain Envelopes—all supporting Bezier curve presets (*Linear*, *Smooth*, *Fast*, *Slow*, *Sharp*, *Hold*).
- **Audio Switches, Pitch & Peak Normalize**: Top-edge clip opacity/gain drag handles, Pitch Shift (`Alt+Shift+=`/`-`), Lock Pitch to Stretch, Invert Phase, Channel Modes, and Peak Normalize (`Shift+N`).
- **Sub-Buses, Live EQ Curve, FX Bypass, Stem Export & EBU R128 Loudness**: Cycle-guarded bus-to-bus routing, interactive 3-band EQ frequency response curve with draggable handles (`0.0 dB` snap, double-click reset), right-click `FX` bypass toggles on track/bus/Master mixer strips, multi-track/bus/master WAV stem export, live ITU-R BS.1770 LUFS metering, and target loudness mastering (`-14`, `-16`, `-23` LUFS with `-1.0 dBTP` ceiling).

### 5. Chapters, Metadata, Standalone Extract & Unified Batch Queue
- **Live Video Scopes HUD & 8 VEGAS-Style Generators**: Dockable Rec.709 RGB/Luma Histogram, Luma Waveform, RGB Parade, Vectorscope, and 8 generators (SMPTE Color Bars, Solid Color, Color Gradient, Credit Roll, Timecode Burn-In, Checkerboard, Grid/Safe Zones, Film Grain).
- **Container Chapter Import & Virtual Slicing**: Reads embedded MKV/MP4/MOV chapters into timeline bookmarks or regions, slices timelines virtually at point bookmarks without splitting clips, and exports metadata to YouTube TXT, `;FFMETADATA1`, Matroska XML, OGM, CSV, JSON, and VEGAS TSV.
- **Standalone Project / Sequence Extraction & Unified Batch Queue**: Extracts selected clips, regions, work areas, or chapters into a re-zeroed independent sequence tab or standalone `.drift` project, and queues batch exports across regions, chapters, clips, or adjustable SceneDetect shots with automatic Lossless-to-Smart-Render fallback.
- **Project Packager ("Collect & Archive"), Batch Relinker & Consolidation**: Non-destructive folder archive (`File -> Collect & Archive…`, `archive_project` / `cancel_archive` MCP tools) writing `<Project>.drift` next to categorized media subfolders (`Video/`, `Audio/`, `Images/`, `Derived/`, `Other/`) with used-media-only pruning, optional lossless stream-copy trimming with handles, and sibling auto-relink when moved; plus async NAS-safe recursive missing-media scanner (`RelinkMediaDialog`) with auto-prompt on project open, Smart Bin Filters, *Remove Unused Media*, and *Consolidate Project Media*.
- **Bidirectional Round-Trip Interchange**: FCPXML and OTIO export parity covering audio gain/volume, video opacity & static transforms, constant speed & reverse (`timeMap` / `LinearTimeWarp`), and text/title clips, alongside `.edl` and `.txt` export.

> See **[docs/ROADMAP.md](docs/ROADMAP.md)** for the full tier-by-tier changelog from `v1.0.0` through `v2.7.0`.

---

## Honest Limits

- **Proprietary VEGAS Plugins**: DirectShow / OFX third-party VEGAS plugins that have no built-in Drift equivalent are skipped safely rather than emulated; core VEGAS Levels, 3-Way Color Corrector, Vignette, Glow, Sharpen, Pan/Crop, envelopes, blend modes, and generators are translated.
- **External Media Files**: `.veg` project files store timeline structure and paths, not embedded raw video; if source media moved drives, Drift Mojave probes `Transcodes_ProRes/` and adjacent folders automatically or lets you relink missing media in the bin.
- **Lossless & Smart Render Scope**: Lossless Stream Copy requires compatible codec/container parameters and snaps cuts to keyframe boundaries (`previous`, `next`, or `strict`); H.264, H.265/HEVC, and Apple ProRes 422 Smart Render stream-copy untouched interior GOPs while re-encoding boundary GOPs and composited, speed-ramped, or effected spans.

---

## Building from Source

### Prerequisites
- **C++23** compiler (GCC 13+, Clang 16+, or MSVC 2022 17.8+)
- **CMake** 3.21+ and **Ninja**
- **Qt 6.11+** (`Quick`, `QuickControls2`, `Multimedia`, `OpenGL`, `Widgets`, `Concurrent`, `Svg`, `Xml`)
- **FFmpeg 6.0+** (`libavcodec`, `libavformat`, `libavutil`, `libswscale`, `libswresample`)

```bash
git clone https://github.com/aedmark/Drift-Mojave.git drift-mojave
cd drift-mojave

cmake -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DDRIFT_BUILD_TESTS=ON

cmake --build build --target drift -j$(nproc)
ctest --test-dir build --output-on-failure
./build/drift
```

---

## License & Heritage

Drift Mojave is open-source software licensed under the **GNU General Public License v3.0** ([GPL-3.0](LICENSE)).

Forked with gratitude from [Drift](https://github.com/CutWire-Studios/Drift) by CutWire Studios.
