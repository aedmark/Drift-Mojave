#pragma once

#include "core/base/Time.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>

struct ExportSettings;

namespace drift {

class Project;

enum class KeyframeCutMode : uint8_t {
    Previous = 0, // Widen In-point back to preceding keyframe (no requested frames lost)
    Next = 1,     // Trim In-point forward to next keyframe (no extra leading frames)
    Strict = 2,   // Require every cut boundary to already sit on a keyframe
};

KeyframeCutMode parseKeyframeCutMode(const QString &mode);
QString keyframeCutModeToString(KeyframeCutMode mode);

struct LosslessSegment {
    QString clipId;
    QString sourcePath;
    int videoStreamIndex = -1;
    int audioStreamIndex = -1;
    TimeUs timelineStartUs = 0;
    TimeUs timelineEndUs = 0;
    TimeUs requestedSrcInUs = 0;
    TimeUs requestedSrcOutUs = 0;
    TimeUs actualSrcInUs = 0;
    TimeUs actualSrcOutUs = 0;
    TimeUs inSnapDeltaUs = 0;
    TimeUs outSnapDeltaUs = 0;
    bool inWasSnapped = false;
    bool outWasSnapped = false;
};

struct LosslessCutPlan {
    bool eligible = false;
    bool streamCopyAudio = false;
    bool hasAudio = false;
    QString videoCodec;
    QString audioCodec;
    QString container;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    TimeUs totalDurationUs = 0;
    TimeUs maxSnapDeltaUs = 0;
    int snappedCutCount = 0;
    bool closesTimelineGaps = false;
    QList<LosslessSegment> segments;
    QStringList reasons;
    QStringList warnings;
};

class LosslessExporter {
public:
    using ProgressFn = std::function<bool(double)>;

    static LosslessCutPlan analyze(const Project &project, const ExportSettings &settings);
    static bool run(const Project &project, const ExportSettings &settings,
                    const QString &outputPath, QString *errorOut = nullptr,
                    const ProgressFn &onProgress = {});
};

} // namespace drift
