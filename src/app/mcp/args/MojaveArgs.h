#pragma once

#include "app/mcp/args/McpArgs.h"
#include "app/mcp/args/ProjectArgs.h"

#include <QString>

#include <optional>
#include <variant>
#include <vector>

// Args of Mojave-specific MCP ops, registered in MojaveOps.cpp.

namespace drift::mcp {

struct PerfStatsArgs
{
};

struct GopInfoArgs
{
    std::optional<QString> clip;
};

struct ListChaptersArgs
{
    std::optional<QString> clip;
    std::optional<QString> asset;
};

enum class ImportChaptersMode { bookmarks, regions };

struct ImportChaptersArgs
{
    std::optional<QString> clip;
    std::optional<ImportChaptersMode> mode;
};

struct BookmarksToRegionsArgs
{
    std::optional<bool> include_intro;
};

struct RegionsToBookmarksArgs
{
};

enum class MetadataExportFormat { youtube_txt, ffmetadata, matroska_xml, ogm, csv, json, vegas_tsv };
enum class MetadataExportScope { auto_, bookmarks, regions, clips, all };

struct ExportMetadataArgs
{
    std::optional<MetadataExportFormat> format;
    std::optional<MetadataExportScope> scope;
    std::optional<QString> path;
};

enum class ExtractSource { selection, clip, work_area, region, bookmark, range };

struct ExtractSequenceArgs
{
    std::optional<ExtractSource> source;
    std::optional<QString> clip;
    std::optional<std::variant<QString, int>> region;
    std::optional<int> bookmark_index;
    std::optional<double> in;
    std::optional<double> out;
    std::optional<QString> name;
};

struct ExtractProjectArgs
{
    std::optional<QString> path;
    std::optional<ExtractSource> source;
    std::optional<QString> clip;
    std::optional<std::variant<QString, int>> region;
    std::optional<int> bookmark_index;
    std::optional<double> in;
    std::optional<double> out;
    std::optional<QString> name;
};

enum class AdjustSceneAction { nudge, set_playhead, merge, toggle, select_all };

struct AdjustSceneArgs
{
    std::optional<AdjustSceneAction> action;
    std::optional<int> scene_index;
    std::optional<bool> adjust_end;
    std::optional<double> delta_seconds;
    std::optional<bool> selected;
};

enum class BatchExportSource { regions, chapters, selection, scenes };

struct BatchExportSettingsArgs
{
    std::optional<bool> stream_copy;
    std::optional<bool> smart_render;
    std::optional<bool> lossless_fallback;
    std::optional<KeyframeCutMode> keyframe_cut_mode;
    std::optional<QString> video;
    std::optional<QString> audio;
};

struct QueueBatchExportArgs
{
    std::optional<BatchExportSource> source;
    std::optional<QString> output_dir;
    std::optional<QString> template_;
    std::optional<std::vector<std::variant<QString, int>>> ids;
    std::optional<BatchExportSettingsArgs> settings;
    std::optional<bool> run;
};

struct RenderQueueStatusArgs
{
};

struct SmartRenderPlanArgs
{
    std::optional<QString> video;
    std::optional<bool> smart_render;
    std::optional<bool> work_area;
    std::optional<double> in;
    std::optional<double> out;
};

struct LosslessPlanArgs
{
    std::optional<KeyframeCutMode> keyframe_cut_mode;
    std::optional<bool> work_area;
    std::optional<double> in;
    std::optional<double> out;
};

struct RemixClipArgs
{
    std::optional<QString> clip;
    std::optional<int> track;
    std::optional<int> index;
    double target_duration{};
    std::optional<int> segments;
    std::optional<int> variations;
    std::optional<bool> preview_only;
};

struct RevertRemixArgs
{
    std::optional<QString> clip;
    std::optional<int> track;
    std::optional<int> index;
};

} // namespace drift::mcp
