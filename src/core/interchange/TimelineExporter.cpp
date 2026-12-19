#include "core/interchange/TimelineExporter.h"

#include "core/base/Time.h"
#include "core/project/Project.h"
#include "core/project/Track.h"
#include "core/project/clip/Clip.h"
#include "core/project/media/MediaAsset.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QXmlStreamWriter>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace drift::interchange {
namespace {

double projectFpsOrDefault(const Project &project)
{
    return project.fpsExact() > 0.0 ? project.fpsExact() : 30.0;
}

double constantClipGain(const Clip &clip)
{
    const double vol = clip.volume.isEmpty() ? 1.0 : clip.volume.evaluateAt(0);
    return qMax(0.0, vol * clip.normalizeGain);
}

double gainToDb(double gain)
{
    return gain <= 0.0001 ? -96.0 : 20.0 * std::log10(gain);
}

double constantClipOpacity(const Clip &clip)
{
    return clip.opacity.isEmpty() ? 1.0 : qBound(0.0, clip.opacity.evaluateAt(0), 1.0);
}

bool clipHasConstantSpeed(const Clip &clip)
{
    return !clip.hasSpeedCurve() && (clip.reverse || !qFuzzyCompare(clip.effectiveSpeed(), 1.0));
}

bool clipHasStaticTransform(const Clip &clip)
{
    return !clip.positionX.isEmpty() || !clip.positionY.isEmpty() || !clip.scaleX.isEmpty()
        || !clip.scaleY.isEmpty() || !clip.rotation.isEmpty();
}

QString fcpxmlTimeString(TimeUs us, double fps)
{
    if (us <= 0)
        return QStringLiteral("0/1s");
    const qint64 denom = qMax<qint64>(1, llround(fps * 100.0));
    const qint64 num = llround((static_cast<double>(us) / static_cast<double>(kUsPerSecond)) * static_cast<double>(denom));
    return QStringLiteral("%1/%2s").arg(num).arg(denom);
}

QString edlTimecode(TimeUs us, double fps)
{
    const double effFps = fps > 0.0 ? fps : 30.0;
    const qint64 totalFrames = qMax<qint64>(
        0, llround((static_cast<double>(us) / static_cast<double>(kUsPerSecond)) * effFps));
    const int fpsInt = qMax(1, qRound(effFps));
    const qint64 f = totalFrames % fpsInt;
    const qint64 totalSec = totalFrames / fpsInt;
    const qint64 s = totalSec % 60;
    const qint64 totalMin = totalSec / 60;
    const qint64 m = totalMin % 60;
    const qint64 h = totalMin / 60;
    return QStringLiteral("%1:%2:%3:%4")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(f, 2, 10, QLatin1Char('0'));
}

QString vegasTsvTimestamp(TimeUs us)
{
    const qint64 clamped = qMax<qint64>(0, us);
    const qint64 ms = (clamped / 1000) % 1000;
    const qint64 totalSec = clamped / kUsPerSecond;
    const qint64 s = totalSec % 60;
    const qint64 totalMin = totalSec / 60;
    const qint64 m = totalMin % 60;
    const qint64 h = totalMin / 60;
    return QStringLiteral("%1:%2:%3.%4")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(ms, 3, 10, QLatin1Char('0'));
}

QString sanitizeSingleLine(QString text)
{
    text.replace(QLatin1Char('\r'), QLatin1Char(' '))
        .replace(QLatin1Char('\n'), QLatin1Char(' '))
        .replace(QLatin1Char('\t'), QLatin1Char(' '));
    return text.trimmed();
}

QString csvEscape(const QString &field)
{
    const bool needsQuotes = field.contains(QLatin1Char(','))
                             || field.contains(QLatin1Char('"'))
                             || field.contains(QLatin1Char('\n'))
                             || field.contains(QLatin1Char('\r'));
    if (!needsQuotes)
        return field;
    QString quoted = field;
    quoted.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

QString ffmetadataEscape(QString value)
{
    value = sanitizeSingleLine(std::move(value));
    QString out;
    out.reserve(value.size() + 4);
    for (const QChar ch : std::as_const(value)) {
        if (ch == QLatin1Char('\\') || ch == QLatin1Char('=')
            || ch == QLatin1Char(';') || ch == QLatin1Char('#')) {
            out.append(QLatin1Char('\\'));
        }
        out.append(ch);
    }
    return out;
}

QString matroskaTimestamp(TimeUs us)
{
    const qint64 clamped = qMax<qint64>(0, us);
    const qint64 ns = (clamped % kUsPerSecond) * 1000LL;
    const qint64 totalSec = clamped / kUsPerSecond;
    const qint64 s = totalSec % 60;
    const qint64 totalMin = totalSec / 60;
    const qint64 m = totalMin % 60;
    const qint64 h = totalMin / 60;
    return QStringLiteral("%1:%2:%3.%4")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(ns, 9, 10, QLatin1Char('0'));
}

QString youtubeTimestamp(TimeUs us, bool forceHours)
{
    const qint64 totalSec = qMax<qint64>(0, us) / kUsPerSecond;
    const qint64 s = totalSec % 60;
    const qint64 totalMin = totalSec / 60;
    const qint64 m = totalMin % 60;
    const qint64 h = totalMin / 60;
    if (forceHours || h > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2")
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

TimeUs resolveTimelineEndUs(const Project &project)
{
    TimeUs endUs = qMax<TimeUs>(0, project.durationUs());
    for (const Bookmark &bm : project.bookmarks())
        endUs = qMax(endUs, bm.timeUs);
    for (const Region &r : project.regions())
        endUs = qMax(endUs, r.endUs);
    for (const Track &t : project.tracks()) {
        for (const Clip &c : t.clips)
            endUs = qMax(endUs, c.timelineEnd());
    }
    return endUs;
}

QList<MetadataEntry> collectBookmarksAsEntries(const Project &project, TimeUs timelineEndUs)
{
    QList<Bookmark> sorted = project.bookmarks();
    std::stable_sort(sorted.begin(), sorted.end(), [](const Bookmark &a, const Bookmark &b) {
        return a.timeUs < b.timeUs;
    });
    QList<MetadataEntry> out;
    out.reserve(sorted.size());
    for (int i = 0; i < sorted.size(); ++i) {
        const Bookmark &bm = sorted.at(i);
        const TimeUs startUs = qMax<TimeUs>(0, bm.timeUs);
        const TimeUs nextStart = (i + 1 < sorted.size())
                                     ? qMax(startUs, sorted.at(i + 1).timeUs)
                                     : qMax(startUs, timelineEndUs);
        MetadataEntry entry;
        entry.type = QStringLiteral("chapter");
        entry.title = sanitizeSingleLine(bm.label);
        if (entry.title.isEmpty())
            entry.title = QStringLiteral("Chapter %1").arg(i + 1);
        entry.startUs = startUs;
        entry.endUs = qMax(startUs, nextStart);
        entry.color = bm.color.isValid() ? bm.color.name(QColor::HexRgb) : QString();
        out.append(entry);
    }
    return out;
}

QList<MetadataEntry> collectRegionsAsEntries(const Project &project)
{
    QList<Region> sorted = project.regions();
    std::stable_sort(sorted.begin(), sorted.end(), [](const Region &a, const Region &b) {
        if (a.startUs != b.startUs)
            return a.startUs < b.startUs;
        return a.endUs < b.endUs;
    });
    QList<MetadataEntry> out;
    out.reserve(sorted.size());
    for (int i = 0; i < sorted.size(); ++i) {
        const Region &r = sorted.at(i);
        MetadataEntry entry;
        entry.type = QStringLiteral("region");
        entry.title = sanitizeSingleLine(r.label);
        if (entry.title.isEmpty())
            entry.title = QStringLiteral("Region %1").arg(i + 1);
        entry.startUs = qMax<TimeUs>(0, r.startUs);
        entry.endUs = qMax(entry.startUs, r.endUs);
        entry.color = r.color;
        out.append(entry);
    }
    return out;
}

QList<MetadataEntry> collectClipsAsEntries(const Project &project)
{
    QList<MetadataEntry> out;
    const QList<Track> &tracks = project.tracks();
    for (int t = 0; t < tracks.size(); ++t) {
        const Track &track = tracks.at(t);
        if (track.hidden || track.isAdjustment())
            continue;
        const QString trackName = !track.name.trimmed().isEmpty()
                                      ? sanitizeSingleLine(track.name)
                                      : QStringLiteral("Track %1").arg(t + 1);
        for (const Clip &c : track.clips) {
            if (c.timelineDuration <= 0)
                continue;
            MetadataEntry entry;
            entry.type = QStringLiteral("clip");
            entry.trackName = trackName;
            entry.title = sanitizeSingleLine(c.name);
            if (entry.title.isEmpty())
                entry.title = QFileInfo(c.path).completeBaseName();
            if (entry.title.isEmpty())
                entry.title = QStringLiteral("Segment");
            entry.startUs = qMax<TimeUs>(0, c.timelineStart);
            entry.endUs = qMax(entry.startUs, c.timelineEnd());
            entry.sourcePath = c.path;
            out.append(entry);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const MetadataEntry &a, const MetadataEntry &b) {
        if (a.startUs != b.startUs)
            return a.startUs < b.startUs;
        if (a.endUs != b.endUs)
            return a.endUs < b.endUs;
        return a.trackName < b.trackName;
    });
    return out;
}

int typeSortRank(const QString &type)
{
    if (type == QLatin1String("chapter"))
        return 0;
    if (type == QLatin1String("region"))
        return 1;
    return 2;
}

bool writePayloadToFile(const QString &filePath, const QByteArray &payload, QString *error)
{
    if (filePath.trimmed().isEmpty()) {
        if (error)
            *error = QStringLiteral("Output path is empty");
        return false;
    }
    if (payload.isEmpty()) {
        if (error && error->isEmpty())
            *error = QStringLiteral("Failed to serialize timeline metadata");
        return false;
    }
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("Could not write file: %1").arg(file.errorString());
        return false;
    }
    if (file.write(payload) != payload.size()) {
        if (error)
            *error = QStringLiteral("Incomplete write to %1").arg(filePath);
        return false;
    }
    file.close();
    return true;
}

QJsonObject otioRationalTime(TimeUs us, double fps)
{
    const qint64 frames = llround((static_cast<double>(us) / static_cast<double>(kUsPerSecond)) * fps);
    return QJsonObject{
        {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("RationalTime.1")},
        {QStringLiteral("value"), static_cast<double>(frames)},
        {QStringLiteral("rate"), fps},
    };
}

QJsonObject otioTimeRange(TimeUs startUs, TimeUs durUs, double fps)
{
    return QJsonObject{
        {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("TimeRange.1")},
        {QStringLiteral("start_time"), otioRationalTime(startUs, fps)},
        {QStringLiteral("duration"), otioRationalTime(durUs, fps)},
    };
}

QString mediaSrcUrl(const QString &path)
{
    if (path.isEmpty())
        return {};
    if (path.startsWith(QLatin1String("file://"), Qt::CaseInsensitive))
        return path;
    return QUrl::fromLocalFile(path).toString();
}

} // namespace

QList<ChapterSpan> chapterSpans(const Project &project, TimeUs rangeStartUs, TimeUs rangeEndUs)
{
    const TimeUs effectiveEndUs = rangeEndUs < 0 ? project.durationUs() : rangeEndUs;
    if (effectiveEndUs <= rangeStartUs)
        return {};

    QList<const Bookmark *> filtered;
    for (const Bookmark &bm : project.bookmarks()) {
        if (bm.timeUs >= rangeStartUs && bm.timeUs < effectiveEndUs)
            filtered.append(&bm);
    }

    std::stable_sort(filtered.begin(), filtered.end(), [](const Bookmark *a, const Bookmark *b) {
        return a->timeUs < b->timeUs;
    });

    QList<const Bookmark *> deduped;
    deduped.reserve(filtered.size());
    for (const Bookmark *bm : filtered) {
        if (!deduped.isEmpty() && deduped.last()->timeUs == bm->timeUs)
            continue;
        deduped.append(bm);
    }

    QList<ChapterSpan> spans;
    spans.reserve(deduped.size());
    const int count = static_cast<int>(deduped.size());
    for (int i = 0; i < count; ++i) {
        const Bookmark *bm = deduped.at(i);
        const TimeUs startUs = bm->timeUs;
        const TimeUs endUs = (i + 1 < count) ? deduped.at(i + 1)->timeUs : effectiveEndUs;
        if (endUs <= startUs)
            continue;
        const QString trimmed = bm->label.trimmed();
        ChapterSpan span;
        span.index = static_cast<int>(spans.size()) + 1;
        span.startUs = startUs;
        span.endUs = endUs;
        span.title = trimmed.isEmpty() ? QStringLiteral("Chapter %1").arg(span.index) : trimmed;
        span.color = bm->color;
        spans.append(span);
    }
    return spans;
}

QString formatYouTubeTimestamp(TimeUs us)
{
    const qint64 totalSec = us <= 0 ? 0 : (us / kUsPerSecond);
    const qint64 s = totalSec % 60;
    const qint64 totalMin = totalSec / 60;
    const qint64 m = totalMin % 60;
    const qint64 h = totalMin / 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString sanitizeChapterFilename(int index, int totalCount, const QString &title)
{
    const int width = qMax(2, static_cast<int>(QString::number(qMax(1, totalCount)).size()));
    QString clean;
    clean.reserve(title.size());
    for (const QChar ch : title) {
        const ushort u = ch.unicode();
        if (u < 0x20 || u == 0x7f
            || ch == QLatin1Char('/') || ch == QLatin1Char('\\') || ch == QLatin1Char(':')
            || ch == QLatin1Char('*') || ch == QLatin1Char('?') || ch == QLatin1Char('"')
            || ch == QLatin1Char('<') || ch == QLatin1Char('>') || ch == QLatin1Char('|')) {
            clean.append(QLatin1Char('_'));
        } else {
            clean.append(ch);
        }
    }
    clean = clean.simplified();
    if (clean.isEmpty())
        clean = QStringLiteral("Chapter");
    return QStringLiteral("%1 - %2").arg(index, width, 10, QLatin1Char('0')).arg(clean);
}

QByteArray exportToFcpxml(const Project &project)
{
    const double fps = projectFpsOrDefault(project);
    const QString projName = project.name().isEmpty() ? QStringLiteral("Drift Project") : project.name();

    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(2);
    xml.writeStartDocument();
    xml.writeDTD(QStringLiteral("<!DOCTYPE fcpxml>"));

    xml.writeStartElement(QStringLiteral("fcpxml"));
    xml.writeAttribute(QStringLiteral("version"), QStringLiteral("1.10"));

    xml.writeStartElement(QStringLiteral("resources"));
    xml.writeStartElement(QStringLiteral("format"));
    xml.writeAttribute(QStringLiteral("id"), QStringLiteral("r1"));
    xml.writeAttribute(QStringLiteral("name"),
                       QStringLiteral("FFVideoFormat%1p%2").arg(project.height()).arg(qRound(fps)));
    xml.writeAttribute(QStringLiteral("frameDuration"),
                       QStringLiteral("100/%1s").arg(qMax<qint64>(1, llround(fps * 100.0))));
    xml.writeAttribute(QStringLiteral("width"), QString::number(qMax(1, project.width())));
    xml.writeAttribute(QStringLiteral("height"), QString::number(qMax(1, project.height())));
    xml.writeEndElement(); // format

    QHash<QString, QString> pathToResId;
    int nextRes = 2;
    auto registerAsset = [&](const QString &path, const QString &name, TimeUs durUs, bool hasVideo, bool hasAudio) {
        if (path.isEmpty())
            return QString();
        auto existing = pathToResId.constFind(path);
        if (existing != pathToResId.constEnd())
            return existing.value();
        const QString rid = QStringLiteral("r%1").arg(nextRes++);
        pathToResId.insert(path, rid);

        xml.writeStartElement(QStringLiteral("asset"));
        xml.writeAttribute(QStringLiteral("id"), rid);
        xml.writeAttribute(QStringLiteral("name"),
                           name.isEmpty() ? QFileInfo(path).fileName() : name);
        xml.writeAttribute(QStringLiteral("src"), mediaSrcUrl(path));
        xml.writeAttribute(QStringLiteral("start"), QStringLiteral("0/1s"));
        xml.writeAttribute(QStringLiteral("duration"),
                           fcpxmlTimeString(durUs > 0 ? durUs : 10 * kUsPerSecond, fps));
        xml.writeAttribute(QStringLiteral("hasVideo"), hasVideo ? QStringLiteral("1") : QStringLiteral("0"));
        xml.writeAttribute(QStringLiteral("hasAudio"), hasAudio ? QStringLiteral("1") : QStringLiteral("0"));
        xml.writeEndElement(); // asset
        return rid;
    };

    for (const QString &aid : project.assetOrder()) {
        if (const MediaAsset *asset = project.asset(aid)) {
            const bool isAudio = (asset->kind == MediaKind::Audio);
            const bool hasVideo = !isAudio;
            const bool hasAudio = isAudio || asset->hasAudio;
            registerAsset(asset->path, asset->name, asset->durationUs, hasVideo, hasAudio);
        }
    }
    for (const Track &track : project.tracks()) {
        for (const Clip &clip : track.clips) {
            if (!clip.path.isEmpty() && !pathToResId.contains(clip.path)) {
                const bool isAudio = (clip.type == ClipType::Audio);
                registerAsset(clip.path, clip.name, qMax(clip.srcOut, clip.timelineDuration), !isAudio, isAudio);
            }
        }
    }
    bool hasTitleClips = false;
    for (const Track &track : project.tracks()) {
        if (track.isAdjustment() || track.hidden)
            continue;
        for (const Clip &clip : track.clips) {
            if (clip.type == ClipType::Text) {
                hasTitleClips = true;
                break;
            }
        }
        if (hasTitleClips)
            break;
    }
    if (hasTitleClips) {
        xml.writeStartElement(QStringLiteral("effect"));
        xml.writeAttribute(QStringLiteral("id"), QStringLiteral("r_title"));
        xml.writeAttribute(QStringLiteral("name"), QStringLiteral("Basic Title"));
        xml.writeAttribute(QStringLiteral("uid"),
                           QStringLiteral(".../Titles.localized/Bumper:Opener.localized/Basic Title.localized/Basic Title.moti"));
        xml.writeEndElement(); // effect
    }
    xml.writeEndElement(); // resources

    xml.writeStartElement(QStringLiteral("library"));
    xml.writeStartElement(QStringLiteral("event"));
    xml.writeAttribute(QStringLiteral("name"), projName);
    xml.writeStartElement(QStringLiteral("project"));
    xml.writeAttribute(QStringLiteral("name"), projName);

    xml.writeStartElement(QStringLiteral("sequence"));
    xml.writeAttribute(QStringLiteral("format"), QStringLiteral("r1"));
    xml.writeAttribute(QStringLiteral("duration"), fcpxmlTimeString(qMax<TimeUs>(0, project.durationUs()), fps));
    xml.writeAttribute(QStringLiteral("tcStart"), QStringLiteral("0/1s"));
    xml.writeAttribute(QStringLiteral("tcFormat"), QStringLiteral("NDF"));

    xml.writeStartElement(QStringLiteral("spine"));

    const Track *primaryTrack = nullptr;
    for (const Track &track : project.tracks()) {
        if (!track.isAdjustment() && !track.hidden && track.type == TrackType::Video) {
            primaryTrack = &track;
            break;
        }
    }
    if (!primaryTrack) {
        for (const Track &track : project.tracks()) {
            if (!track.isAdjustment() && !track.hidden) {
                primaryTrack = &track;
                break;
            }
        }
    }

    struct Connected {
        const Clip *clip;
        int lane;
    };
    QList<Connected> connected;
    int nextVideoLane = 1;
    int nextAudioLane = -1;
    for (const Track &track : project.tracks()) {
        if (&track == primaryTrack || track.isAdjustment() || track.hidden)
            continue;
        const bool audio = track.type == TrackType::Audio;
        const int lane = audio ? nextAudioLane-- : nextVideoLane++;
        for (const Clip &clip : track.clips) {
            if (clip.type != ClipType::Text && pathToResId.value(clip.path).isEmpty())
                continue;
            connected.append({&clip, lane});
        }
    }

    QList<const Clip *> primaryClips;
    if (primaryTrack) {
        for (const Clip &clip : primaryTrack->clips)
            primaryClips.append(&clip);
    }
    std::sort(primaryClips.begin(), primaryClips.end(), [](const Clip *a, const Clip *b) {
        return a->timelineStart < b->timelineStart;
    });

    struct SpineItem {
        const Clip *clip = nullptr; // null for a gap
        TimeUs start = 0;
        TimeUs duration = 0;
    };
    QList<SpineItem> spine;
    TimeUs cursorUs = 0;
    for (const Clip *clip : primaryClips) {
        const bool usable = (clip->type == ClipType::Text) || !pathToResId.value(clip->path).isEmpty();
        const TimeUs start = qMax(clip->timelineStart, cursorUs);
        if (start > cursorUs)
            spine.append({nullptr, cursorUs, start - cursorUs});
        const TimeUs dur = qMax<TimeUs>(0, clip->timelineEnd() - start);
        if (dur <= 0)
            continue;
        spine.append({usable ? clip : nullptr, start, dur});
        cursorUs = start + dur;
    }

    const TimeUs frameUs = static_cast<TimeUs>(kUsPerSecond / fps);
    TimeUs neededEnd = cursorUs;
    for (const Connected &c : connected)
        neededEnd = qMax(neededEnd, qMax<TimeUs>(0, c.clip->timelineStart) + c.clip->timelineDuration);
    for (const Bookmark &bm : project.bookmarks())
        neededEnd = qMax(neededEnd, qMax<TimeUs>(0, bm.timeUs) + frameUs);
    for (const Region &reg : project.regions())
        neededEnd = qMax(neededEnd, qMax<TimeUs>(0, reg.endUs));
    if (neededEnd > cursorUs)
        spine.append({nullptr, cursorUs, neededEnd - cursorUs});

    auto itemIndexAt = [&](TimeUs t) {
        for (int i = 0; i < spine.size(); ++i) {
            if (t >= spine.at(i).start && t < spine.at(i).start + spine.at(i).duration)
                return i;
        }
        return spine.isEmpty() ? -1 : static_cast<int>(spine.size()) - 1;
    };
    auto localStart = [](const SpineItem &item) { return item.clip ? item.clip->srcIn : TimeUs(0); };

    QList<QList<Connected>> itemConnected(spine.size());
    QList<QList<const Bookmark *>> itemMarkers(spine.size());
    QList<QList<const Region *>> itemRegions(spine.size());
    for (const Connected &c : connected) {
        const int idx = itemIndexAt(qMax<TimeUs>(0, c.clip->timelineStart));
        if (idx >= 0)
            itemConnected[idx].append(c);
    }
    for (const Bookmark &bm : project.bookmarks()) {
        const int idx = itemIndexAt(qMax<TimeUs>(0, bm.timeUs));
        if (idx >= 0)
            itemMarkers[idx].append(&bm);
    }
    for (const Region &reg : project.regions()) {
        const int idx = itemIndexAt(qMax<TimeUs>(0, reg.startUs));
        if (idx >= 0)
            itemRegions[idx].append(&reg);
    }

    const QString frameDur = QStringLiteral("100/%1s").arg(qMax<qint64>(1, llround(fps * 100.0)));
    int nextStyleIdx = 1;
    auto writeClipAdjustments = [&](const Clip &clip, TimeUs start, TimeUs duration) {
        if (clipHasConstantSpeed(clip)) {
            const TimeUs srcSpan = clip.srcOut > clip.srcIn
                ? (clip.srcOut - clip.srcIn)
                : static_cast<TimeUs>(llround(static_cast<double>(duration) * clip.effectiveSpeed()));
            xml.writeStartElement(QStringLiteral("timeMap"));
            xml.writeStartElement(QStringLiteral("timept"));
            xml.writeAttribute(QStringLiteral("time"), QStringLiteral("0/1s"));
            xml.writeAttribute(QStringLiteral("value"),
                               fcpxmlTimeString(clip.reverse ? (start + srcSpan) : start, fps));
            xml.writeEndElement();
            xml.writeStartElement(QStringLiteral("timept"));
            xml.writeAttribute(QStringLiteral("time"), fcpxmlTimeString(duration, fps));
            xml.writeAttribute(QStringLiteral("value"),
                               fcpxmlTimeString(clip.reverse ? start : (start + srcSpan), fps));
            xml.writeEndElement();
            xml.writeEndElement(); // timeMap
        }
        if (clipHasStaticTransform(clip)) {
            xml.writeStartElement(QStringLiteral("adjust-transform"));
            const double sx = clip.scaleX.isEmpty() ? 1.0 : clip.scaleX.evaluateAt(0);
            const double sy = clip.scaleY.isEmpty() ? 1.0 : clip.scaleY.evaluateAt(0);
            xml.writeAttribute(QStringLiteral("scale"),
                               QStringLiteral("%1 %2").arg(sx, 0, 'f', 4).arg(sy, 0, 'f', 4));
            if (!clip.rotation.isEmpty()) {
                const double rot = clip.rotation.evaluateAt(0);
                if (!qFuzzyIsNull(rot))
                    xml.writeAttribute(QStringLiteral("rotation"), QString::number(rot, 'f', 3));
            }
            if (!clip.positionX.isEmpty() || !clip.positionY.isEmpty()) {
                const double halfW = project.width() > 0 ? project.width() * 0.5 : 0.0;
                const double halfH = project.height() > 0 ? project.height() * 0.5 : 0.0;
                const double px = clip.positionX.isEmpty() ? 0.0 : (clip.positionX.evaluateAt(0) - halfW);
                const double py = clip.positionY.isEmpty() ? 0.0 : (clip.positionY.evaluateAt(0) - halfH);
                xml.writeAttribute(QStringLiteral("position"),
                                   QStringLiteral("%1 %2").arg(px, 0, 'f', 2).arg(py, 0, 'f', 2));
            }
            xml.writeEndElement(); // adjust-transform
        }
        const double opacity = constantClipOpacity(clip);
        if (!qFuzzyCompare(opacity, 1.0)) {
            xml.writeStartElement(QStringLiteral("adjust-blend"));
            xml.writeAttribute(QStringLiteral("amount"), QString::number(opacity, 'f', 4));
            xml.writeEndElement();
        }
        const double gain = constantClipGain(clip);
        if (!qFuzzyCompare(gain, 1.0)) {
            xml.writeStartElement(QStringLiteral("adjust-volume"));
            xml.writeAttribute(QStringLiteral("amount"), QStringLiteral("%1dB").arg(gainToDb(gain), 0, 'f', 2));
            xml.writeEndElement();
        }
    };
    auto writeTitleElement = [&](const Clip &clip, TimeUs offset, TimeUs duration, int lane) {
        const QString styleId = QStringLiteral("ts%1").arg(nextStyleIdx++);
        xml.writeStartElement(QStringLiteral("title"));
        xml.writeAttribute(QStringLiteral("ref"), QStringLiteral("r_title"));
        xml.writeAttribute(QStringLiteral("name"), clip.name.isEmpty() ? QStringLiteral("Title") : clip.name);
        if (lane != 0)
            xml.writeAttribute(QStringLiteral("lane"), QString::number(lane));
        xml.writeAttribute(QStringLiteral("offset"), fcpxmlTimeString(offset, fps));
        xml.writeAttribute(QStringLiteral("start"), QStringLiteral("0/1s"));
        xml.writeAttribute(QStringLiteral("duration"), fcpxmlTimeString(duration, fps));
        xml.writeAttribute(QStringLiteral("enabled"), clip.enabled ? QStringLiteral("1") : QStringLiteral("0"));
        xml.writeStartElement(QStringLiteral("text"));
        xml.writeStartElement(QStringLiteral("text-style"));
        xml.writeAttribute(QStringLiteral("ref"), styleId);
        xml.writeCharacters(clip.textContent);
        xml.writeEndElement(); // text-style
        xml.writeEndElement(); // text
        xml.writeStartElement(QStringLiteral("text-style-def"));
        xml.writeAttribute(QStringLiteral("id"), styleId);
        xml.writeStartElement(QStringLiteral("text-style"));
        xml.writeAttribute(QStringLiteral("font"),
                           clip.textStyle.fontFamily.isEmpty() ? QStringLiteral("Inter") : clip.textStyle.fontFamily);
        xml.writeAttribute(QStringLiteral("fontSize"), QString::number(qMax(1, clip.textStyle.pixelSize)));
        xml.writeEndElement(); // text-style
        xml.writeEndElement(); // text-style-def
        writeClipAdjustments(clip, 0, duration);
        xml.writeEndElement(); // title
    };
    auto writeAssetClip = [&](const Clip &clip, TimeUs offset, TimeUs start, int lane) {
        if (clip.type == ClipType::Text) {
            writeTitleElement(clip, offset, clip.timelineDuration, lane);
            return;
        }
        xml.writeStartElement(QStringLiteral("asset-clip"));
        xml.writeAttribute(QStringLiteral("ref"), pathToResId.value(clip.path));
        xml.writeAttribute(QStringLiteral("name"), clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name);
        if (lane != 0)
            xml.writeAttribute(QStringLiteral("lane"), QString::number(lane));
        xml.writeAttribute(QStringLiteral("offset"), fcpxmlTimeString(offset, fps));
        xml.writeAttribute(QStringLiteral("start"), fcpxmlTimeString(start, fps));
        xml.writeAttribute(QStringLiteral("duration"), fcpxmlTimeString(clip.timelineDuration, fps));
        xml.writeAttribute(QStringLiteral("enabled"), clip.enabled ? QStringLiteral("1") : QStringLiteral("0"));
        writeClipAdjustments(clip, start, clip.timelineDuration);
        xml.writeEndElement();
    };

    for (int i = 0; i < spine.size(); ++i) {
        const SpineItem &item = spine.at(i);
        const bool isTitleSpine = item.clip && item.clip->type == ClipType::Text;
        if (isTitleSpine) {
            const QString styleId = QStringLiteral("ts%1").arg(nextStyleIdx++);
            xml.writeStartElement(QStringLiteral("title"));
            xml.writeAttribute(QStringLiteral("ref"), QStringLiteral("r_title"));
            xml.writeAttribute(QStringLiteral("name"),
                               item.clip->name.isEmpty() ? QStringLiteral("Title") : item.clip->name);
            xml.writeAttribute(QStringLiteral("enabled"),
                               item.clip->enabled ? QStringLiteral("1") : QStringLiteral("0"));
            xml.writeAttribute(QStringLiteral("offset"), fcpxmlTimeString(item.start, fps));
            xml.writeAttribute(QStringLiteral("start"), QStringLiteral("0/1s"));
            xml.writeAttribute(QStringLiteral("duration"), fcpxmlTimeString(item.duration, fps));
            xml.writeStartElement(QStringLiteral("text"));
            xml.writeStartElement(QStringLiteral("text-style"));
            xml.writeAttribute(QStringLiteral("ref"), styleId);
            xml.writeCharacters(item.clip->textContent);
            xml.writeEndElement(); // text-style
            xml.writeEndElement(); // text
            xml.writeStartElement(QStringLiteral("text-style-def"));
            xml.writeAttribute(QStringLiteral("id"), styleId);
            xml.writeStartElement(QStringLiteral("text-style"));
            xml.writeAttribute(QStringLiteral("font"),
                               item.clip->textStyle.fontFamily.isEmpty() ? QStringLiteral("Inter")
                                                                         : item.clip->textStyle.fontFamily);
            xml.writeAttribute(QStringLiteral("fontSize"),
                               QString::number(qMax(1, item.clip->textStyle.pixelSize)));
            xml.writeEndElement(); // text-style
            xml.writeEndElement(); // text-style-def
            writeClipAdjustments(*item.clip, 0, item.duration);
        } else if (item.clip) {
            xml.writeStartElement(QStringLiteral("asset-clip"));
            xml.writeAttribute(QStringLiteral("ref"), pathToResId.value(item.clip->path));
            xml.writeAttribute(QStringLiteral("name"),
                               item.clip->name.isEmpty() ? QFileInfo(item.clip->path).fileName() : item.clip->name);
            xml.writeAttribute(QStringLiteral("enabled"),
                               item.clip->enabled ? QStringLiteral("1") : QStringLiteral("0"));
            xml.writeAttribute(QStringLiteral("offset"), fcpxmlTimeString(item.start, fps));
            xml.writeAttribute(QStringLiteral("start"), fcpxmlTimeString(localStart(item), fps));
            xml.writeAttribute(QStringLiteral("duration"), fcpxmlTimeString(item.duration, fps));
            writeClipAdjustments(*item.clip, localStart(item), item.duration);
        } else {
            xml.writeStartElement(QStringLiteral("gap"));
            xml.writeAttribute(QStringLiteral("name"), QStringLiteral("Gap"));
            xml.writeAttribute(QStringLiteral("offset"), fcpxmlTimeString(item.start, fps));
            xml.writeAttribute(QStringLiteral("start"), fcpxmlTimeString(localStart(item), fps));
            xml.writeAttribute(QStringLiteral("duration"), fcpxmlTimeString(item.duration, fps));
        }

        for (const Connected &c : itemConnected.at(i)) {
            const TimeUs local = localStart(item) + qMax<TimeUs>(0, c.clip->timelineStart) - item.start;
            writeAssetClip(*c.clip, local, c.clip->srcIn, c.lane);
        }
        for (const Bookmark *bm : itemMarkers.at(i)) {
            xml.writeStartElement(QStringLiteral("marker"));
            xml.writeAttribute(QStringLiteral("start"),
                               fcpxmlTimeString(localStart(item) + qMax<TimeUs>(0, bm->timeUs) - item.start, fps));
            xml.writeAttribute(QStringLiteral("duration"), frameDur);
            xml.writeAttribute(QStringLiteral("value"), bm->label.isEmpty() ? QStringLiteral("Marker") : bm->label);
            xml.writeEndElement();
        }
        for (const Region *reg : itemRegions.at(i)) {
            xml.writeStartElement(QStringLiteral("chapter-marker"));
            xml.writeAttribute(QStringLiteral("start"),
                               fcpxmlTimeString(localStart(item) + qMax<TimeUs>(0, reg->startUs) - item.start, fps));
            xml.writeAttribute(QStringLiteral("duration"),
                               fcpxmlTimeString(qMax<TimeUs>(0, reg->endUs - reg->startUs), fps));
            xml.writeAttribute(QStringLiteral("value"), reg->label.isEmpty() ? QStringLiteral("Region") : reg->label);
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }

    xml.writeEndElement(); // spine
    xml.writeEndElement(); // sequence
    xml.writeEndElement(); // project
    xml.writeEndElement(); // event
    xml.writeEndElement(); // library
    xml.writeEndElement(); // fcpxml
    xml.writeEndDocument();
    return out;
}

QByteArray exportToEdl(const Project &project)
{
    const double fps = projectFpsOrDefault(project);
    const QString projName = project.name().isEmpty() ? QStringLiteral("DRIFT_PROJECT") : project.name();

    QStringList lines;
    lines << QStringLiteral("TITLE: %1").arg(projName);
    lines << (project.dropFrame() ? QStringLiteral("FCM: DROP FRAME")
                                  : QStringLiteral("FCM: NON-DROP FRAME"));
    lines << QStringLiteral("* FPS: %1").arg(fps, 0, 'f', 3);
    lines << QString();

    struct EdlRow {
        const Track *track = nullptr;
        const Clip *clip = nullptr;
    };
    QList<EdlRow> rows;
    for (const Track &track : project.tracks()) {
        if (track.isAdjustment() || track.hidden)
            continue;
        if (track.type != TrackType::Video && track.type != TrackType::Audio)
            continue;
        for (const Clip &clip : track.clips) {
            if (!clip.enabled || clip.timelineDuration <= 0)
                continue;
            rows.append({&track, &clip});
        }
    }

    std::stable_sort(rows.begin(), rows.end(), [](const EdlRow &a, const EdlRow &b) {
        if (a.clip->timelineStart != b.clip->timelineStart)
            return a.clip->timelineStart < b.clip->timelineStart;
        return static_cast<int>(a.track->type) < static_cast<int>(b.track->type);
    });

    int evNum = 1;
    for (const EdlRow &r : rows) {
        const QString chan = (r.track->type == TrackType::Audio) ? QStringLiteral("A") : QStringLiteral("V");
        const QString reel = QStringLiteral("AX");
        const QString srcIn = Project::formatTimecode(r.clip->srcIn, project.fpsNum(), project.fpsDen(), project.dropFrame());
        const QString srcOut = Project::formatTimecode(qMax(r.clip->srcIn, r.clip->srcOut), project.fpsNum(), project.fpsDen(), project.dropFrame());
        const QString recIn = Project::formatTimecode(r.clip->timelineStart, project.fpsNum(), project.fpsDen(), project.dropFrame());
        const QString recOut = Project::formatTimecode(r.clip->timelineEnd(), project.fpsNum(), project.fpsDen(), project.dropFrame());

        lines << QStringLiteral("%1  %2       %3     C        %4 %5 %6 %7")
                     .arg(evNum, 3, 10, QLatin1Char('0'))
                     .arg(reel, -8)
                     .arg(chan, -5)
                     .arg(srcIn, srcOut, recIn, recOut);

        const QString clipName = r.clip->name.isEmpty() ? QFileInfo(r.clip->path).fileName() : r.clip->name;
        if (!clipName.isEmpty())
            lines << QStringLiteral("* FROM CLIP NAME: %1").arg(clipName);
        if (!r.clip->path.isEmpty())
            lines << QStringLiteral("* SOURCE FILE: %1").arg(r.clip->path);
        ++evNum;
    }

    for (const Bookmark &bm : project.bookmarks()) {
        lines << QStringLiteral("* LOC: %1 BLUE %2")
                     .arg(Project::formatTimecode(bm.timeUs, project.fpsNum(), project.fpsDen(), project.dropFrame()),
                          bm.label.isEmpty() ? QStringLiteral("Marker") : bm.label);
    }

    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportToOtio(const Project &project)
{
    const double fps = projectFpsOrDefault(project);

    QJsonArray markerArr;
    for (const Bookmark &bm : project.bookmarks()) {
        markerArr.append(QJsonObject{
            {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Marker.2")},
            {QStringLiteral("name"), bm.label.isEmpty() ? QStringLiteral("Marker") : bm.label},
            {QStringLiteral("color"), QStringLiteral("BLUE")},
            {QStringLiteral("marked_range"), otioTimeRange(bm.timeUs, 0, fps)},
        });
    }
    for (const Region &reg : project.regions()) {
        markerArr.append(QJsonObject{
            {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Marker.2")},
            {QStringLiteral("name"), reg.label.isEmpty() ? QStringLiteral("Region") : reg.label},
            {QStringLiteral("color"), QStringLiteral("GREEN")},
            {QStringLiteral("marked_range"), otioTimeRange(reg.startUs, qMax<TimeUs>(0, reg.endUs - reg.startUs), fps)},
        });
    }

    QJsonArray trackArr;
    int tIdx = 1;
    for (const Track &track : project.tracks()) {
        if (track.isAdjustment() || track.hidden)
            continue;
        const bool isAudio = (track.type == TrackType::Audio);
        QList<Clip> sortedClips = track.clips;
        std::sort(sortedClips.begin(), sortedClips.end(), [](const Clip &a, const Clip &b) {
            return a.timelineStart < b.timelineStart;
        });

        QJsonArray children;
        TimeUs cursorUs = 0;
        for (const Clip &clip : sortedClips) {
            if (clip.timelineStart > cursorUs) {
                children.append(QJsonObject{
                    {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Gap.1")},
                    {QStringLiteral("name"), QStringLiteral("Gap")},
                    {QStringLiteral("source_range"), otioTimeRange(0, clip.timelineStart - cursorUs, fps)},
                });
            }
            const TimeUs srcDur = clip.srcOut > clip.srcIn ? clip.srcOut - clip.srcIn : clip.timelineDuration;
            QJsonObject mediaRef;
            if (clip.type == ClipType::Text) {
                mediaRef = QJsonObject{
                    {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("GeneratorReference.1")},
                    {QStringLiteral("name"), clip.name.isEmpty() ? QStringLiteral("Title") : clip.name},
                    {QStringLiteral("generator_kind"), QStringLiteral("Title")},
                    {QStringLiteral("available_range"), otioTimeRange(0, qMax<TimeUs>(1, clip.timelineDuration), fps)},
                    {QStringLiteral("parameters"),
                     QJsonObject{{QStringLiteral("text"), clip.textContent},
                                 {QStringLiteral("fontFamily"), clip.textStyle.fontFamily},
                                 {QStringLiteral("pixelSize"), clip.textStyle.pixelSize}}},
                };
            } else {
                mediaRef = QJsonObject{
                    {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("ExternalReference.1")},
                    {QStringLiteral("name"), clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name},
                    {QStringLiteral("target_url"), mediaSrcUrl(clip.path)},
                    {QStringLiteral("available_range"), otioTimeRange(0, qMax(clip.srcOut, srcDur), fps)},
                };
            }
            QJsonObject clipObj{
                {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Clip.1")},
                {QStringLiteral("name"), clip.name.isEmpty() ? QStringLiteral("Clip") : clip.name},
                {QStringLiteral("enabled"), clip.enabled},
                {QStringLiteral("source_range"), otioTimeRange(clip.srcIn, clip.timelineDuration, fps)},
                {QStringLiteral("media_reference"), mediaRef},
            };
            if (clipHasConstantSpeed(clip)) {
                const double scalar = clip.reverse ? -clip.effectiveSpeed() : clip.effectiveSpeed();
                clipObj.insert(QStringLiteral("effects"),
                               QJsonArray{QJsonObject{
                                   {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("LinearTimeWarp.1")},
                                   {QStringLiteral("name"), QStringLiteral("Speed")},
                                   {QStringLiteral("effect_name"), QStringLiteral("LinearTimeWarp")},
                                   {QStringLiteral("time_scalar"), scalar},
                               }});
            }
            QJsonObject driftMeta;
            const double gain = constantClipGain(clip);
            if (!qFuzzyCompare(gain, 1.0)) {
                driftMeta.insert(QStringLiteral("gain"), gain);
                driftMeta.insert(QStringLiteral("volumeDb"), gainToDb(gain));
            }
            const double opacity = constantClipOpacity(clip);
            if (!qFuzzyCompare(opacity, 1.0))
                driftMeta.insert(QStringLiteral("opacity"), opacity);
            if (!clip.scaleX.isEmpty())
                driftMeta.insert(QStringLiteral("scaleX"), clip.scaleX.evaluateAt(0));
            if (!clip.scaleY.isEmpty())
                driftMeta.insert(QStringLiteral("scaleY"), clip.scaleY.evaluateAt(0));
            if (!clip.rotation.isEmpty())
                driftMeta.insert(QStringLiteral("rotation"), clip.rotation.evaluateAt(0));
            if (!clip.positionX.isEmpty())
                driftMeta.insert(QStringLiteral("positionX"), clip.positionX.evaluateAt(0));
            if (!clip.positionY.isEmpty())
                driftMeta.insert(QStringLiteral("positionY"), clip.positionY.evaluateAt(0));
            if (!driftMeta.isEmpty())
                clipObj.insert(QStringLiteral("metadata"), QJsonObject{{QStringLiteral("drift"), driftMeta}});
            children.append(clipObj);
            cursorUs = qMax(cursorUs, clip.timelineEnd());
        }

        QJsonObject trackObj{
            {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Track.1")},
            {QStringLiteral("name"), track.name.isEmpty() ? QStringLiteral("Track %1").arg(tIdx) : track.name},
            {QStringLiteral("kind"), isAudio ? QStringLiteral("Audio") : QStringLiteral("Video")},
            {QStringLiteral("children"), children},
        };
        QJsonObject trackMeta;
        if (!qFuzzyCompare(track.volume, 1.0))
            trackMeta.insert(QStringLiteral("volume"), track.volume);
        if (!qFuzzyIsNull(track.pan))
            trackMeta.insert(QStringLiteral("pan"), track.pan);
        if (track.muted)
            trackMeta.insert(QStringLiteral("muted"), true);
        if (!trackMeta.isEmpty())
            trackObj.insert(QStringLiteral("metadata"), QJsonObject{{QStringLiteral("drift"), trackMeta}});
        trackArr.append(trackObj);
        ++tIdx;
    }

    const QJsonObject root{
        {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Timeline.1")},
        {QStringLiteral("name"), project.name().isEmpty() ? QStringLiteral("Drift Project") : project.name()},
        {QStringLiteral("global_start_time"), otioRationalTime(0, fps)},
        {QStringLiteral("metadata"),
         QJsonObject{{QStringLiteral("drift"),
                      QJsonObject{{QStringLiteral("width"), project.width()},
                                  {QStringLiteral("height"), project.height()},
                                  {QStringLiteral("rate"), fps}}}}},
        {QStringLiteral("markers"), markerArr},
        {QStringLiteral("tracks"),
         QJsonObject{
             {QStringLiteral("OTIO_SCHEMA"), QStringLiteral("Stack.1")},
             {QStringLiteral("name"), QStringLiteral("tracks")},
             {QStringLiteral("children"), trackArr},
         }},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

QByteArray exportToVegasMarkersTsv(const Project &project)
{
    QStringList lines;
    lines << QStringLiteral("ID\tPosition\tLength\tName\tType");

    int nextId = 1;
    for (const Bookmark &bm : project.bookmarks()) {
        QString label = bm.label;
        label.replace(QLatin1Char('\t'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
        lines << QStringLiteral("%1\t%2\t00:00:00.000\t%3\tMarker")
                     .arg(nextId++)
                     .arg(vegasTsvTimestamp(bm.timeUs), label);
    }
    for (const Region &reg : project.regions()) {
        QString label = reg.label;
        label.replace(QLatin1Char('\t'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
        const TimeUs lenUs = qMax<TimeUs>(0, reg.endUs - reg.startUs);
        lines << QStringLiteral("%1\t%2\t%3\t%4\tRegion")
                     .arg(nextId++)
                     .arg(vegasTsvTimestamp(reg.startUs), vegasTsvTimestamp(lenUs), label);
    }
    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

MetadataScope metadataScopeFromString(const QString &scope)
{
    const QString key = scope.trimmed().toLower();
    if (key == QLatin1String("bookmarks") || key == QLatin1String("chapters"))
        return MetadataScope::Bookmarks;
    if (key == QLatin1String("regions"))
        return MetadataScope::Regions;
    if (key == QLatin1String("clips") || key == QLatin1String("segments"))
        return MetadataScope::Clips;
    if (key == QLatin1String("all"))
        return MetadataScope::All;
    return MetadataScope::Auto;
}

QString metadataScopeToString(MetadataScope scope)
{
    switch (scope) {
    case MetadataScope::Bookmarks:
        return QStringLiteral("bookmarks");
    case MetadataScope::Regions:
        return QStringLiteral("regions");
    case MetadataScope::Clips:
        return QStringLiteral("clips");
    case MetadataScope::All:
        return QStringLiteral("all");
    case MetadataScope::Auto:
        break;
    }
    return QStringLiteral("auto");
}

QList<MetadataEntry> collectMetadataEntries(const Project &project, MetadataScope scope, bool chapterPreferred)
{
    const TimeUs endUs = resolveTimelineEndUs(project);
    auto sortMerged = [](QList<MetadataEntry> &list) {
        std::stable_sort(list.begin(), list.end(), [](const MetadataEntry &a, const MetadataEntry &b) {
            if (a.startUs != b.startUs)
                return a.startUs < b.startUs;
            const int ra = typeSortRank(a.type);
            const int rb = typeSortRank(b.type);
            if (ra != rb)
                return ra < rb;
            return a.endUs < b.endUs;
        });
    };

    switch (scope) {
    case MetadataScope::Bookmarks:
        return collectBookmarksAsEntries(project, endUs);
    case MetadataScope::Regions:
        return collectRegionsAsEntries(project);
    case MetadataScope::Clips:
        return collectClipsAsEntries(project);
    case MetadataScope::All: {
        QList<MetadataEntry> all = collectBookmarksAsEntries(project, endUs);
        all.append(collectRegionsAsEntries(project));
        all.append(collectClipsAsEntries(project));
        sortMerged(all);
        return all;
    }
    case MetadataScope::Auto:
        break;
    }

    const QList<MetadataEntry> bookmarks = collectBookmarksAsEntries(project, endUs);
    const QList<MetadataEntry> regions = collectRegionsAsEntries(project);
    if (chapterPreferred) {
        if (!bookmarks.isEmpty())
            return bookmarks;
        if (!regions.isEmpty())
            return regions;
        return collectClipsAsEntries(project);
    }

    if (!bookmarks.isEmpty() || !regions.isEmpty()) {
        QList<MetadataEntry> combined = bookmarks;
        combined.append(regions);
        sortMerged(combined);
        return combined;
    }
    return collectClipsAsEntries(project);
}

QByteArray exportToCsv(const Project &project, MetadataScope scope, QString *error)
{
    Q_UNUSED(error)
    const QList<MetadataEntry> entries = collectMetadataEntries(project, scope, false);
    QStringList lines;
    lines << QStringLiteral("Index,Type,Track,Title,StartTime,EndTime,Duration,StartSeconds,EndSeconds,DurationSeconds,Color,Source");
    for (int i = 0; i < entries.size(); ++i) {
        const MetadataEntry &e = entries.at(i);
        const TimeUs durUs = qMax<TimeUs>(0, e.endUs - e.startUs);
        const QStringList row = {
            QString::number(i + 1),
            csvEscape(e.type),
            csvEscape(e.trackName),
            csvEscape(e.title),
            csvEscape(vegasTsvTimestamp(e.startUs)),
            csvEscape(vegasTsvTimestamp(e.endUs)),
            csvEscape(vegasTsvTimestamp(durUs)),
            QString::number(double(e.startUs) / double(kUsPerSecond), 'f', 3),
            QString::number(double(e.endUs) / double(kUsPerSecond), 'f', 3),
            QString::number(double(durUs) / double(kUsPerSecond), 'f', 3),
            csvEscape(e.color),
            csvEscape(e.sourcePath),
        };
        lines << row.join(QLatin1Char(','));
    }
    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportToChaptersTxt(const Project &project)
{
    // Empty without bookmarks, so exportProjectInterchange reports "nothing to export".
    const QList<ChapterSpan> spans = chapterSpans(project);
    if (spans.isEmpty())
        return {};

    QStringList lines;
    lines.reserve(spans.size());
    for (const ChapterSpan &span : spans) {
        QString title = span.title;
        title.replace(QLatin1Char('\r'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
        lines << QStringLiteral("%1 %2").arg(formatYouTubeTimestamp(span.startUs), title);
    }
    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportToMetadataJson(const Project &project, MetadataScope scope, QString *error)
{
    Q_UNUSED(error)
    const QList<MetadataEntry> entries = collectMetadataEntries(project, scope, false);
    const TimeUs timelineEndUs = resolveTimelineEndUs(project);
    QJsonArray arr;
    for (int i = 0; i < entries.size(); ++i) {
        const MetadataEntry &e = entries.at(i);
        const TimeUs durUs = qMax<TimeUs>(0, e.endUs - e.startUs);
        QJsonObject item{
            {QStringLiteral("index"), i + 1},
            {QStringLiteral("type"), e.type},
            {QStringLiteral("title"), e.title},
            {QStringLiteral("startTime"), vegasTsvTimestamp(e.startUs)},
            {QStringLiteral("endTime"), vegasTsvTimestamp(e.endUs)},
            {QStringLiteral("duration"), vegasTsvTimestamp(durUs)},
            {QStringLiteral("startSeconds"), double(e.startUs) / double(kUsPerSecond)},
            {QStringLiteral("endSeconds"), double(e.endUs) / double(kUsPerSecond)},
            {QStringLiteral("durationSeconds"), double(durUs) / double(kUsPerSecond)},
            {QStringLiteral("startUs"), static_cast<qint64>(e.startUs)},
            {QStringLiteral("endUs"), static_cast<qint64>(e.endUs)},
        };
        if (!e.trackName.isEmpty())
            item.insert(QStringLiteral("track"), e.trackName);
        if (!e.color.isEmpty())
            item.insert(QStringLiteral("color"), e.color);
        if (!e.sourcePath.isEmpty())
            item.insert(QStringLiteral("sourcePath"), e.sourcePath);
        arr.append(item);
    }

    const QJsonObject root{
        {QStringLiteral("format"), QStringLiteral("drift-metadata-v1")},
        {QStringLiteral("scope"), metadataScopeToString(scope)},
        {QStringLiteral("project"),
         QJsonObject{
             {QStringLiteral("name"), project.name()},
             {QStringLiteral("fps"), projectFpsOrDefault(project)},
             {QStringLiteral("width"), project.width()},
             {QStringLiteral("height"), project.height()},
             {QStringLiteral("durationUs"), static_cast<qint64>(timelineEndUs)},
             {QStringLiteral("durationSeconds"), double(timelineEndUs) / double(kUsPerSecond)},
         }},
        {QStringLiteral("count"), entries.size()},
        {QStringLiteral("entries"), arr},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

QByteArray exportToChaptersCsv(const Project &project)
{
    const double fps = projectFpsOrDefault(project);
    const QList<ChapterSpan> spans = chapterSpans(project);

    QStringList lines;
    lines.reserve(spans.size() + 1);
    lines << QStringLiteral("index,start_seconds,end_seconds,duration_seconds,start_timecode,end_timecode,title");

    for (const ChapterSpan &span : spans) {
        const TimeUs durUs = span.endUs - span.startUs;
        lines << QStringLiteral("%1,%2,%3,%4,%5,%6,%7")
                     .arg(span.index)
                     .arg(QString::number(usToSeconds(span.startUs), 'f', 3),
                          QString::number(usToSeconds(span.endUs), 'f', 3),
                          QString::number(usToSeconds(durUs), 'f', 3),
                          edlTimecode(span.startUs, fps),
                          edlTimecode(span.endUs, fps),
                          csvEscape(span.title));
    }
    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportToChaptersJson(const Project &project)
{
    const QList<ChapterSpan> spans = chapterSpans(project);

    QJsonArray chaptersArr;
    for (const ChapterSpan &span : spans) {
        const TimeUs durUs = span.endUs - span.startUs;
        QJsonObject obj{
            {QStringLiteral("index"), span.index},
            {QStringLiteral("startSeconds"), usToSeconds(span.startUs)},
            {QStringLiteral("endSeconds"), usToSeconds(span.endUs)},
            {QStringLiteral("durationSeconds"), usToSeconds(durUs)},
            {QStringLiteral("title"), span.title},
        };
        if (span.color.isValid())
            obj.insert(QStringLiteral("color"), span.color.name(QColor::HexRgb));
        chaptersArr.append(obj);
    }

    const QJsonObject root{
        {QStringLiteral("project"), project.name().isEmpty() ? QStringLiteral("Drift Project") : project.name()},
        {QStringLiteral("durationSeconds"), usToSeconds(qMax<TimeUs>(0, project.durationUs()))},
        {QStringLiteral("chapters"), chaptersArr},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

QByteArray exportToFfmetadata(const Project &project, MetadataScope scope, QString *error)
{
    Q_UNUSED(error)
    const QList<MetadataEntry> entries = collectMetadataEntries(project, scope, true);
    QStringList lines;
    lines << QStringLiteral(";FFMETADATA1");
    if (!project.name().trimmed().isEmpty())
        lines << QStringLiteral("title=%1").arg(ffmetadataEscape(project.name()));
    for (const MetadataEntry &e : entries) {
        const qint64 startMs = qMax<qint64>(0, llround(double(e.startUs) / 1000.0));
        const qint64 endMs = qMax<qint64>(startMs, llround(double(e.endUs) / 1000.0));
        lines << QString();
        lines << QStringLiteral("[CHAPTER]");
        lines << QStringLiteral("TIMEBASE=1/1000");
        lines << QStringLiteral("START=%1").arg(startMs);
        lines << QStringLiteral("END=%1").arg(endMs);
        lines << QStringLiteral("title=%1").arg(ffmetadataEscape(e.title));
    }
    return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportToMatroskaXml(const Project &project, MetadataScope scope, QString *error)
{
    Q_UNUSED(error)
    const QList<MetadataEntry> entries = collectMetadataEntries(project, scope, true);
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(2);
    xml.writeStartDocument(QStringLiteral("1.0"));
    xml.writeDTD(QStringLiteral("<!DOCTYPE Chapters SYSTEM \"matroskachapters.dtd\">"));
    xml.writeStartElement(QStringLiteral("Chapters"));
    xml.writeStartElement(QStringLiteral("EditionEntry"));
    xml.writeTextElement(QStringLiteral("EditionUID"), QStringLiteral("1"));
    xml.writeTextElement(QStringLiteral("EditionFlagHidden"), QStringLiteral("0"));
    xml.writeTextElement(QStringLiteral("EditionFlagDefault"), QStringLiteral("1"));

    for (int i = 0; i < entries.size(); ++i) {
        const MetadataEntry &e = entries.at(i);
        xml.writeStartElement(QStringLiteral("ChapterAtom"));
        xml.writeTextElement(QStringLiteral("ChapterUID"), QString::number(i + 1));
        xml.writeTextElement(QStringLiteral("ChapterTimeStart"), matroskaTimestamp(e.startUs));
        xml.writeTextElement(QStringLiteral("ChapterTimeEnd"), matroskaTimestamp(qMax(e.startUs, e.endUs)));
        xml.writeTextElement(QStringLiteral("ChapterFlagHidden"), QStringLiteral("0"));
        xml.writeTextElement(QStringLiteral("ChapterFlagEnabled"), QStringLiteral("1"));
        xml.writeStartElement(QStringLiteral("ChapterDisplay"));
        xml.writeTextElement(QStringLiteral("ChapterString"), e.title);
        xml.writeTextElement(QStringLiteral("ChapterLanguage"), QStringLiteral("und"));
        xml.writeEndElement(); // ChapterDisplay
        xml.writeEndElement(); // ChapterAtom
    }

    xml.writeEndElement(); // EditionEntry
    xml.writeEndElement(); // Chapters
    xml.writeEndDocument();
    return out;
}

QByteArray exportToOgmChapters(const Project &project, MetadataScope scope, QString *error)
{
    Q_UNUSED(error)
    const QList<MetadataEntry> entries = collectMetadataEntries(project, scope, true);
    QStringList lines;
    const int pad = entries.size() >= 100 ? 3 : 2;
    for (int i = 0; i < entries.size(); ++i) {
        const MetadataEntry &e = entries.at(i);
        const QString num = QString::number(i + 1).rightJustified(pad, QLatin1Char('0'));
        lines << QStringLiteral("CHAPTER%1=%2").arg(num, vegasTsvTimestamp(e.startUs));
        lines << QStringLiteral("CHAPTER%1NAME=%2").arg(num, e.title);
    }
    return lines.isEmpty() ? QByteArray("\n") : lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportToYoutubeChaptersTxt(const Project &project, MetadataScope scope, QString *error)
{
    Q_UNUSED(error)
    const QList<MetadataEntry> entries = collectMetadataEntries(project, scope, true);
    bool forceHours = false;
    for (const MetadataEntry &e : entries) {
        if (e.startUs >= 3600LL * kUsPerSecond) {
            forceHours = true;
            break;
        }
    }
    QStringList lines;
    for (const MetadataEntry &e : entries)
        lines << QStringLiteral("%1 %2").arg(youtubeTimestamp(e.startUs, forceHours), e.title);
    return lines.isEmpty() ? QByteArray("\n") : lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

QByteArray exportMetadataPayload(const Project &project, const QString &format,
                                 MetadataScope scope, QString *error)
{
    const QString fmt = format.trimmed().toLower();
    if (fmt == QLatin1String("csv"))
        return exportToCsv(project, scope, error);
    if (fmt == QLatin1String("json"))
        return exportToMetadataJson(project, scope, error);
    if (fmt == QLatin1String("ffmetadata") || fmt == QLatin1String("ffmeta"))
        return exportToFfmetadata(project, scope, error);
    if (fmt == QLatin1String("matroska_xml") || fmt == QLatin1String("mkv_xml"))
        return exportToMatroskaXml(project, scope, error);
    if (fmt == QLatin1String("ogm"))
        return exportToOgmChapters(project, scope, error);
    if (fmt == QLatin1String("youtube_txt") || fmt == QLatin1String("chapters_txt"))
        return exportToYoutubeChaptersTxt(project, scope, error);
    if (fmt == QLatin1String("vegas_tsv") || fmt == QLatin1String("tsv"))
        return exportToVegasMarkersTsv(project);

    if (error)
        *error = QStringLiteral("Unsupported metadata export format: %1").arg(fmt);
    return {};
}

bool exportProjectMetadata(const Project &project, const QString &filePath,
                           const QString &format, MetadataScope scope, QString *error)
{
    QString fmt = format.trimmed().toLower();
    if (fmt.isEmpty()) {
        const QString ext = QFileInfo(filePath).suffix().toLower();
        if (ext == QLatin1String("csv"))
            fmt = QStringLiteral("csv");
        else if (ext == QLatin1String("json"))
            fmt = QStringLiteral("json");
        else if (ext == QLatin1String("ffmeta") || ext == QLatin1String("ffmetadata"))
            fmt = QStringLiteral("ffmetadata");
        else if (ext == QLatin1String("xml"))
            fmt = QStringLiteral("matroska_xml");
        else if (ext == QLatin1String("ogm"))
            fmt = QStringLiteral("ogm");
        else if (ext == QLatin1String("tsv"))
            fmt = QStringLiteral("vegas_tsv");
        else if (ext == QLatin1String("txt"))
            fmt = QStringLiteral("youtube_txt");
    }
    const QByteArray payload = exportMetadataPayload(project, fmt, scope, error);
    return writePayloadToFile(filePath, payload, error);
}
Expected<> exportProjectInterchange(const Project &project, const QString &filePath, const QString &format)
{
    if (filePath.trimmed().isEmpty()) {
        return std::unexpected(QStringLiteral("Output path is empty"));
    }

    QString fmt = format.trimmed().toLower();
    if (fmt.isEmpty()) {
        const QString ext = QFileInfo(filePath).suffix().toLower();
        if (ext == QLatin1String("fcpxml") || ext == QLatin1String("xml"))
            fmt = QStringLiteral("fcpxml");
        else if (ext == QLatin1String("edl"))
            fmt = QStringLiteral("edl");
        else if (ext == QLatin1String("otio"))
            fmt = QStringLiteral("otio");
        else if (ext == QLatin1String("txt") || ext == QLatin1String("tsv"))
            fmt = QStringLiteral("txt");
        else if (ext == QLatin1String("csv"))
            fmt = QStringLiteral("csv");
        else if (ext == QLatin1String("json"))
            fmt = QStringLiteral("json");
        else if (ext == QLatin1String("ffmeta") || ext == QLatin1String("ffmetadata"))
            fmt = QStringLiteral("ffmetadata");
        else if (ext == QLatin1String("ogm"))
            fmt = QStringLiteral("ogm");
    }

    QByteArray payload;
    QString metadataErr;
    if (fmt == QLatin1String("fcpxml")) {
        payload = exportToFcpxml(project);
    } else if (fmt == QLatin1String("edl")) {
        payload = exportToEdl(project);
    } else if (fmt == QLatin1String("otio")) {
        payload = exportToOtio(project);
    } else if (fmt == QLatin1String("txt") || fmt == QLatin1String("vegas_tsv") || fmt == QLatin1String("tsv")) {
        payload = exportToVegasMarkersTsv(project);
    } else if (fmt == QLatin1String("chapters_txt")) {
        payload = exportToChaptersTxt(project);
        if (payload.isEmpty())
            return std::unexpected(QStringLiteral("Project has no bookmarks to export as chapters"));
    } else if (fmt == QLatin1String("chapters_csv")) {
        payload = exportToChaptersCsv(project);
    } else if (fmt == QLatin1String("chapters_json")) {
        payload = exportToChaptersJson(project);
    } else if (fmt == QLatin1String("csv") || fmt == QLatin1String("json")
               || fmt == QLatin1String("ffmetadata") || fmt == QLatin1String("ffmeta")
               || fmt == QLatin1String("matroska_xml") || fmt == QLatin1String("mkv_xml")
               || fmt == QLatin1String("ogm")
               || fmt == QLatin1String("youtube_txt")) {
        payload = exportMetadataPayload(project, fmt, MetadataScope::Auto, &metadataErr);
    } else {
        return std::unexpected(QStringLiteral("Unsupported timeline interchange format: %1").arg(fmt));
    }

    if (payload.isEmpty()) {
        return std::unexpected(metadataErr.isEmpty()
                                   ? QStringLiteral("Failed to serialize timeline interchange data")
                                   : metadataErr);
    }

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return std::unexpected(QStringLiteral("Could not write file: %1").arg(file.errorString()));
    }
    if (file.write(payload) != payload.size()) {
        return std::unexpected(QStringLiteral("Incomplete write to %1").arg(filePath));
    }
    file.close();
    return {};
}

} // namespace drift::interchange
