# Drift Mojave Roadmap

**Drift Mojave** builds on Drift's GPU-native timeline, AI tooling, and agentic MCP engine to deliver the tactile speed and project interchange of classic **Sony / MAGIX VEGAS Pro** without cloud lock-in or subscriptions.

---

## Shipped in v1.0.0 (`Mojave`)

- **Native `.veg` Interchange**: Compound RIFF binary reader (`VEGAS` 14–21) importing video/audio events, RTF titles/text, nested timelines, Levels / Color Corrector / Vignette / Softlight Glow / Sharpen FX, Event Pan/Crop, markers, regions, track mute/solo/volume/pan, and event link groups.
- **Edit-Friendly Intra-Frame Pipeline**: Automatic detection for ProRes, DNxHD/HR, FFV1, and uncompressed codecs plus background batch ProRes 422 transcoding with collision-safe subdirectory preservation and automatic timeline relinking.
- **Core VEGAS Timeline Muscle Memory**:
  - Drag-to-crossfade automatic overlap transitions with 6 fade/transition curve shapes
  - Elastic time-stretching (`Ctrl+drag` edges) with SoundTouch pitch preservation
  - Cursorless split (`S`), Slip tool (`Y` / `Alt+drag`), and interactive clip **Velocity Envelopes** (-100% reverse, 0% freeze, up to 1000%)
  - 3-mode **Auto-Ripple** (`Ctrl+L`), **Event Grouping** (`G` / `U` / `Ctrl+Shift+U`), and **Multi-Take Switching** (`T` / `Shift+T`)
  - Dynamic **Preview Quality** scaling (`Auto` / `Full` / `Half` / `Quarter` / `Eighth`) and Multicam punching window (`Ctrl+Shift+C`)

---

## Tier 1 — High-Impact Timeline & Editing Muscle Memory (`v1.1.0`)

Status: **Shipped in `v1.1.0`**

1. **Track Envelopes (Automation Lanes)** — ✅ Implemented (`v1.1.0`)
   - Timeline-level automation curves directly on track lanes:
     - **Audio Volume Envelope** (`Shift+V`)
     - **Audio Pan Envelope** (`Shift+P`)
     - **Video Composite Level Envelope** (`Alt+Shift+V`)
     - **Track Mute Envelope** (`Alt+Shift+M`, stepped hold automation)
   - Live evaluation during both playback and export (`AudioMixer` & `FrameCompositor`).
2. **Direct Top-Edge Clip Handles** — ✅ Implemented (`v1.1.0`)
   - Drag the upper edge of visual clips directly on the timeline to adjust **Video Opacity** (`0–100%`) and the upper edge of audio clips to adjust **Audio Event Gain** (`-inf` to `+6.0 dB`) with live waveform amplitude scaling.
3. **Audio Event Switches & Pitch Shifting** — ✅ Implemented (`v1.1.0`)
   - Per-clip **Pitch Shift** (`-24` to `+24` semitones, `Alt+Shift+=` / `Alt+Shift+-`) and **Lock Pitch to Stretch** toggle via Drift's SoundTouch retimer.
   - **Auto-Normalize** (`Shift+N`) peak scanner, **Invert Phase**, and **Stereo Channel Modes** (*Stereo*, *Left Only*, *Right Only*, *Combine Mono*, *Swap Channels*).
4. **Roll & Slide Trimming + VEGAS `D` Tool Cycle** — ✅ Implemented (`v1.1.0`)
   - **Roll Edit** (`Shift+R`) to simultaneously trim an edit cut between touching clips in one atomic step.
   - **Slide Edit** (`Shift+Y`) to reposition a clip between touching neighbors while adjusting adjacent out/in points symmetrically.
   - **`D` Key Edit Tool Cycle** through *Select -> Cut -> Slip -> Roll -> Slide*.

---

## Tier 2 — Pro Mixing, Compositing & Multi-Clip Workflows (`v1.1.0`)

Status: **Shipped in `v1.1.0`**

1. **Audio Sub-Buses, Aux/FX Sends & Integrated LUFS Metering**
   - Route multiple tracks into named stereo **Submix Buses** with dedicated per-bus FX racks, **Pre/Post-Fader Aux Sends**, and real-time EBU R128 Momentary / Short-Term / Integrated **LUFS loudness meters**.
2. **Video Track FX Rack, Master Video Output FX & Track Motion**
   - Persistent per-track **Video Track FX** chains and global **Master Video Output FX**.
   - **Parent/Child Track Compositing** (*Multiply (Mask)*, *Add*, *Difference*) and **3D Track Motion** keyframes above clip-level Pan/Crop.
3. **Inline Multicamera Take-Switching Mode (`Alt+Shift+C`)**
   - Create a multi-take multicamera clip from selected video clips, toggle split-grid live camera tiles directly inside the main preview monitor, and punch live cuts (`1–9` or click) into `ClipTake` events on the fly.

---

## Tier 3 — Finishing, I/O & Deeper `.veg` Interchange (`v1.1.0`)

Status: **Shipped in `v1.1.0`**

1. **Batch Render by Regions**
   - First-class timeline **Regions** (`Alt+Shift+R`) and one-click multi-file export across regions using configurable filename templates (`{Project}_{Region}_{Index}.{ext}`), codecs, and preset profiles.
2. **Dedicated Trimmer Window (`Alt+Shift+T`) & Dynamic RAM Preview (`Shift+B`)**
   - Dedicated dual-shuttle **Trimmer** window for subclipping (`I`/`O`, `J`/`K`/`L`, `Video+Audio` / `Video Only` / `Audio Only` -> Insert / Overwrite to timeline) and `Shift+B` **Dynamic RAM Preview** wired into range bakes for stutter-free looped playback of heavy FX sections.
3. **Deeper `.veg` Binary Interchange**
   - Direct extraction of VEGAS **Regions**, **Volume/Pan/Composite/Mute Track Envelopes**, **Bezier Mask** paths, and per-track **Audio FX** parameters from `.veg` project streams.

---

## Tier 4 — Pro Finishing, Media Generators, Subclips & Bidirectional Interchange (`v1.2.0`)

Status: **Shipped in `v1.2.0`**

1. **Tier 4A — Expanded Timeline & Editing Power Tools**
   - **Expanded Edit Mode (`F5`)**: A/B roll split-track & dual-frame cut inspection overlay with `-1f / +1f` cut trimming.
   - **Event Lock (`Alt+Shift+L`) & Event Mute (`Alt+Shift+Q`)**: Per-clip lock flag protecting individual events from move/trim/split/delete and quick mute toggling.
   - **Quantize to Frames (`Alt+F8`) & Snapping Granularity**: Toggleable frame-boundary quantization plus independent `snapToGrid`, `snapToMarkers`, and `snapToEvents` controls.
2. **Tier 4B — Media Generators, Subclips & Project Media Bin Upgrades**
   - **VEGAS-Style Media Generators**: Built-in generators for *SMPTE Color Bars*, *Color Gradient*, *Scrolling Credit Roll*, *Timecode Burn-In Overlay*, and *Solid Color Matte*.
   - **Create Subclip in Media Bin (`U` in Trimmer / Timeline Context Menu)**: Save reusable in/out subclip items directly into the Media Bin.
   - **Smart Bin Filters & Media Usage Audit**: Filter by *All*, *Unused*, *Unconverted / Long-GOP*, *Missing*, or *Subclips*, view per-asset usage counts, and *"Select Timeline Events Using Media"*.
3. **Tier 4C — Audio & Video Finishing (Clip Audio Gain Envelopes, Bus Routing & Stem/Smart Export)**
   - **Per-Clip Audio Gain Envelopes**: Keyframed per-clip volume envelope point authoring (`clipVolumeEnvelopePoints` / add / move / remove / clear).
   - **Bus-to-Bus Routing & Stem Export**: Cycle-guarded `AudioBus::outputBusId` routing in `AudioMixer` and one-click multi-track / sub-bus WAV stem export (`exportAudioStems`).
   - **Smart Render (No-Recompress Pass-Through)**: Segment analyzer (`Exporter::findSmartRenderSegments`) identifying matching unmodified intra-frame Apple ProRes 422 `.mov` segments eligible for zero-generation pass-through.
4. **Tier 4D — Two-Way Interchange & Deeper `.veg` Import Parity**
   - **Bidirectional Timeline Export**: `TimelineExporter` exporting active sequences to `.fcpxml` (Final Cut Pro XML), `.edl` (CMX 3600 EDL), `.otio` (OpenTimelineIO), and `.txt` (VEGAS Marker/Region TSV).
   - **Deeper `.veg` Import Parity**: Parse per-event lock/mute flags, event velocity envelopes, track composite blend modes, and VEGAS Media Generator chunks.

---

## Tier 5 — Multi-NLE Keymap Presets, True Smart Render, Project Nesting & Loudness Mastering (`v1.3.0`)

Status: **Shipped in `v1.3.0`**

1. **Multi-NLE Keymap Presets (VEGAS Pro Default)**
   - Built-in conflict-free keymap switcher in Settings (`VEGAS Pro`, `Drift Classic`, `Premiere Pro`, `DaVinci Resolve`, `Final Cut Pro`, `CapCut`, `Kdenlive`, `Shotcut`).
2. **Tier 5A — Interactive On-Clip Audio Gain Envelope (`TimelineAudioGainEnvelope`)**
   - Direct Canvas gain curve and draggable dB/gain nodes on audio and embedded-audio video clips (`0–200%` with unity `0 dB` magnetic detent, double-click add, right-click delete).
3. **Tier 5B — True Zero-Generation Smart Render Pass-Through**
   - In-process `AVPacket` stream-copy muxing inside `Exporter::run` for qualifying unmodified Apple ProRes 422 `.mov` segments with seamless fallback for composited segments.
4. **Tier 5C — Project Nesting (`.drift` / `.veg` / `.json` as a Clip)**
   - Import another Drift `.drift` bundle, VEGAS `.veg` project, or `.json` project directly onto the active timeline as a nested `Composite` clip with full asset and sub-sequence remapping.
5. **Tier 5D — Target EBU R128 Loudness Normalization**
   - Optional automatic Integrated LUFS mastering (`-14 LUFS`, `-16 LUFS`, `-23 LUFS`) with `-1.0 dBTP` True Peak limiting across full video exports, audio-only renders, and multi-track/bus WAV stems.

---

## Tier 6 — Video Scopes, Envelope Curve Shapes, Generators & Media Consolidation (`v1.4.0`)

Status: **Shipped in `v1.4.0`**

1. **Tier 6A — Live Video Scopes Overlay (`VideoScopesOverlay`)**
   - Dockable preview HUD displaying Rec.709 RGB + Luma Histogram, Luma Waveform, RGB Parade, and Vectorscope with clipping & average luminance telemetry.
2. **Tier 6B — Automation Envelope Curve Interpolation Shapes**
   - Per-node curve presets (*Linear*, *Smooth/Spline*, *Fast*, *Slow*, *Sharp*, *Hold/Step*) on both timeline track automation envelopes (`TimelineTrackEnvelope`) and on-clip audio gain envelopes (`TimelineAudioGainEnvelope`), evaluated continuously by `KeyframeTrack` and rendered smoothly on the timeline Canvas.
3. **Tier 6C — Additional VEGAS-Style Media Generators**
   - Expanded `mediaGeneratorCatalog()` with *Checkerboard Pattern*, *Calibration Grid & Safe Zones* (90% Title Safe / 93% Action Safe), and *Film Grain / Noise Texture*.
4. **Tier 6D — Unused Media Sweep, Consolidation & Live ProRes Progress**
   - Undoable one-click `removeUnusedMedia()` and `consolidateProjectMedia()` directly from the Media Bin filter/tools menu, plus a live ProRes 422 transcode progress dialog (`VegasTranscodeDialog`) and clickable header badge.

---

## Tier 7 — Broadcast Timing, Auto-Sync, Event Attributes & Finishing Workflows (`v1.5.0`)

Status: **Shipped in `v1.5.0`**

1. **Tier 7A — True Fractional Frame Rates & Broadcast Timecode (`23.976` / `29.97` / `59.94`)** — ✅ Implemented on `main`
   - Rational project frame rate (`fpsNum`/`fpsDen`) across `Project`, `.veg`/OTIO/EDL/Kdenlive/Resolve interchange, `Exporter`, `BakeWriter`, `PlaybackEngine`, and timeline quantization, plus SMPTE Drop-Frame (`;`) / Non-Drop-Frame (`:`) timecode formatting and project setup presets.
2. **Tier 7B — Audio Waveform Auto-Sync (Dual-System & Multicam)** — ✅ Implemented on `main`
   - Synchronize 2+ selected clips by audio waveform using FFT cross-correlation for sample-accurate alignment, with negative-start shift-all-right protection, optional auto-group/link (`Align and Group`), and camera scratch-audio muting (`Align, Group, and Mute Camera Scratch Audio`).
3. **Tier 7C — Selective "Paste Event Attributes…" & Reusable FX Chains** — ✅ Implemented on `main`
   - Expanded `PasteAttributesDialog` and `AppController::pasteAttributes()` with Color Grade only, Velocity Envelope, Audio Switches & Pitch, and Event Switches, plus batch `applyEffectPresetToSelection()` and timeline context menu actions.
4. **Tier 7D — Classic VEGAS Audio Finishing (Track Channel Strip & Auto-Ducking)** — ✅ Implemented on `main`
   - One-click per-track VEGAS Channel Strip (`utility.gate` + `utility.eq` + `utility.compressor` with Default, Dialogue Cleanup, Broadcast Voiceover, and Music Bed presets) and Dialogue Auto-Ducking writing editable volume-envelope keyframes from any driver track.
5. **Tier 7E — Large-Timeline Ergonomics & Render Queue** — ✅ Implemented on `main`
   - Collapsible Track Folders/Groups (`folderName`/`folderCollapsed` + Track Header context menu), Batch Render Queue (`enqueueRenderJob`/`startRenderQueue` + Export dialog controls), and Workspace Layout quick-recall (`activateWorkspaceByIndex`/`cycleWorkspace`).

---

## Tier 8 — Visual Track Folders, Color Wipe, Smart Cut Detection, Delivery & Project Snapshots (`v1.6.0`)

Status: **Shipped in `v1.6.0`**

1. **Tier 8A — Visual Track Folders UI, Folder Mute/Solo & Timeline Find/Jump** — ✅ Implemented on `main`
   - Collapsing a Track Folder hides child tracks (`trackRowHeight == 0`), adds a clickable folder header chip (`▸`/`▾` + track count) on the first track in each folder, adds folder-level Mute/Solo in `TrackHeaderContextMenu`, and adds a live Timeline Find & Jump (`searchTimeline` / `jumpToTimelineMatch`) dialog in `TimelineToolbar` across clips, markers, regions, and tracks.
2. **Tier 8B — Color Finishing: Split-Screen A/B Wipe & Reference Still Gallery** — ✅ Implemented on `main`
   - Reference Still Gallery (`grabReferenceStill`, `addReferenceStillFromFile`, `selectReferenceStill`, `removeReferenceStill`, `exportReferenceStill`, `clearReferenceGallery`), `toggleFxBypassWipe()`, and `PreviewOptionsMenu` controls for Split-Screen A/B Wipe, Wipe Source, Grab Still, and thumbnail gallery switching.
3. **Tier 8C — Smart Scene Cut Detection & Rough-Cut Silence Trimmer** — ✅ Implemented on `main`
   - `SceneDetectController::markDetectedScenes()` & `splitClipAtDetectedScenes()`, `AudioAlignController::removeSilenceWithOptions()` with dB threshold / min-silence / padding presets, and `TimelineClipContextMenu` submenus for Scene Cut Detection & Remove Silence presets.
4. **Tier 8D — Persistent Render Queue, Delivery Presets & Embedded Chapters** — ✅ Implemented on `main`
   - `QSettings`-backed persistent render queue (`saveRenderQueue` / `loadRenderQueue`), curated `deliveryPresets()` (*YouTube 4K*, *YouTube 1080p*, *ProRes 422 HQ*, *Archival FFV1*, *Podcast WAV*), FFmpeg `AVChapter` embedding in `Exporter`, and `formatYouTubeChapters()` / `copyYouTubeChaptersToClipboard()` in `ExportDialog`.
5. **Tier 8E — `.veg` Import Summary Report & Lightweight Project Snapshots** — ✅ Implemented on `main`
   - Post-import `VegasImportSummaryDialog` (`lastVegasImportReport`, `vegasImportSummaryReady`) with track/clip/marker/region/media breakdown and one-click `relinkMissingMediaInFolder()`, plus lightweight timestamped `.drift` milestone snapshots (`saveProjectSnapshot`, `listProjectSnapshots`, `deleteProjectSnapshot`) from the Projects menu.

---

## Tier 9 — VEGAS Deep Fidelity & Interchange Completeness (`v1.7.0`)

Status: **Shipped in `v1.7.0`**

1. **Tier 9A — Audio Track FX Chains (`f49892f7…`) & Event Audio FX (`ce956ab6…`)** — ✅ Implemented on `main`
   - DirectShow FX Graph parser in `VegasReader` decoding `Sony Track EQ`, `Sony Track Compressor`, `Sony Track Noise Gate`, `Reverb` / `ExpressFX Reverb`, `ExpressFX Graphic EQ`, `ExpressFX Dynamics`, `Simple Delay`, and `Sony Volume` into `Track::audioEffects` and `Clip::audioEffects` (skipping untouched default no-op track strip plugins).
2. **Tier 9B — Video Track-Level FX (`e5e4f01a…`)** — ✅ Implemented on `main`
   - Parse track-level video OFX lists (`e5e4f01a…`) on video tracks (`Track::effects`, e.g., track-wide Vignette, Levels, Color Corrector).
3. **Tier 9C — Explicit Transition Plugin Mapping (`flash`, `linearwipe`)** — ✅ Implemented on `main`
   - Parse `ce3b2bfc…` / `cf3b2bfc…` fade/transition plugin chunks and map VEGAS transition OFX plugins (`flash` → `dip_white`, `linearwipe` → directional `wipe_left`/`wipe_right`/`wipe_up`/`wipe_down`, `push`/`slide` → `push_left`, `barndoor`/`venetianblinds` → `linear_blinds`, `zoom` → `zoom_in`, `iris`/`clockwipe`/`gradientwipe` → `luma_fade`, `dip` → `dip`) instead of defaulting all overlaps to dissolve.
4. **Tier 9D — Extended OFX Video FX (`smart_zoom`, `colorcorrectorsecondary`, `colormatch`, `Stabilize`)** — ✅ Implemented on `main`
   - Translate `smart_zoom` (`LocationAndZoom` center & zoom into `Clip::scaleX/Y` and `Clip::positionX/Y`) and `colorcorrectorsecondary` (`Saturation`, `Gamma`, `Gain`, `Offset`, `RotateHue` into `color.grade`), and report unmapped `Stabilize` / `colormatch` in `VegasImportSummaryDialog`.
5. **Tier 9E — Audio Master Bus & Sub-Buses (`e42b0d22…`)** — ✅ Implemented on `main`
   - Parse VEGAS Master Bus and custom sub-buses (`9d74b872…`), routing Master Bus DirectShow FX into `Project::masterAudioEffects()` and sub-buses + their FX into `Project::audioBuses()`.
6. **Tier 9F — Media Pool Bins / Folders (`31af8cca…` / `135c58aa…`)** — ✅ Implemented on `main`
   - Recursively import VEGAS Media Pool bin hierarchy (`BinFolder` tree) into `Project::binFolders()` and assign `MediaAsset::folderId` to nested media items.
7. **Tier 9G — Skipped / Unmapped FX Reporting in `VegasImportSummaryDialog`** — ✅ Implemented on `main`
   - `VegasReader::collectUnmappedPlugins()` scans `.veg` OFX and VST3/VST plugin strings and surfaces unmapped proprietary/third-party plugins (with counts) inside `VegasImportSummaryDialog`.

---

## Tier 10 — Snapshot Manager UI, Multicam Sync Polish & Final `.veg` Stragglers (`v1.8.0`)

Status: **Shipped in `v1.8.0`**

1. **Tier 10A — Project Snapshot Manager UI & Final 4 Native `.veg` Stragglers** — ✅ Implemented on `main`
   - `ProjectSnapshotsDialog.qml` (`restoreProjectSnapshot()` in `ProjectFileController`, wired from `RecentProjectsPopup` → `Manage snapshots…`) to create labeled snapshots, inspect timestamps/sizes, restore, or delete `.drift` milestone snapshots.
   - Completed the final 4 native `.veg` plugin stragglers in `VegasReader`: `chromakeyer` (`key.chroma`), `invert` (`color.grade` inverted master curve), `ExpressFX Equalization` (`utility.eq`), and `Pitch Shift` (`Clip::pitchSemitones`).
2. **Tier 10B — Multicam Sync & Switcher Polish** — ✅ Implemented on `main`
   - One-click `syncAndStartInlineMulticam()` (audio waveform auto-sync → multicam track creation → inline multicam mode), `jumpToAdjacentMulticamCut()` / `multicamCutCount()`, Prev Cut / Next Cut / Undo controls + broadcast Drop-Frame timecode in `InlineMulticamOverlay.qml` & `MulticamWindow.qml`.

---

## Tier 11 — 4-Up Slip Monitor, Catch-Up Skipping, Golden Render Parity / Bench & Music Auto-Remix (`v1.10.0`)

Status: **Shipped in `v1.10.0`**

1. **Tier 11A (`P12-01`, `D-026`) — 4-Up Slip Monitor**:
   - `SlipPreviewImageStore` / `SlipPreviewImageProvider` (`image://slippreview/<slot>?rev=<n>`), `SlipMonitorOverlay.qml` in `PreviewPanel.qml`, and coalescing async quad-frame decode in `AppController::previewSlipClip` / `endSlipPreview` (`Prev Out`, `Slip In`, `Slip Out`, `Next In`).
2. **Tier 11B (`P12-02`, `D-027`) — Catch-Up Non-Ref Skipping & Source-Bound Lookback**:
   - `ClipReader::isDisposableVideoPacket` (H.264/HEVC Annex-B + AVCC/HVCC NAL inspection) + `AVDISCARD_NONREF` with a 4-frame safety margin, `ClipReader::DecodeStats`, `CompositorService::isSourceDecoderBound()` monotonic 1s lookback, and 3-frame `PlaybackEngine` read-ahead throttling when decoder-bound.
3. **Tier 11C (`P12-03`, `D-028`) — Golden Render Parity Suite, `perf_stats`, & `--headless --bench`**:
   - Procedural golden render regression suite (`tst_golden_render` + `tests/data/golden/*.png`), RGBA8-fallback vs float FBO parity test, `.cube` tetrahedral LUT analytic check, `perf_stats` MCP tool (`McpController::perfStats()`), `PlaybackDiagnostics` decode telemetry, and `drift --headless --bench [--json]`.
4. **Tier 11D (`P12-04`, `D-029`) — Beat-Matched Music Auto-Remix**:
   - `MusicRemixPlan` (`Clip::remix`), `AudioRemix` (`AudioOnsets` + `drift::Stft` 12-chroma/8-timbre 4-beat context beam search), 20 ms equal-power `cos`/`sin` crossfade mixing in `AudioMixer::readClipAudio`, `TimelineMusicRemixDialog.qml` + context menu, and `remix_clip`/`revert_remix` MCP tools.

---

## Tier 12 — Lossless Cutting, Long-GOP Smart Render, GOP Visualization & Archive Workflows (`v2.0.0`)

Status: **Shipped in `v2.0.0`**

1. **Tier 12A (`P13-01`, `D-030`) — GOP Packet Indexer & Timeline I/P/B Overlay**:
   - Fast demux-only packet indexer with disk cache (`GopIndex` + `GopIndexStore`), zoom-adaptive I/P/B/GOP overlay and cut-safety indicators in `TimelineTrackItem`, `snapToKeyframes`, keyframe stepping, and `gop_info` MCP tool.
2. **Tier 12B (`P13-02`, `D-031`) — Multi-Segment Lossless Stream Copy Export**:
   - `LosslessExporter` remuxing original video/audio streams (H.264/HEVC/AV1/VP9/MPEG-2/ProRes in MP4/MKV/MOV) at keyframe boundaries with PTS/DTS rebasing, `previous`/`next`/`strict` cut alignment, `lossless_plan` MCP tool, and `export_video({stream_copy:true})`.
3. **Tier 12C (`P13-03`, `D-032`) — Long-GOP Smart Rendering (H.264 / HEVC)**:
   - Generalized `SmartRender` + `Exporter` so frame-accurate H.264/HEVC/ProRes cuts re-encode only partial boundary GOPs and edited spans while stream-copying untouched interior GOPs and audio, with `smart_render_plan` MCP tool and timeline GOP overlay integration.
4. **Tier 12D (`P13-04`, `D-033`) — Container Chapter Import & Virtual Chapter Slicing**:
   - Demuxes `AVFormatContext::chapters` in `MediaProbe`, imports MKV/MP4/MOV chapters as timeline `Bookmark`s or `Region`s without cutting video, supports 1-click single-chapter export, and adds `list_chapters`, `import_chapters`, `bookmarks_to_regions`, and `regions_to_bookmarks` MCP tools.
5. **Tier 12E (`P13-05`, `D-034`) — Chapter & Segment Metadata Exporters**:
   - `TimelineExporter` + `MetadataExportDialog.qml` + `export_metadata` MCP tool supporting CSV, JSON, `;FFMETADATA1`, Matroska XML, OGM chapters, YouTube TXT timestamps, and VEGAS TSV across bookmarks, regions, and timeline clips.
6. **Tier 12F (`P13-06`, `D-035`) — Extract Independent `.drift` Project or Sequence Tab**:
   - `Project::extractSelection` re-zeros extracted selections, work areas, regions, or virtual chapter slices onto a standalone pruned `.drift` project (`extract_project` MCP tool) or independent non-nested sequence tab (`extract_sequence` MCP tool).
7. **Tier 12G (`P13-07`–`P13-08`, `D-036`–`D-037`) — Unified Batch Export Queue, Interactive Scene Boundaries & Non-Contiguous Ripple Hardening**:
   - Unified `batchExport`/`enqueueBatch` (`regions`/`chapters`/`selection`/`scenes` with `{Project}`/`{Region}`/`{Chapter}`/`{Scene}`/`{Clip}`/`{Index}`/`{ext}`), per-item Lossless-to-Smart-Render fallback, interactive `SceneDetectController` shot boundary editing (`adjust_scene`, `queue_batch_export`, `render_queue_status`), plus verified simultaneous non-contiguous multi-track ripple delete (`drift::rippleBookmarks` region shifting + unified `deleteSelection`).

---

## Tier 13 — Upstream Parity Sync (`CutWire-Studios/Drift @ f29037f6`) (`v2.1.0`)

Status: **Shipped in `v2.1.0`**

1. **Upstream Engine, Shutdown & Rendering Stability (`f29037f6`)**:
   - Merged 85 upstream commits covering ORT exit teardown safety, controller worker joins, shared HW device map lifetime, GL context teardown on its own thread, non-GL scene-graph preview readback, and background blur preview/export parity (`#646`).
2. **UI, QML & Build Polish**:
   - Preview Fit button and canvas recentering (`#641`), anchored crop drag without readout overlap (`#647`), exact typed speed entry (`#637`), text sketch boil reseeding (`#620`), Qt 6.12 `append` fixes (`#654`), `Drift` QML module C++ type registration, and synced translations (`#636`).
3. **Headless MCP & System Addons**:
   - Workspace-confined `list_files` and `import_url` headless MCP ops, `--mcp-host` binding and HTTP request size caps, `--install-addons` CLI, and read-only system addon root merging.

---

## Tier 14 — C++23 / Glaze Engine Sync & VEGAS Media Generators (`v2.3.0`)

Status: **Shipped in `v2.3.0`**

1. **Upstream C++23, Typed QML & Glaze Engine Sync (`55db8df4`)**:
   - Synced upstream phases covering C++23, `std::expected`, FFmpeg RAII wrappers, typed QML and theme tokens, and Glaze JSON serialization, plus updated Mojave MCP golden fixtures.
2. **Pre-Glaze Save Compatibility**:
   - Preserved load-time compatibility for pre-Glaze Mojave v35 `.drift` project saves.
3. **VEGAS Built-In Media Generators**:
   - Mapped built-in Sony / MAGIX VEGAS media generators directly to Drift Mojave native generators on `.veg` import.

---

## Tier 15 — Deep `.veg` Fidelity Pass & Frame-Accurate Timeline Ergonomics (`v2.4.0`)

Status: **Shipped in `v2.4.0`**

1. **Deep `.veg` Fidelity**:
   - Parsed track blend modes, opacity, and frame-rounded cuts; Credit Roll text with full-height roll-up scroll; event levels, subclip offsets, and real envelopes; event fade curve shapes; audio normalize gain and ExpressFX parameters; and starburst glow with improved `Stabilize` / `colormatch` import reporting.
2. **Frame-Accurate Timeline Ergonomics**:
   - Added individual frame ruler ticks when zoomed in, mouse-wheel zoom, and arrow-key frame jog.
3. **Fixes & Regression Coverage**:
   - Ported upstream effects, GPU, core, schema, and QML fixes, aligned extended track/crossfade checks with a 120-file `.veg` smoke test, and fixed `smoke_load.py` profile directory handling.

---

## Tier 16 — UX Density Pass, Batch Missing-Media Relinker & Track Header Badges (`v2.5.0`)

Status: **Shipped in `v2.5.0`**

1. **UX Density & Layout Polish**:
   - Tightened transform, effects, audio FX, blending, stabilize, animation, text, settings, panel, tool, Import/Export, and Export dialog layouts with improved padding and concise mouse-over hints.
2. **Batch Missing-Media Relinker**:
   - Added async NAS-safe recursive scanning (`RelinkMediaDialog`) with Windows backslash/case-insensitive matching, optional transcoded-extension stem matching, and automatic prompt on project open.
3. **Desktop Track Header Badges**:
   - Surfaced active track blend-mode and `FX N` badges directly in desktop track headers.

---

## Tier 17 — Main-Timeline J/K/L Shuttle, Auto-Ripple Envelopes & Round-Trip Export Parity (`v2.6.0`)

Status: **Shipped in `v2.6.0`**

1. **Main-Timeline J/K/L Shuttle & Auto-Ripple Track Envelopes**:
   - Added variable shuttle playback (`±1x` to `±8x` with reverse frame stepping and a clickable preview transport speed pill), Auto-Ripple track envelope shifting, and `Shift+B` Dynamic RAM Preview in the default keymap.
2. **FCPXML & OTIO Round-Trip Export Parity**:
   - Exported audio gain/volume, video opacity and static transforms, constant speed and reverse (`timeMap` / `LinearTimeWarp`), and text/title clips, with updated export analysis and round-trip tests.
3. **Audio Mixer Polish**:
   - Restored the Master LUFS hover tooltip and fixed an invalid theme color token in `AudioMixerStrip`.

---

## Tier 18 — Editing Ergonomics, Live EQ & Project Archiving (`v2.7.0`)

Status: **Implemented (ready for `v2.7.0`)**

1. **VEGAS Waveform Zoom (`Shift+Up`/`Down`)**:
   - Vertical audio waveform amplification (`0.25x`–`16.0x` in `√2` steps, `Shift+Up`/`Down`, clickable `WF` pill, MCP UI prefs) without altering clip gain.
2. **Live EQ Curve & Mixer FX Bypass**:
   - Interactive 3-band RBJ biquad magnitude curve with draggable handles (`0.0 dB` snap, double-click reset) in the EQ inspector and right-click `FX` button bypass toggles on track, bus, and Master mixer strips.
3. **Project Packager ("Collect & Archive")**:
   - Non-destructive folder archive (`File -> Collect & Archive…`, `archive_project` / `cancel_archive` MCP tools) writing `<Project>.drift` next to categorized media subfolders (`Video/`, `Audio/`, `Images/`, `Derived/`, `Other/`), with used-media-only pruning, optional lossless stream-copy trimming with handles (automatic full-copy fallback), and sibling auto-relink when moved.
