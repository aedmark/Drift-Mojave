#pragma once

#include "core/base/Expected.h"
#include "core/base/Time.h"
#include "engine/project/ProjectBundle.h"

#include <QHash>
#include <QString>

namespace drift {
class Project;
}

namespace drift::archive {

struct ArchiveOptions
{
    bool onlyUsedMedia = true;
    bool includeDerived = true;
    bool trimMedia = false;
    double trimHandleSeconds = 2.0;
};

struct ArchiveEstimate
{
    int fileCount = 0;
    qint64 totalBytes = 0;
    int missingCount = 0;
    int trimmableCount = 0;
};

struct ArchiveResult
{
    QString projectFilePath;
    int copiedCount = 0;
    int trimmedCount = 0;
    int skippedCount = 0;
    qint64 writtenBytes = 0;
    QHash<QString, QString> pathRemap;
    QHash<QString, TimeUs> trimOffsetsUs;
    QHash<QString, TimeUs> trimmedDurationsUs;
};

// Returns a detached copy of `source`, optionally pruned to only MediaAssets referenced
// by at least one clip or take across all sequences.
drift::Project buildArchivedProject(const drift::Project &source, bool onlyUsedMedia);

// Returns a filesystem-safe `<name>.drift` file name for the archived project.
QString sanitizedProjectFileName(const QString &projectName);

// Pre-flight estimate of file count, total source bytes, missing files, and trimmable clips.
ArchiveEstimate estimateArchive(const drift::Project &source,
                                const ArchiveOptions &options,
                                const QHash<QString, QString> &subfolders);

// Collects archive media into categorized subfolders under `destDir`. When `options.trimMedia`
// is enabled, eligible video/audio files are stream-copied with handles via remuxRange and
// automatically fall back to full copy if trimming fails or is ineligible.
[[nodiscard]] Expected<ArchiveResult> collectArchiveMedia(
    const drift::Project &archivedProject,
    const ArchiveOptions &options,
    const QHash<QString, QString> &subfolders,
    const QString &destDir,
    const bundle::ProgressFn &progress);

// Rebases clip srcIn/srcOut and asset durationUs for trimmed files. Must be called BEFORE
// path remapping because the maps are keyed on original source paths.
void applyTrimOffsets(drift::Project &project,
                      const QHash<QString, TimeUs> &trimOffsetsUs,
                      const QHash<QString, TimeUs> &trimmedDurationsUs);

} // namespace drift::archive
