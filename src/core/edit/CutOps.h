#pragma once

#include "core/base/Expected.h"
#include "core/project/clip/Clip.h"
#include "core/base/Time.h"
#include "core/project/Transcript.h"

#include <QList>
#include <QString>

namespace drift {

// Pieces the cut engine makes can be far shorter than an interactive split allows: a kept word
// between two removed fillers is a few hundred ms.
constexpr TimeUs kCutMinEdgeUs = 10'000;

struct TimeRangeUs
{
    TimeUs startUs = 0;
    TimeUs endUs = 0;
    TimeUs length() const { return endUs - startUs; }
};

// Sorted, with overlapping or touching ranges merged and empty ones dropped.
QList<TimeRangeUs> normalizedRanges(QList<TimeRangeUs> ranges);

// The parts of `clip` (timeline µs) left after removing `removed`. A kept piece shorter than
// minKeepUs is removed too, so no sliver survives between two cuts or at an edge.
QList<TimeRangeUs> keptTimelineIntervals(const Clip &clip, const QList<TimeRangeUs> &removed,
                                         TimeUs minKeepUs);

// `src` cut to the timeline span [from, to), down to kCutMinEdgeUs pieces.
bool sliceClipExact(const Clip &src, TimeUs from, TimeUs to, Clip &out);

// `src` sliced to each kept timeline interval and packed end to end from src.timelineStart. The
// group's outer edges keep src's fades; every edge a cut made gets a declickUs audio ramp. Ids
// are left as src's; the caller assigns them.
QList<Clip> packedSegments(const Clip &src, const QList<TimeRangeUs> &kept, TimeUs declickUs);

// One segment per source range, in list order (reordering is allowed), packed end to end from
// src.timelineStart. Each range is padded by padUs, clamped to [0, mediaDurationUs], and merged
// with the previous range when they touch. A reversed clip plays each segment reversed. Clips
// with a speed ramp are refused: a ramp is shaped over the clip's own range.
[[nodiscard]] Expected<QList<Clip>> segmentsFromSourceRanges(const Clip &src, QList<TimeRangeUs> sourceRanges,
                                                             TimeUs mediaDurationUs, TimeUs padUs, TimeUs declickUs);

// Where source span `source` plays on the timeline in `clip` (speed, ramp and reverse aware).
// False when the span misses the clip's source window.
bool sourceRangeToTimeline(const Clip &clip, TimeRangeUs source, TimeRangeUs &timelineOut);

class Project;
struct Bookmark;
struct Region;
struct TrackList;

// Slices every track in `source` to the timeline span [rangeStartUs, rangeEndUs), shifts all
// resulting clips (and optionally bookmarks/regions) to start at 0, remaps linked pairs and
// intra-range transitions, and drops empty tracks.
bool extractRangeToTracks(const Project &source, TimeUs rangeStartUs, TimeUs rangeEndUs,
                          TrackList &outTracks,
                          QList<Bookmark> *outBookmarks = nullptr,
                          QList<Region> *outRegions = nullptr,
                          QString *error = nullptr);

// Extracts every clip whose id is in `selectedClipIds` while preserving multi-track sync and
// relative spacing, shifting the earliest extracted clip to 0, remapping linked pairs and
// intra-selection transitions, and optionally extracting overlapping bookmarks/regions.
bool extractSelectionToTracks(const Project &source, const QSet<QString> &selectedClipIds,
                              TrackList &outTracks,
                              TimeUs *outOriginUs = nullptr,
                              QList<Bookmark> *outBookmarks = nullptr,
                              QList<Region> *outRegions = nullptr,
                              QString *error = nullptr);

// Builds an independent standalone Project containing `extractedTracks`, `bookmarks`, and
// `regions`, carrying over settings (resolution, fps, sampleRate, background, buses, effects)
// and pruning assets/sequences/transcripts to only those transitively referenced.
Project buildExtractedProject(const Project &source, const TrackList &extractedTracks,
                              const QString &name,
                              const QList<Bookmark> &bookmarks = {},
                              const QList<Region> &regions = {});

struct TimelineWord
{
    TranscriptWord word; // times moved onto the timeline
    int index = -1;      // into the asset's transcript
    QString assetId;
    QString clipId;
};

// Transcript words the timeline plays inside [viewStart, viewEnd), in time order: every audible
// clip (on a track the mixer plays, see trackAudible; a video's own sound only when it isn't
// separated), each linked pair once.
// onlyClipId limits it to one clip, whatever track it is on.
QList<TimelineWord> transcriptWordsOnTimeline(const Project &project, TimeUs viewStart, TimeUs viewEnd,
                                              const QString &onlyClipId = {});

} // namespace drift
