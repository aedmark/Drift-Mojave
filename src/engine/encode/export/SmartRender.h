#pragma once

#include "core/base/Time.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>

struct AVCodecContext;
struct AVFormatContext;
struct AVPacket;
struct AVRational;
struct AVStream;
struct ExportSettings;

namespace drift {

class Project;

enum class SmartRenderSpanKind : uint8_t {
    StreamCopy = 0,
    ReencodeBoundary = 1,
    ReencodeModified = 2,
};

struct SmartRenderSpan {
    SmartRenderSpanKind kind = SmartRenderSpanKind::ReencodeModified;
    QString clipId;
    QString sourcePath;
    int videoStreamIndex = -1;
    TimeUs timelineStartUs = 0;
    TimeUs timelineEndUs = 0;
    TimeUs srcInUs = 0;
    TimeUs srcOutUs = 0;
    int gopCount = 0;
};

struct SmartRenderPlan {
    bool eligible = false;
    bool isLongGop = false;
    QString codecFamily;
    QString targetCodecId;
    bool usesSoftwareBoundaryEncoder = false;
    TimeUs totalDurationUs = 0;
    TimeUs copiedDurationUs = 0;
    TimeUs reencodedDurationUs = 0;
    int copiedGopCount = 0;
    int reencodedBoundaryGopCount = 0;
    int copiedSegmentCount = 0;
    double copiedPercent = 0.0;
    QList<SmartRenderSpan> spans;
    QStringList reasons;
    QStringList warnings;
};

struct SmartRenderSourceColor {
    bool valid = false;
    int colorPrimaries = 2; // AVCOL_PRI_UNSPECIFIED
    int colorTrc = 2;       // AVCOL_TRC_UNSPECIFIED
    int colorSpace = 2;     // AVCOL_SPC_UNSPECIFIED
    int colorRange = 0;     // AVCOL_RANGE_UNSPECIFIED
    int sarNum = 0;
    int sarDen = 1;
    int profile = -99;      // AV_PROFILE_UNKNOWN
    int videoDelay = 0;
};

// Maps Drift export video codec IDs (e.g. "h264", "h264_nvenc", "h265", "prores")
// to their smart-render family ("h264", "hevc", "prores"), or empty if unsupported.
QString smartRenderCodecFamily(const QString &videoCodecId);

// True if the Drift export video codec ID targets a hardware encoder backend.
bool isHardwareCodecId(const QString &videoCodecId);

// Analyzes the timeline and returns GOP-level stream-copy vs boundary re-encode spans
// for H.264, H.265/HEVC, and ProRes.
SmartRenderPlan analyzeSmartRender(const Project &project, const ExportSettings &settings);

// Probes color tags, SAR, and profile of the first video stream in a source file.
SmartRenderSourceColor probeSmartRenderSourceColor(const QString &sourcePath);

// Extracts SPS/PPS(/VPS) parameter sets from AVCC/HVCC/Annex-B extradata into
// 4-byte length-prefixed AVCC/HVCC NALUs (when annexB == false) or Annex-B
// start-code NALUs (when annexB == true).
QByteArray extractParamSetNalus(int codecId, const uint8_t *extradata, int extradataSize,
                                  bool annexB, int *nalLengthSizeOut = nullptr);

// Converts Annex-B or 1/2/3/4-byte length-prefixed H.264/HEVC packet payloads into
// 4-byte AVCC/HVCC NALUs (when toAnnexB == false) or Annex-B start-code NALUs (when toAnnexB == true).
QByteArray normalizePacketNalFormat(const uint8_t *data, int size, int srcNalLengthSize,
                                    bool toAnnexB);

// Prepends parameter set NALUs to a packet payload if not already present,
// formatted as 4-byte AVCC/HVCC (when toAnnexB == false) or Annex-B (when toAnnexB == true).
QByteArray prependParamSets(int codecId, const QByteArray &paramNalus, const uint8_t *pktData,
                            int pktSize, int srcNalLengthSize, bool toAnnexB);

// Stateful packet copier for Long-GOP H.264 / H.265 interior GOP spans.
class LongGopPacketCopier {
public:
    LongGopPacketCopier() = default;
    ~LongGopPacketCopier();

    LongGopPacketCopier(const LongGopPacketCopier &) = delete;
    LongGopPacketCopier &operator=(const LongGopPacketCopier &) = delete;

    void close();

    bool copySpan(const SmartRenderSpan &span, TimeUs rangeStartUs, AVRational frameRate,
                  AVFormatContext *outFmt, AVStream *vstream,
                  int64_t *maxWrittenDtsInOut, int64_t *copiedFramesOut,
                  QString *errorOut = nullptr,
                  const std::function<bool(int64_t)> &onCopied = {},
                  bool *cancelledOut = nullptr);

private:
    AVFormatContext *m_inFmt = nullptr;
    int m_videoIdx = -1;
    QString m_openPath;
    int m_nalLengthSize = 4;
    bool m_lastOutputAnnexB = false;
    QByteArray m_sourceParamNalus;
    AVPacket *m_inPkt = nullptr;
};

} // namespace drift
