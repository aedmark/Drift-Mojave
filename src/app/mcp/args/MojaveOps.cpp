#include "app/mcp/args/McpOpThunk.h"
#include "app/mcp/args/MojaveArgs.h"
#include "app/mcp/tools/McpDispatcher.h"

template <>
struct glz::meta<drift::mcp::KeyframeCutMode>
{
    using enum drift::mcp::KeyframeCutMode;
    static constexpr auto value = glz::enumerate(previous, next, strict);
};

template <>
struct glz::meta<drift::mcp::ImportChaptersMode>
{
    using enum drift::mcp::ImportChaptersMode;
    static constexpr auto value = glz::enumerate(bookmarks, regions);
};

template <>
struct glz::meta<drift::mcp::MetadataExportFormat>
{
    using enum drift::mcp::MetadataExportFormat;
    static constexpr auto value = glz::enumerate(youtube_txt, ffmetadata, matroska_xml, ogm, csv, json, vegas_tsv);
};

template <>
struct glz::meta<drift::mcp::MetadataExportScope>
{
    using enum drift::mcp::MetadataExportScope;
    static constexpr auto value = glz::enumerate("auto", auto_, "bookmarks", bookmarks, "regions", regions,
                                                 "clips", clips, "all", all);
};

template <>
struct glz::meta<drift::mcp::ExtractSource>
{
    using enum drift::mcp::ExtractSource;
    static constexpr auto value = glz::enumerate(selection, clip, work_area, region, bookmark, range);
};

template <>
struct glz::meta<drift::mcp::AdjustSceneAction>
{
    using enum drift::mcp::AdjustSceneAction;
    static constexpr auto value = glz::enumerate(nudge, set_playhead, merge, toggle, select_all);
};

template <>
struct glz::meta<drift::mcp::BatchExportSource>
{
    using enum drift::mcp::BatchExportSource;
    static constexpr auto value = glz::enumerate(regions, chapters, selection, scenes);
};

template <>
struct glz::meta<drift::mcp::QueueBatchExportArgs>
{
    using T = drift::mcp::QueueBatchExportArgs;
    static constexpr auto modify = glz::object("template", &T::template_);
};

template <>
struct glz::json_schema<drift::mcp::GopInfoArgs>
{
    schema clip{.description = "Clip id (defaults to selected clip when omitted)"};
};

template <>
struct glz::json_schema<drift::mcp::ListChaptersArgs>
{
    schema clip{.description = "Optional clip id"};
    schema asset{.description = "Optional asset id"};
};

template <>
struct glz::json_schema<drift::mcp::ImportChaptersArgs>
{
    schema clip{.description = "Clip id (defaults to selected clip)"};
    schema mode{.description = "Target timeline representation: bookmarks (default) or regions"};
};

template <>
struct glz::json_schema<drift::mcp::BookmarksToRegionsArgs>
{
    schema include_intro{.description = "Also create a leading Intro region before the first bookmark when it is after 0s"};
};

template <>
struct glz::json_schema<drift::mcp::ExportMetadataArgs>
{
    schema format{.description = "Output format: youtube_txt (default), ffmetadata, matroska_xml, ogm, csv, json, or vegas_tsv"};
    schema scope{.description = "Item scope: auto (default), bookmarks, regions, clips, or all"};
    schema path{.description = "Optional output file path; omit to preview inline"};
};

template <>
struct glz::json_schema<drift::mcp::ExtractSequenceArgs>
{
    schema source{.description = "Extraction source: selection (default), clip, work_area, region, bookmark, or range"};
    schema clip{.description = "Clip id when source is clip"};
    schema region{.description = "Region id or index when source is region"};
    schema bookmark_index{.description = "Bookmark index when source is bookmark"};
    schema in{.description = "Range start seconds when source is range"};
    schema out{.description = "Range end seconds when source is range"};
    schema name{.description = "Name for the new sequence tab"};
};

template <>
struct glz::json_schema<drift::mcp::ExtractProjectArgs>
{
    schema path{.description = "Output .drift file path"};
    schema source{.description = "Extraction source: selection (default), clip, work_area, region, bookmark, or range"};
    schema clip{.description = "Clip id when source is clip"};
    schema region{.description = "Region id or index when source is region"};
    schema bookmark_index{.description = "Bookmark index when source is bookmark"};
    schema in{.description = "Range start seconds when source is range"};
    schema out{.description = "Range end seconds when source is range"};
    schema name{.description = "Standalone project title (defaults to filename)"};
};

template <>
struct glz::json_schema<drift::mcp::AdjustSceneArgs>
{
    schema action{.description = "Adjustment operation"};
    schema scene_index{.description = "0-based scene index"};
    schema adjust_end{.description = "True to move scene end instead of scene start"};
    schema delta_seconds{.description = "Boundary shift in seconds when action is nudge"};
    schema selected{.description = "Target state when action is select_all"};
};

template <>
struct glz::json_schema<drift::mcp::BatchExportSettingsArgs>
{
    schema stream_copy{.description = "Use lossless stream copy when eligible"};
    schema smart_render{.description = "Use GOP smart rendering when re-encoding"};
    schema lossless_fallback{.description = "Fallback to Smart Render when an item cannot stream-copy"};
    schema keyframe_cut_mode{.description = "previous, next, or strict"};
    schema video{.description = "Video codec id"};
    schema audio{.description = "Audio codec id"};
};

template <>
struct glz::json_schema<drift::mcp::QueueBatchExportArgs>
{
    schema source{.description = "Source items to queue"};
    schema output_dir{.description = "Directory path for exported outputs"};
    schema template_{.description = "Filename template (e.g. {Project}_{Chapter}_{Index}.{ext})"};
    schema ids{.description = "Optional subset of item ids"};
    schema settings{.description = "Batch export encoding settings"};
    schema run{.description = "Start executing the queue immediately (default false)"};
};

template <>
struct glz::json_schema<drift::mcp::SmartRenderPlanArgs>
{
    schema video{.description = "Target video codec id (e.g. h264, h265, prores)"};
    schema smart_render{.description = "Whether smart render is enabled (default true)"};
    schema work_area{.description = "Analyze only the In/Out work area"};
    schema in{.description = "Range start seconds"};
    schema out{.description = "Range end seconds"};
};

template <>
struct glz::json_schema<drift::mcp::LosslessPlanArgs>
{
    schema keyframe_cut_mode{.description = "Keyframe alignment policy: previous (default), next, or strict"};
    schema work_area{.description = "Analyze only the In/Out work area"};
    schema in{.description = "Range start seconds"};
    schema out{.description = "Range end seconds"};
};

template <>
struct glz::json_schema<drift::mcp::RemixClipArgs>
{
    schema clip = drift::mcp::kClipRefClip;
    schema track = drift::mcp::kClipRefTrack;
    schema index = drift::mcp::kClipRefIndex;
    schema target_duration{.description = "Target timeline duration in seconds"};
    schema segments{.description = "0..100 cut density (default 50: fewer longer vs more cuts)",
                    .minimum = 0.0,
                    .maximum = 100.0};
    schema variations{.description = "0..100 flexibility in musical transitions (default 50)",
                      .minimum = 0.0,
                      .maximum = 100.0};
    schema preview_only{.description = "Analyze and return the plan without modifying the clip"};
};

template <>
struct glz::json_schema<drift::mcp::RevertRemixArgs>
{
    schema clip = drift::mcp::kClipRefClip;
    schema track = drift::mcp::kClipRefTrack;
    schema index = drift::mcp::kClipRefIndex;
};

namespace drift::mcp {

void addMojaveOps(QList<RegisteredOp> &ops)
{
    ops.append(makeOp<&McpDispatcher::opPerfStats>({
        .name = "perf_stats",
        .toolbox = "project",
        .when = "Decode, cache and playback telemetry",
        .description = "Returns {decode:{frames_decoded, frames_skipped_catch_up, seeks, cache_requests, cache_hits, "
                       "cache_hit_rate, hw_frames, sw_frames, hw_fallbacks, active_backend, readers, video_workers, "
                       "audio_workers}, frame_cache:{bytes, frames, gpu_frames, budget_bytes, setting_mib}, "
                       "playback:{playing, delivered_fps, displayed_fps, refresh_rate, jitter_ms, composite_median_ms, "
                       "composite_p95_ms, decode_wait_median_ms, adaptive_scale, dropped_frames, coalesced_requests, "
                       "in_flight_peak, upload_path, audio_mix_load_p95}}. Read-only.",
        .readOnly = true,
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opGopInfo>({
        .name = "gop_info",
        .toolbox = "project",
        .when = "Inspect GOP structure, keyframe spacing, and cut safety for a video clip",
        .description = "Demuxes packet headers (without decoding pixels) for the named clip (or the selected clip "
                       "when omitted) and returns {clipId, path, codec, avgFps, isIntraOnly, isVfr, hasBFrames, "
                       "frameCount, gopCount, minGopFrames, maxGopFrames, avgGopSeconds, inCutSafe, outCutSafe, "
                       "inSourceSeconds, outSourceSeconds, nearestInKeyframeSeconds?, nearestOutKeyframeSeconds?, "
                       "keyframes:[{sourceSeconds, timelineSeconds, closedGop, frameCount}]}. Read-only.",
        .readOnly = true,
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opListChapters>({
        .name = "list_chapters",
        .toolbox = "project",
        .when = "Inspect embedded container chapters and virtual timeline chapter slices",
        .description = "Lists embedded container chapters from a clip/asset alongside virtual timeline slices derived "
                       "from point bookmarks and timeline regions (including lossless slice eligibility). Read-only.",
        .readOnly = true,
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opImportChapters>({
        .name = "import_chapters",
        .toolbox = "timeline",
        .when = "Import a clip's embedded container chapters onto the timeline",
        .description = "Imports embedded container chapters from the named or selected clip as timeline bookmarks "
                       "(virtual cut points) or named regions without physically cutting the clip. Undoable.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opBookmarksToRegions>({
        .name = "bookmarks_to_regions",
        .toolbox = "timeline",
        .when = "Convert timeline point bookmarks into non-destructive chapter regions",
        .description = "Creates named timeline regions from adjacent bookmarks [b_i, b_{i+1}) up to timeline end. Undoable.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opRegionsToBookmarks>({
        .name = "regions_to_bookmarks",
        .toolbox = "timeline",
        .when = "Create timeline point bookmarks at every region's start position",
        .description = "Places a bookmark at the start of every timeline region that does not already have one. Undoable.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opExportMetadata>({
        .name = "export_metadata",
        .toolbox = "project",
        .when = "Export chapter, bookmark, region, or timeline segment metadata",
        .description = "Serializes chapters, bookmarks, regions, and/or timeline clips to youtube_txt, ffmetadata, "
                       "matroska_xml, ogm, csv, json, or vegas_tsv. When `path` is omitted, returns the serialized "
                       "content inline; when `path` is given, writes the file and returns {format, scope, entry_count, path, bytes}.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opExtractSequence>({
        .name = "extract_sequence",
        .toolbox = "timeline",
        .when = "Extract selection, region, or chapter to an independent sequence tab",
        .description = "Extracts the chosen selection, work area, region, bookmark chapter slice, or [in, out] range, "
                       "re-zeros timestamps to 00:00 while preserving multi-track sync and edits, opens a new independent "
                       "sequence tab without replacing clips in the parent timeline, and switches to it. Undoable.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opExtractProject>({
        .name = "extract_project",
        .toolbox = "project",
        .when = "Save selection, region, or chapter as a standalone .drift project",
        .description = "Builds a standalone .drift project containing only the extracted selection or range re-zeroed to 00:00, "
                       "pruned to referenced assets and nested sequences (keeping external media links), and writes it to `path` "
                       "without disturbing the currently open project.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opAdjustScene>({
        .name = "adjust_scene",
        .toolbox = "project",
        .when = "Nudge, snap-to-playhead, merge, or toggle detected scene boundaries",
        .description = "Adjusts detected shot boundaries in SceneDetectController before splitting clips or queueing batch scene exports.",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opQueueBatchExport>({
        .name = "queue_batch_export",
        .toolbox = "project",
        .when = "Queue regions, chapters, clips, or scenes for batch export",
        .description = "Enqueues individual jobs into the render queue (or runs immediately with run:true), supporting "
                       "Lossless Stream Copy with per-item Smart Render fallback and filename templates ({Project}, {Region}, {Chapter}, {Scene}, {Clip}, {Index}, {ext}).",
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opRenderQueueStatus>({
        .name = "render_queue_status",
        .toolbox = "project",
        .when = "Inspect jobs in the batch render queue",
        .description = "Returns {running, jobs:[{id, label, outputPath, sequenceId, status, error}]}. Read-only.",
        .readOnly = true,
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opSmartRenderPlan>({
        .name = "smart_render_plan",
        .toolbox = "project",
        .when = "Inspect smart-render GOP plan (copied vs boundary re-encoded spans)",
        .description = "Analyzes the timeline for H.264, H.265/HEVC, or ProRes smart rendering and returns "
                       "{eligible, isLongGop, codecFamily, targetCodecId, usesSoftwareBoundaryEncoder, "
                       "totalDurationSeconds, copiedDurationSeconds, reencodedDurationSeconds, copiedPercent, "
                       "copiedGopCount, reencodedBoundaryGopCount, copiedSegmentCount, spans, reasons, warnings}. Read-only.",
        .readOnly = true,
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opLosslessPlan>({
        .name = "lossless_plan",
        .toolbox = "project",
        .when = "Check lossless stream-copy eligibility and keyframe snap deltas",
        .description = "Inspects the timeline (or work area / [in, out] range) and returns {eligible, streamCopyAudio, "
                       "hasAudio, videoCodec, audioCodec, container, width, height, fps, totalDurationSeconds, "
                       "maxSnapDeltaMs, snappedCutCount, closesTimelineGaps, reasons, warnings, segments}. Read-only.",
        .readOnly = true,
        .idempotent = true,
    }));
    ops.append(makeOp<&McpDispatcher::opRemixClip>({
        .name = "remix_clip",
        .toolbox = "canvas",
        .when = "Beat-match an audio clip to a target duration",
        .description = "Analyzes beats and musical similarity in an audio clip (at least 4 seconds, rhythmic) and "
                       "re-sequences segments with 20 ms equal-power crossfades to hit target_duration without altering "
                       "pitch or tempo. Undoable; revert with revert_remix. Returns {ok, clip, bpm, target_duration, "
                       "actual_duration, cut_count, segments}.",
    }));
    ops.append(makeOp<&McpDispatcher::opRevertRemix>({
        .name = "revert_remix",
        .toolbox = "canvas",
        .when = "Restore an audio clip from a beat-matched remix",
        .description = "Removes the beat-matched remix plan from an audio clip and restores its pre-remix timeline "
                       "duration and source end. Undoable.",
    }));
}

} // namespace drift::mcp
