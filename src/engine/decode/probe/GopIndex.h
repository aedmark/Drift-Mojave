#pragma once

#include "core/base/Time.h"

#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <optional>

namespace drift {

enum class GopFrameType : uint8_t {
    Unknown = 0,
    I = 1,
    P = 2,
    B = 3,
};

enum class GopSearchDir : uint8_t {
    Previous = 0,
    Next = 1,
    Nearest = 2,
};

struct GopFrame {
    TimeUs ptsUs = 0;
    TimeUs dtsUs = 0;
    TimeUs durationUs = 0;
    int64_t filePos = -1;
    uint32_t sizeBytes = 0;
    GopFrameType type = GopFrameType::Unknown;
    bool isKey = false;
    bool isIdr = false;
    bool isDisposable = false;
};

struct GopSpan {
    int startFrameIndex = 0;
    int frameCount = 0;
    TimeUs startPtsUs = 0;
    TimeUs endPtsUs = 0;
    bool closedGop = false;
    bool hasBFrames = false;
};

struct GopIndex {
    bool ok = false;
    QString errorString;
    QString path;
    qint64 fileSize = 0;
    qint64 mtimeMs = 0;
    QString codecName;
    int videoStreamIndex = -1;
    double avgFps = 0.0;
    TimeUs durationUs = 0;
    bool isIntraOnly = false;
    bool isVfr = false;
    bool hasBFrames = false;
    int minGopFrames = 0;
    int maxGopFrames = 0;
    double avgGopSeconds = 0.0;

    // Sorted by ptsUs ascending (tie-broken by dtsUs).
    QVector<GopFrame> frames;
    // Sorted by startPtsUs ascending.
    QVector<GopSpan> gops;

    std::optional<TimeUs> nearestKeyframeUs(TimeUs sourceUs,
                                            GopSearchDir dir = GopSearchDir::Nearest,
                                            bool requireIdr = false) const;
    std::optional<int> gopIndexAtUs(TimeUs sourceUs) const;
    std::optional<int> frameIndexAtUs(TimeUs sourceUs) const;
    bool isKeyframeCutSafe(TimeUs sourceUs, TimeUs toleranceUs = 1000,
                           bool requireClosedGop = true) const;
    qint64 estimatedMemoryBytes() const;
};

// Demux-only packet indexer: walks video packets with av_read_frame without decoding pixels.
GopIndex buildGopIndex(const QString &path, const std::atomic<bool> *cancel = nullptr);

// Disk cache helpers under AppDataLocation/gop_cache/.
QString gopCachePath(const QString &path, qint64 fileSize, qint64 mtimeMs);
bool loadCachedGopIndex(const QString &path, GopIndex *out);
bool storeCachedGopIndex(const GopIndex &index);
GopIndex loadOrBuildGopIndex(const QString &path, const std::atomic<bool> *cancel = nullptr);

// Packet-level I/P/B and IDR classification without initializing a decoder.
void classifyVideoPacket(int codecId, const uint8_t *data, int size, int pktFlags,
                         int nalLengthSize, bool intraOnly, TimeUs ptsUs, TimeUs maxSeenPtsUs,
                         GopFrameType *typeOut, bool *isIdrOut, bool *isDisposableOut);

} // namespace drift
