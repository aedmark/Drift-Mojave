#include "engine/project/ProjectArchiver.h"

#include "core/project/Project.h"
#include "core/project/media/ImageSequence.h"
#include "engine/addons/AddonRegistry.h"
#include "engine/encode/MediaEditor.h"
#include "engine/project/ProjectDependencies.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace drift::archive {
namespace {

struct TrimSpan
{
    TimeUs minSrcIn = 0;
    TimeUs maxSrcOut = 0;
    TimeUs trimInUs = 0;
    TimeUs trimOutUs = 0;
    qint64 estimatedBytes = 0;
};

bool isUnder(const QString &path, const QString &dir)
{
    if (path.isEmpty() || dir.isEmpty())
        return false;
    const QString root = QDir::cleanPath(dir);
    return QDir::cleanPath(path).startsWith(root + QLatin1Char('/'));
}

QString numberedName(const QString &name, int n)
{
    if (n <= 1)
        return name;
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0)
        return QStringLiteral("%1 (%2)").arg(name).arg(n);
    return QStringLiteral("%1 (%2)%3").arg(name.left(dot)).arg(n).arg(name.mid(dot));
}

QList<bundle::MediaEntry> filterDerived(const QList<bundle::MediaEntry> &media, bool includeDerived)
{
    if (includeDerived)
        return media;
    QSet<QString> keptSources;
    QList<bundle::MediaEntry> out;
    out.reserve(media.size());
    for (const bundle::MediaEntry &entry : media) {
        if (entry.resourceOf.isEmpty() && entry.role == bundle::MediaRole::Source) {
            keptSources.insert(entry.originalPath);
            out.append(entry);
        }
    }
    for (const bundle::MediaEntry &entry : media) {
        if (!entry.resourceOf.isEmpty() && keptSources.contains(entry.resourceOf))
            out.append(entry);
    }
    return out;
}

QHash<QString, TrimSpan> findTrimmableSpans(const drift::Project &project,
                                            const QList<bundle::MediaEntry> &media,
                                            const QHash<QString, QString> &subfolders,
                                            double trimHandleSeconds)
{
    struct Usage
    {
        bool seenClip = false;
        bool ineligible = false;
        TimeUs minSrcIn = 0;
        TimeUs maxSrcOut = 0;
    };

    QHash<QString, Usage> usageByPath;
    project.forEachTrackList([&](const QList<Track> &tracks) {
        for (const Track &track : tracks) {
            for (const Clip &clip : track.clips) {
                for (const ClipTake &take : clip.takes) {
                    if (!take.path.isEmpty())
                        usageByPath[take.path].ineligible = true;
                }
                if (clip.path.isEmpty())
                    continue;
                Usage &u = usageByPath[clip.path];
                if ((clip.type != ClipType::Video && clip.type != ClipType::Audio)
                    || clip.srcOut <= clip.srcIn) {
                    u.ineligible = true;
                    continue;
                }
                if (!u.seenClip) {
                    u.seenClip = true;
                    u.minSrcIn = clip.srcIn;
                    u.maxSrcOut = clip.srcOut;
                } else {
                    u.minSrcIn = qMin(u.minSrcIn, clip.srcIn);
                    u.maxSrcOut = qMax(u.maxSrcOut, clip.srcOut);
                }
            }
        }
    });

    QHash<QString, TimeUs> durationByPath;
    for (const MediaAsset &asset : project.assets()) {
        if (!asset.path.isEmpty() && asset.durationUs > 0) {
            const TimeUs prev = durationByPath.value(asset.path, 0);
            durationByPath.insert(asset.path, prev > 0 ? qMin(prev, asset.durationUs) : asset.durationUs);
        }
    }

    const TimeUs handleUs = TimeUs(qMax(0.0, trimHandleSeconds) * 1'000'000.0);
    QHash<QString, TrimSpan> result;
    for (const bundle::MediaEntry &entry : media) {
        if (entry.role != bundle::MediaRole::Source || !entry.resourceOf.isEmpty())
            continue;
        const QString sub = subfolders.value(entry.originalPath);
        if (sub != QLatin1String("Video") && sub != QLatin1String("Audio"))
            continue;
        if (parseImageSequencePath(entry.originalPath))
            continue;
        const QFileInfo info(entry.originalPath);
        if (!info.isFile())
            continue;

        const auto usageIt = usageByPath.constFind(entry.originalPath);
        if (usageIt == usageByPath.constEnd() || !usageIt->seenClip || usageIt->ineligible)
            continue;

        const TimeUs durationUs = durationByPath.value(entry.originalPath, 0);
        if (durationUs <= 0)
            continue;

        const TimeUs trimInUs = qMax<TimeUs>(0, usageIt->minSrcIn - handleUs);
        const TimeUs trimOutUs = qMin<TimeUs>(durationUs, usageIt->maxSrcOut + handleUs);
        if (trimOutUs <= trimInUs)
            continue;
        // Skip trimming when it would save less than 10% of the source duration.
        if ((trimOutUs - trimInUs) >= TimeUs(double(durationUs) * 0.90))
            continue;

        const double ratio = double(trimOutUs - trimInUs) / double(durationUs);
        TrimSpan span;
        span.minSrcIn = usageIt->minSrcIn;
        span.maxSrcOut = usageIt->maxSrcOut;
        span.trimInUs = trimInUs;
        span.trimOutUs = trimOutUs;
        span.estimatedBytes = qMax<qint64>(1, qint64(double(info.size()) * ratio));
        result.insert(entry.originalPath, span);
    }
    return result;
}

} // namespace

drift::Project buildArchivedProject(const drift::Project &source, bool onlyUsedMedia)
{
    drift::Project copy = source.detachedCopy();
    if (!onlyUsedMedia)
        return copy;

    QSet<QString> usedAssetIds;
    QSet<QString> usedPaths;
    copy.forEachTrackList([&](const QList<Track> &tracks) {
        for (const Track &track : tracks) {
            for (const Clip &clip : track.clips) {
                if (!clip.assetId.isEmpty())
                    usedAssetIds.insert(clip.assetId);
                if (!clip.path.isEmpty())
                    usedPaths.insert(clip.path);
                for (const ClipTake &take : clip.takes) {
                    if (!take.assetId.isEmpty())
                        usedAssetIds.insert(take.assetId);
                    if (!take.path.isEmpty())
                        usedPaths.insert(take.path);
                }
            }
        }
    });

    const QList<QString> order = copy.assetOrder();
    for (const QString &id : order) {
        const MediaAsset *asset = copy.asset(id);
        if (!asset)
            continue;
        const bool usedById = usedAssetIds.contains(id);
        const bool usedByPath = !asset->path.isEmpty() && usedPaths.contains(asset->path);
        if (!usedById && !usedByPath) {
            copy.assets().remove(id);
            copy.assetOrder().removeAll(id);
        }
    }
    return copy;
}

QString sanitizedProjectFileName(const QString &projectName)
{
    QString name = projectName.trimmed();
    static const QRegularExpression unsafeChars(QStringLiteral(R"([/\\:*?"<>|\x00-\x1f])"));
    name.replace(unsafeChars, QStringLiteral("_"));
    name = name.trimmed();
    if (name.endsWith(QLatin1String(".drift"), Qt::CaseInsensitive))
        name.chop(6);
    name = name.trimmed();
    if (name.isEmpty())
        name = QStringLiteral("Project");
    return name + QStringLiteral(".drift");
}

ArchiveEstimate estimateArchive(const drift::Project &source,
                                const ArchiveOptions &options,
                                const QHash<QString, QString> &subfolders)
{
    const drift::Project archived = buildArchivedProject(source, options.onlyUsedMedia);
    const QList<bundle::MediaEntry> media =
        filterDerived(bundle::collectMedia(archived, false), options.includeDerived);
    const QHash<QString, TrimSpan> trimmable =
        findTrimmableSpans(archived, media, subfolders, options.trimHandleSeconds);

    ArchiveEstimate est;
    QSet<QString> seenPaths;
    for (const bundle::MediaEntry &entry : media) {
        if (entry.originalPath.isEmpty() || seenPaths.contains(entry.originalPath))
            continue;
        seenPaths.insert(entry.originalPath);
        if (entry.role == bundle::MediaRole::Model3d || addon::addonForPath(entry.originalPath))
            continue;

        const auto sequence = parseImageSequencePath(entry.originalPath);
        if (sequence) {
            const QString firstFrame = imageSequenceFramePath(*sequence, sequence->start);
            if (!QFileInfo(firstFrame).isFile()) {
                ++est.missingCount;
                continue;
            }
            ++est.fileCount;
            est.totalBytes += QFileInfo(firstFrame).size();
            continue;
        }

        const QFileInfo info(entry.originalPath);
        if (!info.isFile()) {
            ++est.missingCount;
            continue;
        }
        ++est.fileCount;
        const auto trimIt = trimmable.constFind(entry.originalPath);
        if (trimIt != trimmable.constEnd()) {
            ++est.trimmableCount;
            est.totalBytes += options.trimMedia ? trimIt->estimatedBytes : info.size();
        } else {
            est.totalBytes += info.size();
        }
    }
    return est;
}

Expected<ArchiveResult> collectArchiveMedia(
    const drift::Project &archivedProject,
    const ArchiveOptions &options,
    const QHash<QString, QString> &subfolders,
    const QString &destDir,
    const bundle::ProgressFn &progress)
{
    const QString root = QDir::cleanPath(destDir);
    const QList<bundle::MediaEntry> media =
        filterDerived(bundle::collectMedia(archivedProject, false), options.includeDerived);

    ArchiveResult result;
    QList<bundle::MediaEntry> remainingMedia;
    QSet<QString> trimmedPaths;
    QStringList createdTrimmedFiles;

    if (options.trimMedia) {
        const QHash<QString, TrimSpan> trimmable =
            findTrimmableSpans(archivedProject, media, subfolders, options.trimHandleSeconds);

        qint64 totalWork = 0;
        for (const bundle::MediaEntry &entry : media) {
            if (!entry.resourceOf.isEmpty() || entry.role == bundle::MediaRole::Model3d
                || isUnder(entry.originalPath, root) || addon::addonForPath(entry.originalPath))
                continue;
            const QFileInfo info(entry.originalPath);
            if (!info.isFile())
                continue;
            const auto trimIt = trimmable.constFind(entry.originalPath);
            totalWork += (trimIt != trimmable.constEnd()) ? trimIt->estimatedBytes : info.size();
        }

        qint64 doneWork = 0;
        for (const bundle::MediaEntry &entry : media) {
            const auto trimIt = trimmable.constFind(entry.originalPath);
            if (trimIt == trimmable.constEnd() || isUnder(entry.originalPath, root))
                continue;

            const QString folder = QDir(root).filePath(subfolders.value(entry.originalPath, QStringLiteral("Other")));
            if (!QDir().mkpath(folder))
                continue;
            const QString baseName = QFileInfo(entry.originalPath).fileName();
            QString targetPath;
            for (int n = 1;; ++n) {
                const QString candidate = QDir(folder).filePath(numberedName(baseName, n));
                if (!QFileInfo::exists(candidate)) {
                    targetPath = candidate;
                    break;
                }
            }

            bool cancelled = false;
            const qint64 weight = qMax<qint64>(1, trimIt->estimatedBytes);
            auto remuxProgress = [&](double fraction) {
                if (!progress)
                    return true;
                const qint64 clamped = qBound<qint64>(0, qint64(double(weight) * fraction), weight);
                if (!progress(doneWork + clamped, qMax<qint64>(1, totalWork))) {
                    cancelled = true;
                    return false;
                }
                return true;
            };

            TimeUs actualInUs = -1;
            const auto status = drift::remuxRange(entry.originalPath, targetPath,
                                                  trimIt->trimInUs, trimIt->trimOutUs,
                                                  &actualInUs, remuxProgress);
            if (cancelled) {
                QFile::remove(targetPath);
                for (const QString &path : std::as_const(createdTrimmedFiles))
                    QFile::remove(path);
                return std::unexpected(
                    QCoreApplication::translate("ProjectBundle", "Cancelled"));
            }

            const qint64 outSize = QFileInfo(targetPath).size();
            if (status && actualInUs >= 0 && actualInUs <= trimIt->minSrcIn && outSize > 0) {
                createdTrimmedFiles.append(targetPath);
                trimmedPaths.insert(entry.originalPath);
                result.pathRemap.insert(entry.originalPath, targetPath);
                result.trimOffsetsUs.insert(entry.originalPath, actualInUs);
                result.trimmedDurationsUs.insert(
                    entry.originalPath, qMax<TimeUs>(1, trimIt->trimOutUs - actualInUs));
                ++result.trimmedCount;
                result.writtenBytes += outSize;
                doneWork += weight;
            } else {
                QFile::remove(targetPath);
            }
        }

        remainingMedia.reserve(media.size());
        for (const bundle::MediaEntry &entry : media) {
            if (!trimmedPaths.contains(entry.originalPath) && !trimmedPaths.contains(entry.resourceOf))
                remainingMedia.append(entry);
        }

        if (!remainingMedia.isEmpty()) {
            const qint64 copyBase = doneWork;
            const qint64 copyTotal = qMax<qint64>(1, totalWork);
            bundle::ProgressFn copyProgress;
            if (progress) {
                copyProgress = [progress, copyBase, copyTotal](qint64 done, qint64 /*total*/) {
                    return progress(copyBase + done, qMax(copyTotal, copyBase + done));
                };
            }
            QHash<QString, QString> copyRemap;
            const auto collected = bundle::collectToFolder(
                remainingMedia, subfolders, root, /*move=*/false, copyProgress, &copyRemap, nullptr);
            if (!collected) {
                for (const QString &path : std::as_const(createdTrimmedFiles))
                    QFile::remove(path);
                return std::unexpected(collected.error());
            }
            for (auto it = copyRemap.constBegin(); it != copyRemap.constEnd(); ++it) {
                result.pathRemap.insert(it.key(), it.value());
                const auto seq = parseImageSequencePath(it.value());
                if (!seq)
                    result.writtenBytes += QFileInfo(it.value()).size();
            }
            result.copiedCount += int(copyRemap.size());
        }
    } else {
        QHash<QString, QString> copyRemap;
        const auto collected = bundle::collectToFolder(
            media, subfolders, root, /*move=*/false, progress, &copyRemap, nullptr);
        if (!collected)
            return std::unexpected(collected.error());
        for (auto it = copyRemap.constBegin(); it != copyRemap.constEnd(); ++it) {
            result.pathRemap.insert(it.key(), it.value());
            const auto seq = parseImageSequencePath(it.value());
            if (!seq)
                result.writtenBytes += QFileInfo(it.value()).size();
        }
        result.copiedCount += int(copyRemap.size());
    }

    // Count missing collectable files skipped during archiving.
    QSet<QString> seen;
    for (const bundle::MediaEntry &entry : media) {
        if (entry.originalPath.isEmpty() || seen.contains(entry.originalPath))
            continue;
        seen.insert(entry.originalPath);
        if (entry.role == bundle::MediaRole::Model3d || addon::addonForPath(entry.originalPath)
            || isUnder(entry.originalPath, root))
            continue;
        const auto seq = parseImageSequencePath(entry.originalPath);
        const QString backing = seq ? imageSequenceFramePath(*seq, seq->start) : entry.originalPath;
        if (!QFileInfo(backing).isFile())
            ++result.skippedCount;
    }

    return result;
}

void applyTrimOffsets(drift::Project &project,
                      const QHash<QString, TimeUs> &trimOffsetsUs,
                      const QHash<QString, TimeUs> &trimmedDurationsUs)
{
    if (trimOffsetsUs.isEmpty() && trimmedDurationsUs.isEmpty())
        return;

    project.forEachTrackList([&](QList<Track> &tracks) {
        for (Track &track : tracks) {
            for (Clip &clip : track.clips) {
                const auto it = trimOffsetsUs.constFind(clip.path);
                if (it == trimOffsetsUs.constEnd())
                    continue;
                const TimeUs offset = it.value();
                clip.srcIn = qMax<TimeUs>(0, clip.srcIn - offset);
                clip.srcOut = qMax<TimeUs>(clip.srcIn + 1, clip.srcOut - offset);
            }
        }
    });

    for (MediaAsset &asset : project.assets()) {
        const auto it = trimmedDurationsUs.constFind(asset.path);
        if (it != trimmedDurationsUs.constEnd())
            asset.durationUs = it.value();
    }
}

} // namespace drift::archive
