#include "core/edit/CutOps.h"

#include "core/project/Project.h"
#include "core/project/Track.h"
#include "core/project/media/MediaAsset.h"
#include "core/edit/TimelineOps.h"

#include <QHash>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <limits>

namespace drift {

QList<TimeRangeUs> normalizedRanges(QList<TimeRangeUs> ranges)
{
    std::sort(ranges.begin(), ranges.end(),
              [](const TimeRangeUs &a, const TimeRangeUs &b) { return a.startUs < b.startUs; });
    QList<TimeRangeUs> out;
    for (const TimeRangeUs &r : std::as_const(ranges)) {
        if (r.endUs <= r.startUs)
            continue;
        if (!out.isEmpty() && r.startUs <= out.last().endUs)
            out.last().endUs = qMax(out.last().endUs, r.endUs);
        else
            out.append(r);
    }
    return out;
}

QList<TimeRangeUs> keptTimelineIntervals(const Clip &clip, const QList<TimeRangeUs> &removed,
                                         TimeUs minKeepUs)
{
    QList<TimeRangeUs> clipped;
    for (const TimeRangeUs &r : removed) {
        const TimeRangeUs c{qMax(r.startUs, clip.timelineStart), qMin(r.endUs, clip.timelineEnd())};
        if (c.endUs > c.startUs)
            clipped.append(c);
    }
    QList<TimeRangeUs> kept;
    TimeUs cursor = clip.timelineStart;
    for (const TimeRangeUs &r : normalizedRanges(clipped)) {
        if (r.startUs - cursor >= qMax<TimeUs>(1, minKeepUs))
            kept.append({cursor, r.startUs});
        cursor = qMax(cursor, r.endUs);
    }
    if (clip.timelineEnd() - cursor >= qMax<TimeUs>(1, minKeepUs))
        kept.append({cursor, clip.timelineEnd()});
    return kept;
}

bool sliceClipExact(const Clip &src, TimeUs from, TimeUs to, Clip &out)
{
    from = qMax(from, src.timelineStart);
    to = qMin(to, src.timelineEnd());
    if (to - from < kCutMinEdgeUs)
        return false;
    Clip work = src;
    if (from > work.timelineStart) {
        Clip tail;
        if (!splitClipAtOffsetMin(work, tail, from - work.timelineStart, kCutMinEdgeUs))
            return false;
        work = tail;
    }
    if (work.timelineEnd() > to) {
        Clip discarded;
        if (!splitClipAtOffsetMin(work, discarded, to - work.timelineStart, kCutMinEdgeUs))
            return false;
    }
    out = work;
    return true;
}

namespace {

// Outer edges of the whole group behave like a trim: they keep the clip's fades. An edge the cut
// made gets the de-click ramp instead of a visual fade.
void applyEdgeFades(QList<Clip> &segments, const Clip &src, TimeUs declickUs, bool startCut, bool endCut)
{
    for (int i = 0; i < segments.size(); ++i) {
        Clip &seg = segments[i];
        const bool first = i == 0;
        const bool last = i == segments.size() - 1;
        seg.fadeInUs = first ? qMin(src.fadeInUs, seg.timelineDuration) : 0;
        seg.animIn = first ? src.animIn : ClipAnimation{};
        seg.fadeOutUs = last ? qMin(src.fadeOutUs, seg.timelineDuration) : 0;
        seg.animOut = last ? src.animOut : ClipAnimation{};
        seg.audioFadeInUs = first && !startCut ? src.audioFadeInUs : qMax(declickUs, first ? src.audioFadeInUs : 0);
        seg.audioFadeOutUs = last && !endCut ? src.audioFadeOutUs : qMax(declickUs, last ? src.audioFadeOutUs : 0);
    }
}

} // namespace

QList<Clip> packedSegments(const Clip &src, const QList<TimeRangeUs> &kept, TimeUs declickUs)
{
    QList<Clip> out;
    TimeUs cursor = src.timelineStart;
    for (const TimeRangeUs &range : kept) {
        Clip seg;
        if (!sliceClipExact(src, range.startUs, range.endUs, seg))
            continue;
        seg.timelineStart = cursor;
        cursor += seg.timelineDuration;
        out.append(seg);
    }
    if (out.isEmpty())
        return out;
    const bool startCut = kept.first().startUs > src.timelineStart;
    const bool endCut = kept.last().endUs < src.timelineEnd();
    applyEdgeFades(out, src, declickUs, startCut, endCut);
    return out;
}

QList<Clip> segmentsFromSourceRanges(const Clip &src, QList<TimeRangeUs> sourceRanges,
                                     TimeUs mediaDurationUs, TimeUs padUs, TimeUs declickUs,
                                     QString *error)
{
    if (src.hasSpeedCurve()) {
        if (error)
            *error = QStringLiteral("clip has a speed ramp; flatten it first");
        return {};
    }
    const TimeUs maxUs = mediaDurationUs > 0 ? mediaDurationUs : std::numeric_limits<TimeUs>::max();
    QList<TimeRangeUs> ranges;
    for (TimeRangeUs r : std::as_const(sourceRanges)) {
        r.startUs = qBound<TimeUs>(0, r.startUs - padUs, maxUs);
        r.endUs = qBound<TimeUs>(0, r.endUs + padUs, maxUs);
        if (r.length() < kCutMinEdgeUs)
            continue;
        // Consecutive ranges that touch play as one: no cut, so no de-click either.
        if (!ranges.isEmpty() && r.startUs <= ranges.last().endUs && r.startUs >= ranges.last().startUs)
            ranges.last().endUs = qMax(ranges.last().endUs, r.endUs);
        else
            ranges.append(r);
    }
    if (ranges.isEmpty()) {
        if (error)
            *error = QStringLiteral("no usable ranges");
        return {};
    }

    const double speed = src.effectiveSpeed();
    QList<Clip> out;
    TimeUs cursor = src.timelineStart;
    for (const TimeRangeUs &r : std::as_const(ranges)) {
        Clip seg = src;
        seg.srcIn = r.startUs;
        seg.srcOut = r.endUs;
        seg.timelineStart = cursor;
        seg.timelineDuration = qMax<TimeUs>(1, static_cast<TimeUs>(llround(r.length() / speed)));
        // Where this range's first played frame sat on src's own clock, so its curves come along.
        const TimeUs playStartSource = src.reverse ? r.endUs : r.startUs;
        const TimeUs localOffset = static_cast<TimeUs>(llround(
            (src.reverse ? src.srcOut - playStartSource : playStartSource - src.srcIn) / speed));
        shiftClipKeyframes(seg, -localOffset);
        cursor += seg.timelineDuration;
        out.append(seg);
    }
    const bool startCut = src.reverse ? ranges.first().endUs != src.srcOut : ranges.first().startUs != src.srcIn;
    const bool endCut = src.reverse ? ranges.last().startUs != src.srcIn : ranges.last().endUs != src.srcOut;
    applyEdgeFades(out, src, declickUs, startCut, endCut);
    return out;
}

bool sourceRangeToTimeline(const Clip &clip, TimeRangeUs source, TimeRangeUs &timelineOut)
{
    const TimeUs from = qMax(source.startUs, clip.srcIn);
    const TimeUs to = qMin(source.endUs, clip.srcOut);
    if (to <= from)
        return false;
    const TimeUs a = clip.timelineStart + clip.sourceUsToClipLocalUs(from);
    const TimeUs b = clip.timelineStart + clip.sourceUsToClipLocalUs(to);
    timelineOut = {qMin(a, b), qMax(a, b)};
    return timelineOut.endUs > timelineOut.startUs;
}

QList<TimelineWord> transcriptWordsOnTimeline(const Project &project, TimeUs viewStart, TimeUs viewEnd,
                                              const QString &onlyClipId)
{
    QList<TimelineWord> out;
    QSet<QString> seen;
    // The timeline form reads the tracks the mixer plays (mute, hide and solo apply). A named clip
    // is read whatever its track's state, as per-clip analysis ignores other tracks' solo.
    const bool anySolo = anyTrackSoloed(project.tracks());
    for (const Track &track : project.tracks()) {
        if (onlyClipId.isEmpty() && !trackAudible(track, anySolo))
            continue;
        for (const Clip &clip : track.clips) {
            if (!onlyClipId.isEmpty() && clip.id != onlyClipId)
                continue;
            if (clip.assetId.isEmpty() || clip.timelineEnd() <= viewStart || clip.timelineStart >= viewEnd)
                continue;
            if (onlyClipId.isEmpty() && clip.suppressEmbeddedAudio && track.type != TrackType::Audio)
                continue;
            const TranscriptPtr t = project.transcript(clip.assetId);
            if (!t)
                continue;
            // A linked pair is one sound; read it once.
            const QString key = clip.assetId + QLatin1Char('@') + QString::number(clip.timelineStart)
                                + QLatin1Char(':') + QString::number(clip.srcIn);
            if (seen.contains(key))
                continue;
            seen.insert(key);
            for (const int i : t->wordsInRange(clip.srcIn, clip.srcOut)) {
                const TranscriptWord &w = t->words.at(i);
                TimeRangeUs tl;
                if (!sourceRangeToTimeline(clip, {w.startUs, qMax(w.endUs, w.startUs + 1)}, tl))
                    continue;
                if (tl.endUs <= viewStart || tl.startUs >= viewEnd)
                    continue;
                TimelineWord tw{w, i, clip.assetId, clip.id};
                tw.word.startUs = tl.startUs;
                tw.word.endUs = tl.endUs;
                out.append(tw);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const TimelineWord &a, const TimelineWord &b) { return a.word.startUs < b.word.startUs; });
    return out;
}

namespace {

QString freshUuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

void collectSliceBookmarksAndRegions(const Project &source, TimeUs originUs, TimeUs spanEndUs,
                                     QList<Bookmark> *outBookmarks, QList<Region> *outRegions)
{
    if (outBookmarks) {
        outBookmarks->clear();
        for (Bookmark bm : source.bookmarks()) {
            if (bm.timeUs < originUs || bm.timeUs >= spanEndUs)
                continue;
            bm.timeUs -= originUs;
            outBookmarks->append(bm);
        }
        std::stable_sort(outBookmarks->begin(), outBookmarks->end(),
                         [](const Bookmark &a, const Bookmark &b) { return a.timeUs < b.timeUs; });
    }
    if (outRegions) {
        outRegions->clear();
        for (Region reg : source.regions()) {
            const TimeUs s = qMax(reg.startUs, originUs);
            const TimeUs e = qMin(reg.endUs, spanEndUs);
            if (e <= s)
                continue;
            reg.id = freshUuid();
            reg.startUs = s - originUs;
            reg.endUs = e - originUs;
            outRegions->append(reg);
        }
        std::stable_sort(outRegions->begin(), outRegions->end(),
                         [](const Region &a, const Region &b) { return a.startUs < b.startUs; });
    }
}

void finalizeExtractedTracks(const QList<Track> &sourceTracks,
                             TrackList &outTracks,
                             const QHash<QString, QString> &clipIdMap,
                             const QHash<QString, int> &sourceTrackToOutIndex)
{
    QHash<QString, QString> trackIdMap;
    for (Track &tr : outTracks) {
        const QString oldId = tr.id;
        tr.id = freshUuid();
        if (!oldId.isEmpty())
            trackIdMap.insert(oldId, tr.id);
    }

    for (int i = outTracks.size() - 1; i >= 0; --i) {
        Track &tr = outTracks[i];
        if (!tr.parentTrackId.isEmpty()) {
            const QString mapped = trackIdMap.value(tr.parentTrackId);
            if (mapped.isEmpty()) {
                outTracks.removeAt(i);
                continue;
            }
            tr.parentTrackId = mapped;
        }
        if (!tr.spanEndTrackId.isEmpty())
            tr.spanEndTrackId = trackIdMap.value(tr.spanEndTrackId);
        if (!tr.compositeParentTrackId.isEmpty())
            tr.compositeParentTrackId = trackIdMap.value(tr.compositeParentTrackId);
    }

    for (Track &tr : outTracks) {
        for (Clip &c : tr.clips) {
            if (!c.linkedClipId.isEmpty())
                c.linkedClipId = clipIdMap.value(c.linkedClipId);
        }
    }

    for (const Track &srcTr : sourceTracks) {
        const int dstIdx = sourceTrackToOutIndex.value(srcTr.id, -1);
        if (dstIdx < 0 || dstIdx >= outTracks.size())
            continue;
        Track &dstTr = outTracks[dstIdx];
        for (Transition t : srcTr.transitions) {
            const QString newFrom = clipIdMap.value(t.fromClipId);
            const QString newTo = clipIdMap.value(t.toClipId);
            if (newFrom.isEmpty() || newTo.isEmpty())
                continue;
            t.id = freshUuid();
            t.fromClipId = newFrom;
            t.toClipId = newTo;
            dstTr.transitions.append(t);
        }
    }
}

void collectReferencedAssetsRecursive(const Project &source, const TrackList &tracks,
                                      QSet<QString> &visitedSeqs, QSet<QString> &assetIds,
                                      QList<QString> &sequenceOrder)
{
    for (const Track &tr : tracks) {
        for (const Clip &clip : tr.clips) {
            if (!clip.assetId.isEmpty())
                assetIds.insert(clip.assetId);
            if (!clip.sequenceId.isEmpty() && source.hasSequence(clip.sequenceId)
                && !visitedSeqs.contains(clip.sequenceId)) {
                visitedSeqs.insert(clip.sequenceId);
                sequenceOrder.append(clip.sequenceId);
                collectReferencedAssetsRecursive(source, source.sequenceTracks(clip.sequenceId),
                                                 visitedSeqs, assetIds, sequenceOrder);
            }
        }
    }
}

} // namespace

bool extractRangeToTracks(const Project &source, TimeUs rangeStartUs, TimeUs rangeEndUs,
                          TrackList &outTracks, QList<Bookmark> *outBookmarks,
                          QList<Region> *outRegions, QString *error)
{
    outTracks.clear();
    if (rangeEndUs <= rangeStartUs || rangeEndUs - rangeStartUs < kCutMinEdgeUs) {
        if (error)
            *error = QStringLiteral("Selected range is empty");
        return false;
    }

    QHash<QString, QString> clipIdMap;
    QHash<QString, int> srcTrackOutIdx;
    for (const Track &srcTrack : source.tracks()) {
        Track dstTrack = srcTrack;
        dstTrack.clips.clear();
        dstTrack.transitions.clear();

        for (const Clip &clip : srcTrack.clips) {
            if (clip.timelineEnd() <= rangeStartUs || clip.timelineStart >= rangeEndUs)
                continue;
            Clip sliced;
            if (!sliceClipExact(clip, rangeStartUs, rangeEndUs, sliced))
                continue;
            const QString oldId = clip.id;
            sliced.id = freshUuid();
            sliced.timelineStart -= rangeStartUs;
            if (!oldId.isEmpty())
                clipIdMap.insert(oldId, sliced.id);
            dstTrack.clips.append(sliced);
        }

        if (!dstTrack.clips.isEmpty()) {
            const int idx = outTracks.size();
            if (!srcTrack.id.isEmpty())
                srcTrackOutIdx.insert(srcTrack.id, idx);
            outTracks.append(dstTrack);
        }
    }

    if (outTracks.isEmpty()) {
        if (error)
            *error = QStringLiteral("No clips intersect the chosen range");
        return false;
    }

    finalizeExtractedTracks(source.tracks(), outTracks, clipIdMap, srcTrackOutIdx);
    collectSliceBookmarksAndRegions(source, rangeStartUs, rangeEndUs, outBookmarks, outRegions);
    return true;
}

bool extractSelectionToTracks(const Project &source, const QSet<QString> &selectedClipIds,
                              TrackList &outTracks, TimeUs *outOriginUs,
                              QList<Bookmark> *outBookmarks, QList<Region> *outRegions,
                              QString *error)
{
    outTracks.clear();
    if (selectedClipIds.isEmpty()) {
        if (error)
            *error = QStringLiteral("No clips selected");
        return false;
    }

    TimeUs minStart = std::numeric_limits<TimeUs>::max();
    TimeUs maxEnd = 0;
    int matchCount = 0;
    for (const Track &srcTrack : source.tracks()) {
        for (const Clip &clip : srcTrack.clips) {
            if (!selectedClipIds.contains(clip.id))
                continue;
            minStart = qMin(minStart, clip.timelineStart);
            maxEnd = qMax(maxEnd, clip.timelineEnd());
            ++matchCount;
        }
    }
    if (matchCount == 0 || minStart == std::numeric_limits<TimeUs>::max()) {
        if (error)
            *error = QStringLiteral("Selected clips were not found on the timeline");
        return false;
    }

    QHash<QString, QString> clipIdMap;
    QHash<QString, int> srcTrackOutIdx;
    for (const Track &srcTrack : source.tracks()) {
        Track dstTrack = srcTrack;
        dstTrack.clips.clear();
        dstTrack.transitions.clear();

        for (const Clip &clip : srcTrack.clips) {
            if (!selectedClipIds.contains(clip.id))
                continue;
            Clip copy = clip;
            const QString oldId = clip.id;
            copy.id = freshUuid();
            copy.timelineStart = qMax<TimeUs>(0, clip.timelineStart - minStart);
            if (!oldId.isEmpty())
                clipIdMap.insert(oldId, copy.id);
            dstTrack.clips.append(copy);
        }

        if (!dstTrack.clips.isEmpty()) {
            const int idx = outTracks.size();
            if (!srcTrack.id.isEmpty())
                srcTrackOutIdx.insert(srcTrack.id, idx);
            outTracks.append(dstTrack);
        }
    }

    finalizeExtractedTracks(source.tracks(), outTracks, clipIdMap, srcTrackOutIdx);
    collectSliceBookmarksAndRegions(source, minStart, qMax(minStart + 1, maxEnd), outBookmarks, outRegions);
    if (outOriginUs)
        *outOriginUs = minStart;
    return !outTracks.isEmpty();
}

Project buildExtractedProject(const Project &source, const TrackList &extractedTracks,
                              const QString &name, const QList<Bookmark> &bookmarks,
                              const QList<Region> &regions)
{
    Project out;
    out.setId(freshUuid());
    out.setName(name.trimmed().isEmpty() ? QStringLiteral("Extracted Segment") : name.trimmed());
    out.setAuthor(source.author());
    out.setDescription(source.description());
    out.setResolution(source.width(), source.height());
    out.setFpsRational(source.fpsNum(), source.fpsDen());
    out.setDropFrame(source.dropFrame());
    out.setSampleRate(source.sampleRate());
    out.setBackground(source.background());
    out.setAudioBuses(source.audioBuses());
    out.setMasterAudioEffects(source.masterAudioEffects());
    out.setMasterVideoEffects(source.masterVideoEffects());
    out.tracks() = extractedTracks;
    out.ensureTrackIds();
    out.bookmarks() = bookmarks;
    out.regions() = regions;
    out.clearWorkArea();

    QSet<QString> visitedSeqs;
    QSet<QString> assetIds;
    QList<QString> sequenceOrder;
    collectReferencedAssetsRecursive(source, out.tracks(), visitedSeqs, assetIds, sequenceOrder);

    for (const QString &seqId : std::as_const(sequenceOrder))
        out.addSequence(source.sequenceTracks(seqId), seqId);

    for (const QString &assetId : source.assetOrder()) {
        const MediaAsset *asset = source.asset(assetId);
        if (!asset)
            continue;
        if (!assetIds.contains(assetId) && !visitedSeqs.contains(asset->sequenceId))
            continue;
        MediaAsset copy = *asset;
        copy.folderId.clear();
        out.addAsset(copy);
        if (TranscriptPtr tr = source.transcript(assetId))
            out.setTranscript(assetId, tr);
    }

    return out;
}

} // namespace drift
