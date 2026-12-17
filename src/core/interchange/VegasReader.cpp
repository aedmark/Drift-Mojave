#include "core/interchange/VegasReader.h"

#include "core/project/clip/Clip.h"
#include "core/project/media/MediaAsset.h"
#include "core/project/Project.h"
#include "core/project/sources/GeneratorKinds.h"
#include "core/project/Track.h"
#include "engine/decode/probe/MediaProbe.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <QtMath>
#include <QUuid>
#include <QXmlStreamReader>
#include <cstring>

namespace drift::vegas {

namespace {

// 16-byte Sony/MAGIX Wave64 RIFF chunk and type GUIDs (little-endian)
static const uint8_t kGuidW64Riff[16] = {
    0x72, 0x69, 0x66, 0x66, 0x2e, 0x91, 0xcf, 0x11, 0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00
};
static const uint8_t kGuidW64List[16] = {
    0x6c, 0x69, 0x73, 0x74, 0x2f, 0x91, 0xcf, 0x11, 0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00
};
static const uint8_t kTypeMediaPool[16] = {
    0x5b, 0x2d, 0x8f, 0xb2, 0x0f, 0x23, 0xd2, 0x11, 0x86, 0xaf, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeTimeline[16] = {
    0x47, 0x07, 0x6c, 0x4d, 0x16, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeTrack[16] = {
    0x48, 0x07, 0x6c, 0x4d, 0x16, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeEventContainer[16] = {
    0x49, 0x07, 0x6c, 0x4d, 0x16, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeEvent[16] = {
    0x4a, 0x07, 0x6c, 0x4d, 0x16, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkEventTime[16] = {
    0x6a, 0x20, 0x8d, 0x16, 0x21, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkEventTake[16] = {
    0x6d, 0x20, 0x8d, 0x16, 0x21, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeEventGroupList[16] = {
    0x18, 0x3e, 0xe7, 0xb8, 0x4c, 0x7f, 0x6b, 0x45, 0x93, 0xcd, 0x68, 0x66, 0xb9, 0x5e, 0x5f, 0x2b
};
static const uint8_t kChunkEventGroup[16] = {
    0x32, 0xe1, 0x01, 0xe9, 0x77, 0xc6, 0x04, 0x46, 0xac, 0x9d, 0xdb, 0x0b, 0x87, 0xb4, 0xee, 0xbd
};
static const uint8_t kListEventFx[16] = {
    0xe4, 0xe4, 0xf0, 0x1a, 0x7f, 0x6e, 0xd2, 0x11, 0x87, 0x05, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkEventEffect[16] = {
    0xe6, 0xe4, 0xf0, 0x1a, 0x7f, 0x6e, 0xd2, 0x11, 0x87, 0x05, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkEventPanCrop[16] = {
    0xff, 0xac, 0x4b, 0x88, 0xeb, 0x74, 0x6c, 0x45, 0x88, 0xf3, 0x73, 0x9e, 0x83, 0x90, 0xbd, 0x07
};
static const uint8_t kListAudioTrack[16] = {
    0x26, 0x6c, 0xd4, 0x69, 0x0b, 0x7f, 0xd2, 0x11, 0x87, 0x17, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkAudioTrackProps[16] = {
    0x27, 0x6c, 0xd4, 0x69, 0x0b, 0x7f, 0xd2, 0x11, 0x87, 0x17, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeMarkerList[16] = {
    0xb5, 0x00, 0x09, 0x1f, 0x84, 0xdc, 0x43, 0x47, 0x81, 0xcb, 0x08, 0x77, 0x44, 0x40, 0x45, 0x98
};
static const uint8_t kGuidMarker[16] = {
    0x56, 0x62, 0xf7, 0xab, 0x2d, 0x39, 0xd2, 0x11, 0x86, 0xc7, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kTypeSummaryList[16] = {
    0xbc, 0x94, 0x5f, 0x92, 0x5a, 0x52, 0xd2, 0x11, 0x86, 0xdc, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kGuidSummaryChunk[16] = {
    0x1d, 0x4f, 0x23, 0x71, 0x57, 0x52, 0xd2, 0x11, 0x86, 0xdc, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
// Track envelope list & chunk GUIDs (VEGAS Volume / Pan / Composite / Mute envelopes)
static const uint8_t kListTrackEnvelopes[16] = {
    0x4b, 0x07, 0x6c, 0x4d, 0x16, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkTrackEnvelope[16] = {
    0x4c, 0x07, 0x6c, 0x4d, 0x16, 0x23, 0xd2, 0x11, 0x86, 0xb0, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
// Real VEGAS Pro track/event envelope lists and 84701B5C keyframe payload chunk
static const uint8_t kListRealTrackEnvelope[16] = {
    0x5d, 0x1b, 0x70, 0x84, 0x63, 0x68, 0xd2, 0x11, 0x86, 0xfd, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kListRealEventEnvelope[16] = {
    0x5a, 0x1b, 0x70, 0x84, 0x63, 0x68, 0xd2, 0x11, 0x86, 0xfd, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkRealEnvelopeData[16] = {
    0x5c, 0x1b, 0x70, 0x84, 0x63, 0x68, 0xd2, 0x11, 0x86, 0xfd, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kListTrackAudioFx[16] = {
    0x28, 0x6c, 0xd4, 0x69, 0x0b, 0x7f, 0xd2, 0x11, 0x87, 0x17, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
// Video Track Properties chunk inside LIST 69d46c28-7f0b-11d2-8717-00c04f8edb8a on video tracks
static const uint8_t kChunkVideoTrackProps[16] = {
    0x29, 0x6c, 0xd4, 0x69, 0x0b, 0x7f, 0xd2, 0x11, 0x87, 0x17, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
// DirectShow Audio FX Graph list/chunk GUIDs on audio tracks and audio events
static const uint8_t kListTrackDirectShowAudioFx[16] = {
    0xf4, 0x98, 0x92, 0xf7, 0x95, 0x56, 0x17, 0x4b, 0x9d, 0xdb, 0x19, 0xa0, 0x91, 0x2d, 0x39, 0xf3
};
static const uint8_t kListEventDirectShowAudioFx[16] = {
    0xce, 0x95, 0x6a, 0xb6, 0x46, 0x59, 0xab, 0x48, 0xa4, 0xf4, 0xf8, 0x8c, 0x95, 0xac, 0xdc, 0x1d
};
// Video Track-Level FX list GUID (sibling of kListEventFx e4e4f01a...)
static const uint8_t kListTrackVideoFx[16] = {
    0xe5, 0xe4, 0xf0, 0x1a, 0x7f, 0x6e, 0xd2, 0x11, 0x87, 0x05, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
// Event Fade / Transition plugin list & chunk GUIDs
static const uint8_t kListEventFadeTransition[16] = {
    0xce, 0x3b, 0x2b, 0xfc, 0x85, 0x79, 0xd2, 0x11, 0x87, 0x11, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkEventFadeTransition[16] = {
    0xcf, 0x3b, 0x2b, 0xfc, 0x85, 0x79, 0xd2, 0x11, 0x87, 0x11, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
// Audio Master Bus & Sub-Bus list / bus entry chunk GUIDs
static const uint8_t kTypeAudioBusList[16] = {
    0xe4, 0x2b, 0x0d, 0x22, 0xd3, 0x7f, 0xd2, 0x11, 0x87, 0x18, 0x00, 0xc0, 0x4f, 0x8e, 0xdb, 0x8a
};
static const uint8_t kChunkAudioBus[16] = {
    0x9d, 0x74, 0xb8, 0x72, 0xab, 0x14, 0x88, 0x45, 0x94, 0xa9, 0x39, 0x34, 0x3a, 0xee, 0xf7, 0xcc
};
// Media Pool Bins / Folder tree list & node chunk GUIDs
static const uint8_t kTypeBinRoot[16] = {
    0x13, 0x5c, 0x58, 0xaa, 0x89, 0x5a, 0x7c, 0x4b, 0xa2, 0x88, 0xcd, 0xdd, 0x10, 0x66, 0xda, 0xcf
};
static const uint8_t kTypeBinNode[16] = {
    0x31, 0xaf, 0x8c, 0xca, 0x40, 0xcb, 0x9c, 0x4c, 0x99, 0x2c, 0x65, 0x9c, 0xb7, 0x66, 0x24, 0xba
};
static const uint8_t kChunkBinNodeData[16] = {
    0x32, 0xaf, 0x8c, 0xca, 0x40, 0xcb, 0x9c, 0x4c, 0x99, 0x2c, 0x65, 0x9c, 0xb7, 0x66, 0x24, 0xba
};

inline quint32 readU32LE(const uint8_t *p)
{
    return static_cast<quint32>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}

inline qint32 readI32LE(const uint8_t *p)
{
    return static_cast<qint32>(readU32LE(p));
}

inline quint64 readU64LE(const uint8_t *p)
{
    const quint64 lo = readU32LE(p);
    const quint64 hi = readU32LE(p + 4);
    return lo | (hi << 32);
}

inline double readDoubleLE(const uint8_t *p)
{
    const quint64 val = readU64LE(p);
    double d = 0.0;
    std::memcpy(&d, &val, sizeof(d));
    return d;
}

inline float readFloatLE(const uint8_t *p)
{
    const quint32 val = readU32LE(p);
    float f = 0.0f;
    std::memcpy(&f, &val, sizeof(f));
    return f;
}

QString readUtf16String(const uint8_t *data, qsizetype size, qsizetype offset)
{
    if (offset + 2 > size)
        return {};
    const auto *chars = reinterpret_cast<const char16_t *>(data + offset);
    const qsizetype maxChars = (size - offset) / 2;
    qsizetype len = 0;
    while (len < maxChars && chars[len] != 0) {
        ++len;
    }
    return QString::fromUtf16(chars, len);
}

inline TimeUs ticksToUs(quint64 ticks)
{
    return static_cast<TimeUs>((ticks + 5ULL) / 10ULL);
}

std::optional<FadeCurve> mapVegasFadeCurve(qint32 code, bool isFadeOut)
{
    // VEGAS fade curves: 1=Linear, 2=Fast(in)/FastDrop(out), -2=Slow(in)/SlowDrop(out),
    // 4=Smooth, -4=Sharp. Drift evaluates fade-out with t = fromEnd/fadeOutUs (1->0),
    // so VEGAS default audio fade-out (-2, convex-up / stays loud) maps to FadeCurve::Fast
    // and +2 (concave / drops quickly) maps to FadeCurve::Slow.
    switch (code) {
    case 1:  return FadeCurve::Linear;
    case 2:  return isFadeOut ? FadeCurve::Slow : FadeCurve::Fast;
    case -2: return isFadeOut ? FadeCurve::Fast : FadeCurve::Slow;
    case 4:  return FadeCurve::Smooth;
    case -4: return FadeCurve::Sharp;
    default: return std::nullopt;
    }
}

double readUnitDouble(const uint8_t *p)
{
    const double v = readDoubleLE(p);
    return std::isnan(v) ? 0.0 : qBound(0.0, v, 1.0);
}

QColor readRgbaColor(const uint8_t *p)
{
    return QColor::fromRgbF(static_cast<float>(readUnitDouble(p)), static_cast<float>(readUnitDouble(p + 8)), static_cast<float>(readUnitDouble(p + 16)), static_cast<float>(readUnitDouble(p + 24)));
}

struct ParsedMarker
{
    quint32 id = 0;
    TimeUs posUs = 0;
    TimeUs durUs = 0;
    bool isRegion = false;
    QString name;
};

std::optional<ParsedMarker> parseMarkerPayload(const uint8_t *p, qsizetype avail)
{
    if (avail < 28)
        return std::nullopt;

    quint32 ident = 0;
    qint64 posTicks = 0;
    qint64 lenTicks = -1;
    quint32 nameBytes = 0;
    const uint8_t *namePtr = nullptr;

    const quint32 val0 = readU32LE(p);
    const quint32 val4 = readU32LE(p + 4);
    const quint32 val8 = (avail >= 12) ? readU32LE(p + 8) : 0;

    if (val4 == 28 && avail >= 32) {
        // Format A (property format): uint32 dataSize, uint32 hdrSize (28), uint32 id, int64 pos, int64 len, uint32 cbName, wszName...
        ident = readU32LE(p + 8);
        posTicks = static_cast<qint64>(readU64LE(p + 12));
        lenTicks = static_cast<qint64>(readU64LE(p + 20));
        nameBytes = readU32LE(p + 28);
        namePtr = p + 32;
    } else if (val8 == 28 && avail >= 36) {
        // Format B (Wave64 64-bit chunk): uint64 chunkSize, uint32 hdrSize (28), uint32 id, int64 pos, int64 len, uint32 cbName, wszName...
        ident = readU32LE(p + 12);
        posTicks = static_cast<qint64>(readU64LE(p + 16));
        lenTicks = static_cast<qint64>(readU64LE(p + 24));
        nameBytes = readU32LE(p + 32);
        namePtr = p + 36;
    } else if (val0 == 28 && avail >= 28) {
        // Format C (direct payload): uint32 hdrSize (28), uint32 id, int64 pos, int64 len, uint32 cbName, wszName...
        ident = readU32LE(p + 4);
        posTicks = static_cast<qint64>(readU64LE(p + 8));
        lenTicks = static_cast<qint64>(readU64LE(p + 16));
        nameBytes = readU32LE(p + 24);
        namePtr = p + 28;
    } else {
        return std::nullopt;
    }

    if (posTicks < 0)
        posTicks = 0;

    ParsedMarker m;
    m.id = ident;
    m.posUs = static_cast<TimeUs>(posTicks / 10);
    if (lenTicks > 0) {
        m.isRegion = true;
        m.durUs = static_cast<TimeUs>(lenTicks / 10);
    } else {
        m.isRegion = false;
        m.durUs = 0;
    }

    if (nameBytes > 0 && namePtr && (namePtr - p) + static_cast<qsizetype>(nameBytes) <= avail) {
        m.name = readUtf16String(namePtr, nameBytes, 0).trimmed();
    }

    return m;
}

qsizetype findUtf16(const uint8_t *data, qsizetype size, const char *ascii, qsizetype startOffset = 0);

QString extractTransitionKindId(const uint8_t *payload, qsizetype payloadSize)
{
    if (!payload || payloadSize < 32)
        return {};
    if (findUtf16(payload, payloadSize, ":flash}") >= 0)
        return QStringLiteral("dip_white");
    if (findUtf16(payload, payloadSize, ":linearwipe}") >= 0) {
        if (findUtf16(payload, payloadSize, "Right-Left") >= 0)
            return QStringLiteral("wipe_left");
        if (findUtf16(payload, payloadSize, "Top-Bottom") >= 0)
            return QStringLiteral("wipe_down");
        if (findUtf16(payload, payloadSize, "Bottom-Top") >= 0)
            return QStringLiteral("wipe_up");
        return QStringLiteral("wipe_right");
    }
    if (findUtf16(payload, payloadSize, ":push}") >= 0
        || findUtf16(payload, payloadSize, ":slide}") >= 0)
        return QStringLiteral("push_left");
    if (findUtf16(payload, payloadSize, ":barndoor}") >= 0
        || findUtf16(payload, payloadSize, ":venetianblinds}") >= 0)
        return QStringLiteral("linear_blinds");
    if (findUtf16(payload, payloadSize, ":zoom}") >= 0)
        return QStringLiteral("zoom_in");
    if (findUtf16(payload, payloadSize, ":iris}") >= 0
        || findUtf16(payload, payloadSize, ":clockwipe}") >= 0
        || findUtf16(payload, payloadSize, ":gradientwipe}") >= 0)
        return QStringLiteral("luma_fade");
    if (findUtf16(payload, payloadSize, ":dip}") >= 0
        || findUtf16(payload, payloadSize, ":fadeToColor}") >= 0)
        return QStringLiteral("dip");
    if (findUtf16(payload, payloadSize, ":dissolve}") >= 0
        || findUtf16(payload, payloadSize, ":crossEffect}") >= 0)
        return QStringLiteral("crossfade");
    return {};
}

void detectTransitionsForTrack(Track &track, const QHash<QString, QString> &clipTransitionKinds = {})
{
    if (track.clips.size() < 2)
        return;

    QList<int> sortedIndices;
    sortedIndices.reserve(track.clips.size());
    for (int i = 0; i < track.clips.size(); ++i)
        sortedIndices.append(i);

    std::sort(sortedIndices.begin(), sortedIndices.end(), [&](int a, int b) {
        if (track.clips[a].timelineStart != track.clips[b].timelineStart)
            return track.clips[a].timelineStart < track.clips[b].timelineStart;
        return track.clips[a].timelineDuration > track.clips[b].timelineDuration;
    });

    for (int idx = 0; idx < sortedIndices.size() - 1; ++idx) {
        const Clip &fromClip = track.clips[sortedIndices[idx]];
        const Clip &toClip = track.clips[sortedIndices[idx + 1]];

        const TimeUs fromEnd = fromClip.timelineEnd();
        const TimeUs toStart = toClip.timelineStart;

        TimeUs durationUs = 0;
        bool isTransition = false;

        // Case 1: Physical overlap on the timeline
        if (toStart > fromClip.timelineStart && toStart < fromEnd) {
            const TimeUs overlap = fromEnd - toStart;
            if (overlap >= 1000) {
                durationUs = overlap;
                isTransition = true;
            }
        }
        // Case 2: Abutting clips with fade-out on outgoing and fade-in on incoming
        else if (qAbs(toStart - fromEnd) <= 1000 && fromClip.fadeOutUs > 0 && toClip.fadeInUs > 0) {
            const TimeUs span = fromClip.fadeOutUs + toClip.fadeInUs;
            if (span >= 1000) {
                durationUs = span;
                isTransition = true;
            }
        }

        if (isTransition && durationUs > 0) {
            bool exists = false;
            for (const Transition &existing : track.transitions) {
                if (existing.fromClipId == fromClip.id && existing.toClipId == toClip.id) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                Transition tr;
                tr.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                tr.fromClipId = fromClip.id;
                tr.toClipId = toClip.id;
                QString kindId = clipTransitionKinds.value(toClip.id);
                if (kindId.isEmpty())
                    kindId = clipTransitionKinds.value(fromClip.id);
                tr.kindId = kindId.isEmpty() ? QStringLiteral("crossfade") : kindId;
                tr.durationUs = durationUs;
                tr.easingCurve = FadeCurve::Linear;
                track.transitions.append(tr);
            }
        }
    }
}

qsizetype findUtf16(const uint8_t *data, qsizetype size, const char *ascii, qsizetype startOffset)
{
    const qsizetype asciiLen = static_cast<qsizetype>(std::strlen(ascii));
    if (asciiLen <= 0 || size < asciiLen * 2 || startOffset < 0)
        return -1;
    for (qsizetype i = startOffset; i + asciiLen * 2 <= size; i += 2) {
        bool match = true;
        for (qsizetype j = 0; j < asciiLen; ++j) {
            if (data[i + j * 2] != static_cast<uint8_t>(ascii[j]) || data[i + j * 2 + 1] != 0) {
                match = false;
                break;
            }
        }
        if (match)
            return i;
    }
    return -1;
}

double parseDoubleParam(const uint8_t *data, qsizetype size, const char *paramName, double defaultVal)
{
    const qsizetype pos = findUtf16(data, size, paramName);
    if (pos < 0)
        return defaultVal;
    const qsizetype valPos = pos + static_cast<qsizetype>(std::strlen(paramName) * 2) + 2;
    if (valPos + 8 <= size) {
        const double v = readDoubleLE(data + valPos);
        if (!std::isnan(v) && !std::isinf(v))
            return v;
    }
    return defaultVal;
}

struct VegasParsedRtf
{
    QString text;
    QString fontFamily = QStringLiteral("Inter");
    int pixelSize = 64;
    int fontWeight = 400;
    bool italic = false;
    TextAlign align = TextAlign::Center;
};

VegasParsedRtf parseVegasRtf(const QString &rtf)
{
    VegasParsedRtf res;
    if (rtf.isEmpty())
        return res;

    const qsizetype fontTblIdx = rtf.indexOf(QLatin1String("\\fonttbl"));
    if (fontTblIdx >= 0) {
        const qsizetype endTbl = rtf.indexOf(QLatin1String("}}"), fontTblIdx);
        if (endTbl > fontTblIdx) {
            const QString tblStr = rtf.mid(fontTblIdx, endTbl - fontTblIdx);
            const qsizetype fcIdx = tblStr.indexOf(QLatin1String("fcharset0"));
            if (fcIdx >= 0) {
                const qsizetype semi = tblStr.indexOf(QLatin1Char(';'), fcIdx);
                if (semi > fcIdx + 9) {
                    const QString font = tblStr.mid(fcIdx + 9, semi - (fcIdx + 9)).trimmed();
                    if (!font.isEmpty())
                        res.fontFamily = font;
                }
            } else {
                const qsizetype f0Idx = tblStr.indexOf(QLatin1String("\\f0"));
                if (f0Idx >= 0) {
                    const qsizetype semi = tblStr.indexOf(QLatin1Char(';'), f0Idx);
                    if (semi > f0Idx) {
                        const QString segment = tblStr.mid(f0Idx, semi - f0Idx);
                        const qsizetype space = segment.lastIndexOf(QLatin1Char(' '));
                        if (space >= 0) {
                            const QString font = segment.mid(space + 1).trimmed();
                            if (!font.isEmpty())
                                res.fontFamily = font;
                        }
                    }
                }
            }
        }
    }

    if (rtf.contains(QLatin1String("\\ql")))
        res.align = TextAlign::Left;
    else if (rtf.contains(QLatin1String("\\qr")))
        res.align = TextAlign::Right;
    else if (rtf.contains(QLatin1String("\\qc")))
        res.align = TextAlign::Center;

    static const QRegularExpression fsRegex(QStringLiteral(R"(\\fs(\d+))"));
    const auto fsMatch = fsRegex.match(rtf);
    if (fsMatch.hasMatch()) {
        const int halfPoints = fsMatch.captured(1).toInt();
        res.pixelSize = qBound(12, static_cast<int>(halfPoints * 0.8), 256);
    }

    if (rtf.contains(QLatin1String("\\b ")) || rtf.contains(QLatin1String("\\b\\")) || rtf.contains(QLatin1String("\\b1")))
        res.fontWeight = 700;
    if (rtf.contains(QLatin1String("\\i ")) || rtf.contains(QLatin1String("\\i\\")) || rtf.contains(QLatin1String("\\i1")))
        res.italic = true;

    QString text;
    int groupDepth = 0;
    bool skipGroup = false;
    int skipDepth = 0;
    qsizetype i = 0;
    const qsizetype len = rtf.size();

    while (i < len) {
        const QChar ch = rtf.at(i);
        if (ch == QLatin1Char('{')) {
            ++groupDepth;
            if (rtf.mid(i, 9) == QLatin1String("{\\fonttbl")
                || rtf.mid(i, 9) == QLatin1String("{\\colortb")
                || rtf.mid(i, 9) == QLatin1String("{\\stylesh")
                || rtf.mid(i, 3) == QLatin1String("{\\*")) {
                skipGroup = true;
                skipDepth = groupDepth;
            }
            ++i;
            continue;
        }
        if (ch == QLatin1Char('}')) {
            if (skipGroup && groupDepth == skipDepth)
                skipGroup = false;
            --groupDepth;
            ++i;
            continue;
        }

        if (skipGroup) {
            ++i;
            continue;
        }

        if (ch == QLatin1Char('\\')) {
            const bool isPar = (rtf.mid(i, 4) == QLatin1String("\\par")
                                && (i + 4 >= len || !rtf.at(i + 4).isLetter()));
            const bool isLine = (rtf.mid(i, 5) == QLatin1String("\\line")
                                 && (i + 5 >= len || !rtf.at(i + 5).isLetter()));
            if (isPar || isLine) {
                text.append(QLatin1Char('\n'));
                i += isPar ? 4 : 5;
                while (i < len && (rtf.at(i) == QLatin1Char(' ') || rtf.at(i) == QLatin1Char('\r') || rtf.at(i) == QLatin1Char('\n')))
                    ++i;
                continue;
            }
            if (rtf.mid(i, 2) == QLatin1String("\\'") && i + 4 <= len) {
                bool ok = false;
                const int code = rtf.mid(i + 2, 2).toInt(&ok, 16);
                if (ok) {
                    char c = static_cast<char>(code);
                    text.append(QString::fromLatin1(&c, 1));
                }
                i += 4;
                continue;
            }
            if (rtf.mid(i, 2) == QLatin1String("\\\\")) {
                text.append(QLatin1Char('\\'));
                i += 2;
                continue;
            }
            if (rtf.mid(i, 2) == QLatin1String("\\{")) {
                text.append(QLatin1Char('{'));
                i += 2;
                continue;
            }
            if (rtf.mid(i, 2) == QLatin1String("\\}")) {
                text.append(QLatin1Char('}'));
                i += 2;
                continue;
            }
            ++i;
            while (i < len && (rtf.at(i).isLetterOrNumber() || rtf.at(i) == QLatin1Char('-')))
                ++i;
            if (i < len && rtf.at(i) == QLatin1Char(' '))
                ++i;
            continue;
        }

        if (ch == QLatin1Char('\r') || ch == QLatin1Char('\n')) {
            ++i;
            continue;
        }

        text.append(ch);
        ++i;
    }

    res.text = text.trimmed();
    return res;
}

bool extractTitlesAndText(const uint8_t *payload, qsizetype payloadSize,
                         QString *outText, TextStyle *outStyle,
                         double *outScale, QPointF *outLocation)
{
    const qsizetype rtfPos = findUtf16(payload, payloadSize, "rtf1");
    if (rtfPos < 0)
        return false;

    qsizetype ob = -1;
    for (qsizetype i = rtfPos - 2; i >= 0 && i >= rtfPos - 64; i -= 2) {
        if (payload[i] == '{' && payload[i + 1] == 0) {
            ob = i;
            break;
        }
    }
    if (ob < 0)
        ob = std::max<qsizetype>(0, rtfPos - 4);

    qsizetype cb = ob;
    int depth = 0;
    while (cb + 2 <= payloadSize) {
        if (payload[cb] == '{' && payload[cb + 1] == 0) {
            ++depth;
        } else if (payload[cb] == '}' && payload[cb + 1] == 0) {
            --depth;
            if (depth == 0) {
                cb += 2;
                break;
            }
        }
        cb += 2;
    }

    if (cb <= ob)
        return false;

    const QString rtfStr = QString::fromUtf16(
        reinterpret_cast<const char16_t *>(payload + ob),
        (cb - ob) / 2
    );

    const VegasParsedRtf parsed = parseVegasRtf(rtfStr);
    if (outText)
        *outText = parsed.text;

    if (outStyle) {
        outStyle->fontFamily = parsed.fontFamily;
        outStyle->pixelSize = parsed.pixelSize;
        outStyle->fontWeight = parsed.fontWeight;
        outStyle->italic = parsed.italic;
        outStyle->align = parsed.align;
    }

    QColor textColor = Qt::white;
    const qsizetype tcPos = findUtf16(payload, payloadSize, "TextColor");
    if (tcPos >= 0) {
        const qsizetype valPos = tcPos + static_cast<qsizetype>(std::strlen("TextColor") * 2) + 2;
        if (valPos + 32 <= payloadSize) {
            textColor = QColor::fromRgbF(
                qBound(0.0, readDoubleLE(payload + valPos), 1.0),
                qBound(0.0, readDoubleLE(payload + valPos + 8), 1.0),
                qBound(0.0, readDoubleLE(payload + valPos + 16), 1.0),
                qBound(0.0, readDoubleLE(payload + valPos + 24), 1.0)
            );
        }
    }
    if (outStyle)
        setSolidFill(*outStyle, textColor);

    if (outScale) {
        const double s = parseDoubleParam(payload, payloadSize, "Scale", 1.0);
        if (s > 0.01 && s < 20.0)
            *outScale = s;
    }

    if (outLocation) {
        const qsizetype locPos = findUtf16(payload, payloadSize, "Location");
        if (locPos >= 0) {
            const qsizetype valPos = locPos + static_cast<qsizetype>(std::strlen("Location") * 2) + 2;
            if (valPos + 16 <= payloadSize) {
                *outLocation = QPointF(readDoubleLE(payload + valPos), readDoubleLE(payload + valPos + 8));
            }
        }
    }

    const qsizetype trPos = findUtf16(payload, payloadSize, "Tracking");
    if (trPos >= 0 && outStyle) {
        const double tr = parseDoubleParam(payload, payloadSize, "Tracking", 0.0);
        outStyle->letterSpacing = tr * 20.0;
    }

    const qsizetype owPos = findUtf16(payload, payloadSize, "OutlineWidth");
    if (owPos >= 0 && outStyle) {
        const double ow = parseDoubleParam(payload, payloadSize, "OutlineWidth", 0.0);
        if (ow > 0.001) {
            QColor outlineColor = Qt::black;
            const qsizetype ocPos = findUtf16(payload, payloadSize, "OutlineColor");
            if (ocPos >= 0) {
                const qsizetype ocVal = ocPos + static_cast<qsizetype>(std::strlen("OutlineColor") * 2) + 2;
                if (ocVal + 32 <= payloadSize) {
                    outlineColor = QColor::fromRgbF(
                        qBound(0.0, readDoubleLE(payload + ocVal), 1.0),
                        qBound(0.0, readDoubleLE(payload + ocVal + 8), 1.0),
                        qBound(0.0, readDoubleLE(payload + ocVal + 16), 1.0),
                        qBound(0.0, readDoubleLE(payload + ocVal + 24), 1.0)
                    );
                }
            }
            outStyle->layers.prepend(strokeLayer(ow * 10.0, outlineColor));
        }
    }

    const qsizetype sePos = findUtf16(payload, payloadSize, "ShadowEnable");
    if (sePos >= 0 && outStyle) {
        const qsizetype valPos = sePos + static_cast<qsizetype>(std::strlen("ShadowEnable") * 2) + 2;
        if (valPos + 4 <= payloadSize) {
            const quint32 enable = readU32LE(payload + valPos);
            if (enable != 0) {
                QColor shadowColor = QColor(0, 0, 0, 180);
                const qsizetype scPos = findUtf16(payload, payloadSize, "ShadowColor");
                if (scPos >= 0) {
                    const qsizetype scVal = scPos + static_cast<qsizetype>(std::strlen("ShadowColor") * 2) + 2;
                    if (scVal + 32 <= payloadSize) {
                        shadowColor = QColor::fromRgbF(
                            qBound(0.0, readDoubleLE(payload + scVal), 1.0),
                            qBound(0.0, readDoubleLE(payload + scVal + 8), 1.0),
                            qBound(0.0, readDoubleLE(payload + scVal + 16), 1.0),
                            qBound(0.0, readDoubleLE(payload + scVal + 24), 1.0)
                        );
                    }
                }
                const double ox = parseDoubleParam(payload, payloadSize, "ShadowOffsetX", 0.05) * 50.0;
                const double oy = parseDoubleParam(payload, payloadSize, "ShadowOffsetY", 0.05) * 50.0;
                const double blur = parseDoubleParam(payload, payloadSize, "ShadowBlur", 0.1) * 50.0;
                outStyle->layers.prepend(shadowLayer(shadowColor, ox, oy, blur, shadowColor.alphaF()));
            }
        }
    }

    return true;
}

QString generatorColorHex(const QColor &c, bool includeAlpha = true)
{
    if (!c.isValid())
        return includeAlpha ? QStringLiteral("#000000ff") : QStringLiteral("#000000");
    if (includeAlpha) {
        return QStringLiteral("#%1%2%3%4")
            .arg(c.red(), 2, 16, QLatin1Char('0'))
            .arg(c.green(), 2, 16, QLatin1Char('0'))
            .arg(c.blue(), 2, 16, QLatin1Char('0'))
            .arg(c.alpha(), 2, 16, QLatin1Char('0'));
    }
    return QStringLiteral("#%1%2%3")
        .arg(c.red(), 2, 16, QLatin1Char('0'))
        .arg(c.green(), 2, 16, QLatin1Char('0'))
        .arg(c.blue(), 2, 16, QLatin1Char('0'));
}

bool containsUtf16Insensitive(const uint8_t *data, qsizetype size, const char *ascii)
{
    const qsizetype asciiLen = static_cast<qsizetype>(std::strlen(ascii));
    if (!data || asciiLen <= 0 || size < asciiLen * 2)
        return false;
    auto toLowerAscii = [](uint8_t ch) -> uint8_t {
        return (ch >= 'A' && ch <= 'Z') ? static_cast<uint8_t>(ch + ('a' - 'A')) : ch;
    };
    for (qsizetype i = 0; i + asciiLen * 2 <= size; i += 2) {
        bool match = true;
        for (qsizetype j = 0; j < asciiLen; ++j) {
            if (data[i + j * 2 + 1] != 0
                || toLowerAscii(data[i + j * 2]) != toLowerAscii(static_cast<uint8_t>(ascii[j]))) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

bool extractCreditRoll(const uint8_t *payload, qsizetype payloadSize, QString *outText,
                       TextStyle *outStyle)
{
    if (!payload || payloadSize < 16)
        return false;

    static const uint8_t kCrlf16[4] = { 0x0d, 0x00, 0x0a, 0x00 };
    QString extracted;
    for (qsizetype pos = 8; pos + 4 <= payloadSize; pos += 2) {
        if (std::memcmp(payload + pos, kCrlf16, 4) != 0)
            continue;
        const qsizetype minStart = std::max<qsizetype>(8, pos - 4096);
        for (qsizetype start = pos; start >= minStart; start -= 2) {
            const quint32 byteLen = readU32LE(payload + start - 8);
            const quint32 lineCount = readU32LE(payload + start - 4);
            if (byteLen < 4 || (byteLen % 2) != 0 || lineCount < 1 || lineCount > 500)
                continue;
            if (static_cast<qsizetype>(byteLen) > payloadSize - start
                || start + static_cast<qsizetype>(byteLen) <= pos) {
                continue;
            }
            QString raw = QString::fromUtf16(reinterpret_cast<const char16_t *>(payload + start),
                                             static_cast<qsizetype>(byteLen / 2));
            while (raw.endsWith(QChar(u'\0')))
                raw.chop(1);
            raw.replace(QLatin1String("\r\n"), QLatin1String("\n"));
            const QStringList rawLines = raw.split(QLatin1Char('\n'));
            if (std::abs(rawLines.size() - static_cast<int>(lineCount)) > 2)
                continue;

            QStringList cleaned;
            cleaned.reserve(rawLines.size());
            for (const QString &line : rawLines) {
                QString item = line;
                item.replace(QLatin1Char('\t'), QStringLiteral("  —  "));
                cleaned.append(item.trimmed());
            }
            extracted = cleaned.join(QLatin1Char('\n')).trimmed();
            if (!extracted.isEmpty())
                break;
        }
        if (!extracted.isEmpty())
            break;
    }

    if (extracted.isEmpty())
        return false;

    if (outText)
        *outText = extracted;
    if (outStyle) {
        outStyle->layers = {solidFillLayer(Qt::white)};
        outStyle->pixelSize = 48;
        outStyle->align = TextAlign::Center;
        if (containsUtf16Insensitive(payload, payloadSize, "Scrolling")
            || !containsUtf16Insensitive(payload, payloadSize, "Timed")) {
            outStyle->scroll = TextScroll::RollUp;
            outStyle->scrollEnterOffscreen = true;
            outStyle->scrollExitOffscreen = true;
        }
    }
    return true;
}

bool extractRgbaParam(const uint8_t *payload, qsizetype payloadSize, const char *paramName, QColor *outColor)
{
    const qsizetype cPos = findUtf16(payload, payloadSize, paramName);
    if (cPos < 0)
        return false;
    const qsizetype valPos = cPos + static_cast<qsizetype>(std::strlen(paramName) * 2) + 2;
    if (valPos + 32 > payloadSize)
        return false;
    if (outColor) {
        *outColor = QColor::fromRgbF(
            qBound(0.0, readDoubleLE(payload + valPos), 1.0),
            qBound(0.0, readDoubleLE(payload + valPos + 8), 1.0),
            qBound(0.0, readDoubleLE(payload + valPos + 16), 1.0),
            qBound(0.0, readDoubleLE(payload + valPos + 24), 1.0)
        );
    }
    return true;
}

bool extractSolidColor(const uint8_t *payload, qsizetype payloadSize, QColor *outColor)
{
    if (extractRgbaParam(payload, payloadSize, "Color", outColor))
        return true;
    if (outColor)
        *outColor = Qt::black;
    return true;
}

QList<Effect> extractVideoEffects(const uint8_t *payload, qsizetype payloadSize)
{
    QList<Effect> effects;
    if (payloadSize < 16)
        return effects;

    // 1. Levels (Sony / VEGAS levels) -> mapped to Drift's built-in color.grade master curve
    qsizetype lPos = 0;
    while ((lPos = findUtf16(payload, payloadSize, "levels}", lPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - lPos, 800);
        const uint8_t *sub = payload + lPos;

        const double inStart = qBound(0.0, parseDoubleParam(sub, subSize, "InputStart", 0.0), 1.0);
        const double inEnd = qBound(0.0, parseDoubleParam(sub, subSize, "InputEnd", 1.0), 1.0);
        const double gamma = qBound(0.1, parseDoubleParam(sub, subSize, "Gamma", 1.0), 10.0);
        const double outStart = qBound(0.0, parseDoubleParam(sub, subSize, "OutputStart", 0.0), 1.0);
        const double outEnd = qBound(0.0, parseDoubleParam(sub, subSize, "OutputEnd", 1.0), 1.0);

        if (inStart > 0.001 || inEnd < 0.999 || std::abs(gamma - 1.0) > 0.01 || outStart > 0.001 || outEnd < 0.999) {
            QJsonArray pts;
            auto appendPt = [&](double x, double y) {
                x = qBound(0.0, x, 1.0);
                y = qBound(0.0, y, 1.0);
                if (!pts.isEmpty()) {
                    const double prevX = pts.last().toObject().value(QStringLiteral("x")).toDouble();
                    if (x - prevX < 1e-4)
                        return;
                }
                QJsonObject obj;
                obj.insert(QStringLiteral("x"), x);
                obj.insert(QStringLiteral("y"), y);
                obj.insert(QStringLiteral("ease"), QStringLiteral("linear"));
                pts.append(obj);
            };

            const double span = std::max(inEnd - inStart, 1e-5);
            const double invGamma = 1.0 / gamma;
            if (inStart > 1e-4)
                appendPt(0.0, outStart);
            appendPt(inStart, outStart);
            if (std::abs(gamma - 1.0) > 0.01 && span > 0.01) {
                constexpr int kInteriorSamples = 7;
                for (int si = 1; si <= kInteriorSamples; ++si) {
                    const double t = double(si) / double(kInteriorSamples + 1);
                    const double x = inStart + t * span;
                    const double y = outStart + (outEnd - outStart) * std::pow(t, invGamma);
                    appendPt(x, y);
                }
            }
            appendPt(inEnd, outEnd);
            if (inEnd < 1.0 - 1e-4)
                appendPt(1.0, outEnd);

            Effect fx;
            fx.catalogId = QStringLiteral("color.grade");
            fx.name = QStringLiteral("Levels");
            fx.parameters[QStringLiteral("curveMaster")] =
                QString::fromUtf8(QJsonDocument(pts).toJson(QJsonDocument::Compact));
            effects.append(fx);
        }
        lPos += 14;
    }

    // 2. Color Corrector (Sony / VEGAS colorcorrector)
    qsizetype cPos = 0;
    while ((cPos = findUtf16(payload, payloadSize, "colorcorrector}", cPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - cPos, 1000);
        const uint8_t *sub = payload + cPos;

        const double sat = parseDoubleParam(sub, subSize, "Saturation", 1.0);
        const double gamma = parseDoubleParam(sub, subSize, "Gamma", 1.0);
        const double gain = parseDoubleParam(sub, subSize, "Gain", 1.0);
        const double offset = parseDoubleParam(sub, subSize, "Offset", 0.0);

        if (std::abs(sat - 1.0) > 0.01 || std::abs(gamma - 1.0) > 0.01 || std::abs(gain - 1.0) > 0.01 || std::abs(offset) > 0.01) {
            Effect fx;
            fx.catalogId = QStringLiteral("color.grade");
            fx.name = QStringLiteral("Color Corrector");
            fx.parameters[QStringLiteral("saturation")] = sat;
            fx.parameters[QStringLiteral("gammaLuma")] = gamma - 1.0;
            fx.parameters[QStringLiteral("gainLuma")] = gain - 1.0;
            fx.parameters[QStringLiteral("liftLuma")] = offset / 100.0;
            effects.append(fx);
        }
        cPos += 30;
    }

    // 2b. Secondary Color Corrector (Sony / VEGAS colorcorrectorsecondary)
    qsizetype c2Pos = 0;
    while ((c2Pos = findUtf16(payload, payloadSize, "colorcorrectorsecondary}", c2Pos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - c2Pos, 1200);
        const uint8_t *sub = payload + c2Pos;

        const double sat = parseDoubleParam(sub, subSize, "Saturation", 1.0);
        const double gamma = parseDoubleParam(sub, subSize, "Gamma", 1.0);
        const double gain = parseDoubleParam(sub, subSize, "Gain", 1.0);
        const double offset = parseDoubleParam(sub, subSize, "Offset", 0.0);
        const double rotateHue = parseDoubleParam(sub, subSize, "RotateHue", 0.0);

        if (std::abs(sat - 1.0) > 0.01 || std::abs(gamma - 1.0) > 0.01 || std::abs(gain - 1.0) > 0.01
            || std::abs(offset) > 0.01 || std::abs(rotateHue) > 0.01) {
            Effect fx;
            fx.catalogId = QStringLiteral("color.grade");
            fx.name = QStringLiteral("Color Corrector (Secondary)");
            fx.parameters[QStringLiteral("saturation")] = sat;
            fx.parameters[QStringLiteral("gammaLuma")] = gamma - 1.0;
            fx.parameters[QStringLiteral("gainLuma")] = gain - 1.0;
            fx.parameters[QStringLiteral("liftLuma")] = offset / 100.0;
            if (std::abs(rotateHue) > 0.01)
                fx.parameters[QStringLiteral("hue")] = qBound(-180.0, rotateHue, 180.0);
            effects.append(fx);
        }
        c2Pos += 48;
    }

    // 3. Sharpen (Sony / VEGAS sharpen)
    qsizetype sPos = 0;
    while ((sPos = findUtf16(payload, payloadSize, "sharpen}", sPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - sPos, 400);
        const uint8_t *sub = payload + sPos;

        const double amount = parseDoubleParam(sub, subSize, "Amount", 0.0);
        if (amount > 0.01) {
            Effect fx;
            fx.catalogId = QStringLiteral("stylize.sharpen");
            fx.name = QStringLiteral("Sharpen");
            fx.parameters[QStringLiteral("luma_amount")] = amount;
            effects.append(fx);
        }
        sPos += 16;
    }

    // 4. Unsharp Mask (Sony unsharpmask)
    qsizetype uPos = 0;
    while ((uPos = findUtf16(payload, payloadSize, "unsharpmask}", uPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - uPos, 400);
        const uint8_t *sub = payload + uPos;

        const double amount = parseDoubleParam(sub, subSize, "Amount", 0.0);
        if (amount > 0.01) {
            Effect fx;
            fx.catalogId = QStringLiteral("stylize.sharpen");
            fx.name = QStringLiteral("Unsharp Mask");
            fx.parameters[QStringLiteral("luma_amount")] = amount;
            effects.append(fx);
        }
        uPos += 24;
    }

    // 5. Vignette (Sony / VEGAS vignette)
    qsizetype vPos = 0;
    while ((vPos = findUtf16(payload, payloadSize, "vignette}", vPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - vPos, 1000);
        const uint8_t *sub = payload + vPos;

        const double outer = parseDoubleParam(sub, subSize, "Outer", 1.0);
        const double inner = parseDoubleParam(sub, subSize, "Inner", 0.0);
        const double feather = parseDoubleParam(sub, subSize, "Feather", 5.0);
        const double aspect = parseDoubleParam(sub, subSize, "Aspect", 1.0);

        double cx = 0.5;
        double cy = 0.5;
        const qsizetype cp = findUtf16(sub, subSize, "Center");
        if (cp >= 0) {
            const qsizetype cVal = cp + static_cast<qsizetype>(std::strlen("Center") * 2) + 2;
            if (cVal + 16 <= subSize) {
                const double x = readDoubleLE(sub + cVal);
                const double y = readDoubleLE(sub + cVal + 8);
                if (!std::isnan(x) && !std::isnan(y) && !std::isinf(x) && !std::isinf(y)) {
                    cx = x;
                    cy = y;
                }
            }
        }

        QColor color = Qt::black;
        const qsizetype colPos = findUtf16(sub, subSize, "Color");
        if (colPos >= 0) {
            const qsizetype colVal = colPos + static_cast<qsizetype>(std::strlen("Color") * 2) + 2;
            if (colVal + 32 <= subSize) {
                const double r = readDoubleLE(sub + colVal);
                const double g = readDoubleLE(sub + colVal + 8);
                const double b = readDoubleLE(sub + colVal + 16);
                const double a = readDoubleLE(sub + colVal + 24);
                if (!std::isnan(r) && !std::isnan(g) && !std::isnan(b) && !std::isnan(a)) {
                    color = QColor::fromRgbF(
                        qBound(0.0, r, 1.0),
                        qBound(0.0, g, 1.0),
                        qBound(0.0, b, 1.0),
                        qBound(0.0, a, 1.0)
                    );
                }
            }
        }

        Effect fx;
        fx.catalogId = QStringLiteral("stylize.vignette");
        fx.name = QStringLiteral("Vignette");
        const double amount = qBound(0.0, 1.0 - inner / std::max(outer, 0.01), 1.0);
        fx.parameters[QStringLiteral("amount")] = amount;
        fx.parameters[QStringLiteral("feather")] = qBound(0.0, feather / 10.0, 1.0);
        fx.parameters[QStringLiteral("roundness")] = qBound(0.0, (aspect - 0.5) / 1.0, 1.0);
        fx.parameters[QStringLiteral("center.x")] = qBound(0.0, cx, 1.0);
        fx.parameters[QStringLiteral("center.y")] = qBound(0.0, cy, 1.0);
        fx.parameters[QStringLiteral("color")] = color.name();
        effects.append(fx);

        vPos += 18;
    }

    // 6. Color Balance (Sony colorbalance)
    qsizetype cbPos = 0;
    while ((cbPos = findUtf16(payload, payloadSize, "colorbalance}", cbPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - cbPos, 600);
        const uint8_t *sub = payload + cbPos;

        const double red = parseDoubleParam(sub, subSize, "Red", 0.0);
        const double green = parseDoubleParam(sub, subSize, "Green", 0.0);
        const double blue = parseDoubleParam(sub, subSize, "Blue", 0.0);

        if (std::abs(red) > 0.001 || std::abs(green) > 0.001 || std::abs(blue) > 0.001) {
            Effect fx;
            fx.catalogId = QStringLiteral("color.grade");
            fx.name = QStringLiteral("Color Balance");
            fx.parameters[QStringLiteral("temperature")] = qBound(-1.0, red - blue, 1.0);
            fx.parameters[QStringLiteral("tint")] = qBound(-1.0, -green, 1.0);
            effects.append(fx);
        }
        cbPos += 26;
    }

    // 6b. Sony Starburst (starburstvelvetmatter -> bloom_glow)
    qsizetype sbPos = 0;
    while ((sbPos = findUtf16(payload, payloadSize, "starburstvelvetmatter}", sbPos)) >= 0) {
        const qsizetype subSize = std::min<qsizetype>(payloadSize - sbPos, 1024);
        const uint8_t *sub = payload + sbPos;

        const double threshold = parseDoubleParam(sub, subSize, "Threshold", 0.5);
        const double brilliance = parseDoubleParam(sub, subSize, "Brilliance", 0.5);
        const double strength = parseDoubleParam(sub, subSize, "Strength", 0.5);

        Effect fx;
        fx.catalogId = QStringLiteral("bloom_glow");
        fx.name = QStringLiteral("Starburst");
        fx.parameters[QStringLiteral("intensity")] = qBound(0.1, strength * 1.5, 2.0);
        fx.parameters[QStringLiteral("blurRadius")] = qBound(1.0, brilliance * 20.0 + 4.0, 30.0);
        fx.parameters[QStringLiteral("threshold")] = qBound(0.0, threshold, 1.0);
        effects.append(fx);

        sbPos += 44;
    }

    // 7. Softlight XML
    const QByteArray buf = QByteArray::fromRawData(reinterpret_cast<const char *>(payload), payloadSize);
    const QByteArray startTag("<Softlight");
    const QByteArray endTag("</Softlight>");
    qsizetype xmlSearchPos = 0;
    while (xmlSearchPos + startTag.size() <= payloadSize) {
        const qsizetype startOffset = buf.indexOf(startTag, xmlSearchPos);
        if (startOffset < 0)
            break;
        const qsizetype endOffset = buf.indexOf(endTag, startOffset);
        if (endOffset < 0)
            break;
        const qsizetype xmlEnd = endOffset + endTag.size();
        const QByteArray xmlBytes = buf.mid(startOffset, xmlEnd - startOffset);

        QXmlStreamReader xml(xmlBytes);
        bool enabled = true;
        double strength = 0.0;
        double diffusion = 0.0;
        double stretch = 0.44;

        bool inVignette = false;
        bool vigEnabled = false;
        double vigStrength = 1.0;
        double vigBlur = 0.2;
        double vigX = 0.5;
        double vigY = 0.5;

        while (!xml.atEnd() && !xml.hasError()) {
            xml.readNext();
            if (xml.isStartElement()) {
                const auto name = xml.name();
                if (name == QLatin1String("VignetteEffect")) {
                    inVignette = true;
                } else if (!inVignette) {
                    if (name == QLatin1String("Enabled")) {
                        enabled = (xml.readElementText().trimmed().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
                    } else if (name == QLatin1String("Strength")) {
                        strength = xml.readElementText().toDouble();
                    } else if (name == QLatin1String("Diffusion")) {
                        diffusion = xml.readElementText().toDouble();
                    } else if (name == QLatin1String("Stretch")) {
                        stretch = xml.readElementText().toDouble();
                    }
                } else {
                    if (name == QLatin1String("Enabled")) {
                        vigEnabled = (xml.readElementText().trimmed().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
                    } else if (name == QLatin1String("Strength")) {
                        vigStrength = xml.readElementText().toDouble();
                    } else if (name == QLatin1String("Blur")) {
                        vigBlur = xml.readElementText().toDouble();
                    } else if (name == QLatin1String("XPosition")) {
                        vigX = xml.readElementText().toDouble();
                    } else if (name == QLatin1String("YPos") || name == QLatin1String("YPosition")) {
                        vigY = xml.readElementText().toDouble();
                    }
                }
            } else if (xml.isEndElement()) {
                if (xml.name() == QLatin1String("VignetteEffect")) {
                    inVignette = false;
                }
            }
        }

        if (enabled) {
            if (diffusion > 0.01 || strength > 0.01) {
                Effect glow;
                glow.catalogId = QStringLiteral("bloom_glow");
                glow.name = QStringLiteral("Softlight Glow");
                glow.parameters[QStringLiteral("intensity")] = qBound(0.0, strength * 1.5, 2.0);
                glow.parameters[QStringLiteral("blurRadius")] = qBound(1.0, stretch * 25.0, 30.0);
                glow.parameters[QStringLiteral("threshold")] = 0.5;
                effects.append(glow);
            }
            if (vigEnabled) {
                Effect vig;
                vig.catalogId = QStringLiteral("stylize.vignette");
                vig.name = QStringLiteral("Vignette");
                vig.parameters[QStringLiteral("amount")] = qBound(0.0, vigStrength, 1.0);
                vig.parameters[QStringLiteral("feather")] = qBound(0.0, vigBlur, 1.0);
                vig.parameters[QStringLiteral("roundness")] = 0.5;
                vig.parameters[QStringLiteral("center.x")] = qBound(0.0, vigX, 1.0);
                vig.parameters[QStringLiteral("center.y")] = qBound(0.0, vigY, 1.0);
                vig.parameters[QStringLiteral("color")] = QStringLiteral("#000000");
                effects.append(vig);
            }
        }

        xmlSearchPos = xmlEnd;
    }

    // 8. Chroma Keyer (Sony / VEGAS chromakeyer) -> key.chroma
    if (findUtf16(payload, payloadSize, "chromakeyer}") >= 0) {
        Effect fx;
        fx.catalogId = QStringLiteral("key.chroma");
        fx.name = QStringLiteral("Chroma Key");
        fx.parameters[QStringLiteral("u_keyMode")] = 0;
        fx.parameters[QStringLiteral("u_keyHue")] = 120.0;
        fx.parameters[QStringLiteral("u_tolerance")] = 0.5;
        fx.parameters[QStringLiteral("u_softness")] = 0.35;
        fx.parameters[QStringLiteral("u_spill")] = 1.0;
        effects.append(fx);
    }

    // 9. Color Invert (Sony / VEGAS invert) -> color.grade inverted master curve
    if (findUtf16(payload, payloadSize, "invert}") >= 0) {
        Effect fx;
        fx.catalogId = QStringLiteral("color.grade");
        fx.name = QStringLiteral("Invert");
        QJsonArray pts;
        pts.append(QJsonObject{{QStringLiteral("x"), 0.0}, {QStringLiteral("y"), 1.0}, {QStringLiteral("ease"), QStringLiteral("linear")}});
        pts.append(QJsonObject{{QStringLiteral("x"), 1.0}, {QStringLiteral("y"), 0.0}, {QStringLiteral("ease"), QStringLiteral("linear")}});
        fx.parameters[QStringLiteral("curveMaster")] = QJsonDocument(pts).toJson(QJsonDocument::Compact);
        effects.append(fx);
    }

    return effects;
}

struct SmartZoomData
{
    bool active = false;
    double centerX = 0.5;
    double centerY = 0.5;
    double zoom = 1.0;
};

SmartZoomData extractSmartZoom(const uint8_t *payload, qsizetype payloadSize)
{
    SmartZoomData out;
    if (!payload || payloadSize < 64)
        return out;
    const qsizetype szPos = findUtf16(payload, payloadSize, "smart_zoom}");
    if (szPos < 0)
        return out;
    const qsizetype searchEnd = std::min(payloadSize, szPos + 512);
    const qsizetype locPos = findUtf16(payload, searchEnd, "LocationAndZoom", szPos);
    if (locPos < 0)
        return out;
    // "LocationAndZoom" is 15 UTF-16 chars (30 bytes) + 2-byte NUL = 32 bytes, followed by 3 LE doubles (cx, cy, zoom).
    const qsizetype valOff = locPos + 32;
    if (valOff + 24 > payloadSize)
        return out;
    const double cx = readDoubleLE(payload + valOff);
    const double cy = readDoubleLE(payload + valOff + 8);
    const double z = readDoubleLE(payload + valOff + 16);
    if (!std::isnan(cx) && !std::isnan(cy) && !std::isnan(z)
        && z > 1.001 && z <= 16.0
        && cx >= -1.0 && cx <= 2.0 && cy >= -1.0 && cy <= 2.0) {
        out.active = true;
        out.centerX = cx;
        out.centerY = cy;
        out.zoom = z;
    }
    return out;
}

QList<Effect> extractAudioEffects(const uint8_t *payload, qsizetype payloadSize)
{
    QList<Effect> effects;
    if (!payload || payloadSize < 16)
        return effects;

    // 1. Track EQ / Paragraphic EQ / Graphic EQ -> utility.eq
    qsizetype eqPos = findUtf16(payload, payloadSize, "Track EQ");
    if (eqPos < 0)
        eqPos = findUtf16(payload, payloadSize, "Paragraphic EQ");
    if (eqPos < 0)
        eqPos = findUtf16(payload, payloadSize, "Graphic EQ");
    if (eqPos >= 0) {
        const uint8_t *sub = payload + eqPos;
        const qsizetype subSize = std::min<qsizetype>(payloadSize - eqPos, 4096);
        Effect fx;
        fx.catalogId = QStringLiteral("utility.eq");
        fx.name = QStringLiteral("EQ");
        const double low = parseDoubleParam(sub, subSize, "LowGain",
                                            parseDoubleParam(sub, subSize, "Low", 0.0));
        const double mid = parseDoubleParam(sub, subSize, "MidGain",
                                            parseDoubleParam(sub, subSize, "Mid", 0.0));
        const double high = parseDoubleParam(sub, subSize, "HighGain",
                                             parseDoubleParam(sub, subSize, "High", 0.0));
        fx.parameters[QStringLiteral("low")] = qBound(-12.0, low, 12.0);
        fx.parameters[QStringLiteral("mid")] = qBound(-12.0, mid, 12.0);
        fx.parameters[QStringLiteral("high")] = qBound(-12.0, high, 12.0);
        effects.append(fx);
    }

    // 2. Track Compressor / ExpressFX Dynamics / Wave Hammer -> utility.compressor
    qsizetype compPos = findUtf16(payload, payloadSize, "Track Compressor");
    if (compPos < 0)
        compPos = findUtf16(payload, payloadSize, "ExpressFX Dynamics");
    if (compPos < 0)
        compPos = findUtf16(payload, payloadSize, "Wave Hammer");
    if (compPos >= 0) {
        const uint8_t *sub = payload + compPos;
        const qsizetype subSize = std::min<qsizetype>(payloadSize - compPos, 4096);
        Effect fx;
        fx.catalogId = QStringLiteral("utility.compressor");
        fx.name = QStringLiteral("Compressor");
        fx.parameters[QStringLiteral("threshold")] =
            qBound(-40.0, parseDoubleParam(sub, subSize, "Threshold", -18.0), -2.0);
        fx.parameters[QStringLiteral("ratio")] =
            qBound(1.5, parseDoubleParam(sub, subSize, "Ratio", 3.0), 12.0);
        fx.parameters[QStringLiteral("attack")] =
            qBound(1.0, parseDoubleParam(sub, subSize, "Attack", 20.0), 200.0);
        fx.parameters[QStringLiteral("release")] =
            qBound(20.0, parseDoubleParam(sub, subSize, "Release", 250.0), 1000.0);
        fx.parameters[QStringLiteral("makeup")] =
            qBound(1.0, parseDoubleParam(sub, subSize, "Makeup", 2.0), 4.0);
        effects.append(fx);
    }

    // 3. Track Noise Gate -> utility.gate
    qsizetype gatePos = findUtf16(payload, payloadSize, "Track Noise Gate");
    if (gatePos < 0)
        gatePos = findUtf16(payload, payloadSize, "Noise Gate");
    if (gatePos >= 0) {
        const uint8_t *sub = payload + gatePos;
        const qsizetype subSize = std::min<qsizetype>(payloadSize - gatePos, 4096);
        Effect fx;
        fx.catalogId = QStringLiteral("utility.gate");
        fx.name = QStringLiteral("Noise Gate");
        fx.parameters[QStringLiteral("threshold")] =
            qBound(0.001, parseDoubleParam(sub, subSize, "Threshold", 0.02), 0.2);
        fx.parameters[QStringLiteral("ratio")] =
            qBound(1.0, parseDoubleParam(sub, subSize, "Ratio", 3.0), 9.0);
        fx.parameters[QStringLiteral("attack")] =
            qBound(1.0, parseDoubleParam(sub, subSize, "Attack", 10.0), 100.0);
        fx.parameters[QStringLiteral("release")] =
            qBound(20.0, parseDoubleParam(sub, subSize, "Release", 250.0), 1000.0);
        effects.append(fx);
    }

    // 4. Reverb / Acoustic Mirror -> space.reverb
    qsizetype revPos = findUtf16(payload, payloadSize, "Reverb");
    if (revPos < 0)
        revPos = findUtf16(payload, payloadSize, "Acoustic Mirror");
    if (revPos >= 0) {
        const uint8_t *sub = payload + revPos;
        const qsizetype subSize = std::min<qsizetype>(payloadSize - revPos, 4096);
        Effect fx;
        fx.catalogId = QStringLiteral("space.reverb");
        fx.name = QStringLiteral("Reverb");
        fx.parameters[QStringLiteral("size")] =
            qBound(0.0, parseDoubleParam(sub, subSize, "RoomSize", 0.5), 1.0);
        fx.parameters[QStringLiteral("damping")] =
            qBound(0.0, parseDoubleParam(sub, subSize, "Damping", 0.5), 1.0);
        fx.parameters[QStringLiteral("width")] =
            qBound(0.0, parseDoubleParam(sub, subSize, "Width", 1.0), 1.0);
        fx.parameters[QStringLiteral("mix")] =
            qBound(0.0, parseDoubleParam(sub, subSize, "WetMix", 0.3), 1.0);
        effects.append(fx);
    }

    // 5. Simple Delay / Multi-Tap Delay -> space.echo
    qsizetype delPos = findUtf16(payload, payloadSize, "Simple Delay");
    if (delPos < 0)
        delPos = findUtf16(payload, payloadSize, "Multi-Tap Delay");
    if (delPos >= 0) {
        const uint8_t *sub = payload + delPos;
        const qsizetype subSize = std::min<qsizetype>(payloadSize - delPos, 4096);
        Effect fx;
        fx.catalogId = QStringLiteral("space.echo");
        fx.name = QStringLiteral("Echo");
        fx.parameters[QStringLiteral("delay")] =
            qBound(10.0, parseDoubleParam(sub, subSize, "DelayMs", 60.0), 900.0);
        fx.parameters[QStringLiteral("decay")] =
            qBound(0.1, parseDoubleParam(sub, subSize, "Decay", 0.4), 0.9);
        fx.parameters[QStringLiteral("in_gain")] = 0.8;
        fx.parameters[QStringLiteral("out_gain")] = 0.88;
        effects.append(fx);
    }

    return effects;
}

QList<Effect> extractDirectShowAudioGraph(const uint8_t *payload, qsizetype payloadSize,
                                          bool isTrackDefaultChain, double *outVolumeGain = nullptr,
                                          double *outPitchSemitones = nullptr)
{
    QList<Effect> effects;
    if (!payload || payloadSize < 64)
        return effects;

    const qsizetype egPos = findUtf16(payload, payloadSize, "Empty Graph");
    if (egPos < 0)
        return extractAudioEffects(payload, payloadSize);

    // "Empty Graph\0" (24 bytes) + 30 bytes WAVEFORMATEX / padding -> pluginCount (u32) + word (u32)
    qsizetype p = egPos + 24 + 30;
    if (p + 8 > payloadSize)
        return effects;

    const quint32 pluginCount = readU32LE(payload + p);
    p += 8;
    if (pluginCount == 0 || pluginCount > 32)
        return effects;

    for (quint32 i = 0; i < pluginCount; ++i) {
        if (p + 24 > payloadSize)
            break;
        const quint32 nameByteLen = readU32LE(payload + p + 20);
        p += 24;
        if (nameByteLen > 512 || p + static_cast<qsizetype>(nameByteLen) + 24 > payloadSize)
            break;

        QString name = QString::fromUtf16(reinterpret_cast<const char16_t *>(payload + p),
                                          static_cast<qsizetype>(nameByteLen / 2));
        while (name.endsWith(QChar(u'\0')))
            name.chop(1);
        p += static_cast<qsizetype>(nameByteLen);

        const quint32 stateSize1 = readU32LE(payload + p + 16);
        p += 24;
        if (p + static_cast<qsizetype>(stateSize1) > payloadSize)
            break;

        const uint8_t *params = (stateSize1 > 16) ? (payload + p + 16) : nullptr;
        const qsizetype paramsSize = (stateSize1 > 16) ? static_cast<qsizetype>(stateSize1 - 16) : 0;

        p += static_cast<qsizetype>(stateSize1);
        if (p + 4 <= payloadSize && readU32LE(payload + p) == 0xffffffffu)
            p += 4;

        if (name.contains(QLatin1String("Track EQ"), Qt::CaseInsensitive)) {
            if (params && paramsSize >= 16) {
                const qint32 b0 = readI32LE(params);
                const qint32 b1 = readI32LE(params + 4);
                const qint32 b2 = readI32LE(params + 8);
                const qint32 b3 = readI32LE(params + 12);
                if (isTrackDefaultChain && b0 == 0 && b1 == 0 && b2 == 0 && b3 == 0)
                    continue;
                Effect fx;
                fx.catalogId = QStringLiteral("utility.eq");
                fx.name = QStringLiteral("EQ");
                fx.parameters[QStringLiteral("low")] = qBound(-12.0, b0 / 10.0, 12.0);
                fx.parameters[QStringLiteral("mid")] = qBound(-12.0, (b1 + b2) * 0.05, 12.0);
                fx.parameters[QStringLiteral("high")] = qBound(-12.0, b3 / 10.0, 12.0);
                effects.append(fx);
            }
        } else if (name.contains(QLatin1String("Graphic EQ"), Qt::CaseInsensitive)
                   || name.contains(QLatin1String("Paragraphic EQ"), Qt::CaseInsensitive)
                   || name.contains(QLatin1String("Equalization"), Qt::CaseInsensitive)) {
            Effect fx;
            fx.catalogId = QStringLiteral("utility.eq");
            fx.name = QStringLiteral("EQ");
            double low = 0.0;
            double mid = 0.0;
            double high = 0.0;
            if (name.contains(QLatin1String("Graphic EQ"), Qt::CaseInsensitive) && params && paramsSize >= 44) {
                const double b1 = static_cast<double>(readI32LE(params + 4));
                const double b2 = static_cast<double>(readI32LE(params + 8));
                const double b3 = static_cast<double>(readI32LE(params + 12));
                const double b4 = static_cast<double>(readI32LE(params + 16));
                const double b5 = static_cast<double>(readI32LE(params + 20));
                const double b6 = static_cast<double>(readI32LE(params + 24));
                const double b7 = static_cast<double>(readI32LE(params + 28));
                const double b8 = static_cast<double>(readI32LE(params + 32));
                const double b9 = static_cast<double>(readI32LE(params + 36));
                const double b10 = static_cast<double>(readI32LE(params + 40));
                low = qBound(-12.0, (b1 + b2 + b3) / 30.0, 12.0);
                mid = qBound(-12.0, (b4 + b5 + b6 + b7) / 40.0, 12.0);
                high = qBound(-12.0, (b8 + b9 + b10) / 30.0, 12.0);
            } else if (name.contains(QLatin1String("Equalization"), Qt::CaseInsensitive) && params && paramsSize >= 24) {
                low = qBound(-12.0, readI32LE(params + 4) / 10.0, 12.0);
                mid = qBound(-12.0, readI32LE(params + 20) / 10.0, 12.0);
                high = qBound(-12.0, readI32LE(params + 16) / 10.0, 12.0);
            }
            fx.parameters[QStringLiteral("low")] = low;
            fx.parameters[QStringLiteral("mid")] = mid;
            fx.parameters[QStringLiteral("high")] = high;
            effects.append(fx);
        } else if (name.contains(QLatin1String("Track Compressor"), Qt::CaseInsensitive)) {
            if (params && paramsSize >= 24) {
                const float outGain = readFloatLE(params + 4);
                const float threshDb = readFloatLE(params + 8);
                const float ratio = readFloatLE(params + 12);
                const float attackMs = readFloatLE(params + 16);
                const float releaseMs = readFloatLE(params + 20);
                if (isTrackDefaultChain && ratio <= 1.01f && threshDb >= -0.1f && std::abs(outGain) < 0.05f)
                    continue;
                Effect fx;
                fx.catalogId = QStringLiteral("utility.compressor");
                fx.name = QStringLiteral("Compressor");
                fx.parameters[QStringLiteral("threshold")] = qBound(-40.0, static_cast<double>(threshDb), -2.0);
                fx.parameters[QStringLiteral("ratio")] = qBound(1.5, static_cast<double>(ratio), 12.0);
                fx.parameters[QStringLiteral("attack")] = qBound(1.0, static_cast<double>(attackMs), 200.0);
                fx.parameters[QStringLiteral("release")] = qBound(20.0, static_cast<double>(releaseMs), 1000.0);
                fx.parameters[QStringLiteral("makeup")] = qBound(1.0, std::pow(10.0, static_cast<double>(outGain) / 20.0), 4.0);
                effects.append(fx);
            }
        } else if (name.contains(QLatin1String("ExpressFX Dynamics"), Qt::CaseInsensitive)
                   || name.contains(QLatin1String("Wave Hammer"), Qt::CaseInsensitive)) {
            Effect fx;
            fx.catalogId = QStringLiteral("utility.compressor");
            fx.name = QStringLiteral("Compressor");
            double threshold = -18.0;
            double ratio = 3.0;
            double attack = 20.0;
            double release = 250.0;
            if (name.contains(QLatin1String("ExpressFX Dynamics"), Qt::CaseInsensitive) && params && paramsSize >= 24) {
                const qint32 threshTenths = readI32LE(params);
                const qint32 ratioHundredths = readI32LE(params + 4);
                const qint32 attackMs = readI32LE(params + 8);
                const qint32 releaseMs = readI32LE(params + 12);
                if (ratioHundredths > 0) {
                    threshold = qBound(-40.0, threshTenths / 10.0, -2.0);
                    ratio = qBound(1.5, ratioHundredths / 100.0, 12.0);
                    attack = qBound(1.0, static_cast<double>(attackMs), 200.0);
                    release = qBound(20.0, static_cast<double>(releaseMs), 1000.0);
                }
            }
            fx.parameters[QStringLiteral("threshold")] = threshold;
            fx.parameters[QStringLiteral("ratio")] = ratio;
            fx.parameters[QStringLiteral("attack")] = attack;
            fx.parameters[QStringLiteral("release")] = release;
            fx.parameters[QStringLiteral("makeup")] = 1.0;
            effects.append(fx);
        } else if (name.contains(QLatin1String("Noise Gate"), Qt::CaseInsensitive)) {
            if (params && paramsSize >= 12) {
                const qint32 attackMs = readI32LE(params);
                const qint32 releaseMs = readI32LE(params + 4);
                const qint32 threshTenthsDb = readI32LE(params + 8);
                if (isTrackDefaultChain && threshTenthsDb <= -790)
                    continue;
                Effect fx;
                fx.catalogId = QStringLiteral("utility.gate");
                fx.name = QStringLiteral("Noise Gate");
                fx.parameters[QStringLiteral("threshold")] =
                    qBound(0.001, std::pow(10.0, (threshTenthsDb / 10.0) / 20.0), 0.2);
                fx.parameters[QStringLiteral("ratio")] = 3.0;
                fx.parameters[QStringLiteral("attack")] = qBound(1.0, static_cast<double>(attackMs), 100.0);
                fx.parameters[QStringLiteral("release")] = qBound(20.0, static_cast<double>(releaseMs), 1000.0);
                effects.append(fx);
            }
        } else if ((name.contains(QLatin1String("Reverb"), Qt::CaseInsensitive)
                    && !name.contains(QLatin1String("De-reverb"), Qt::CaseInsensitive))
                   || name.contains(QLatin1String("Acoustic Mirror"), Qt::CaseInsensitive)) {
            Effect fx;
            fx.catalogId = QStringLiteral("space.reverb");
            fx.name = QStringLiteral("Reverb");
            double mix = 0.3;
            if (params && paramsSize >= 12) {
                const qint32 dryTenths = readI32LE(params);
                const qint32 wetTenths = readI32LE(params + 4);
                const double dryLin = std::pow(10.0, (dryTenths / 10.0) / 20.0);
                const double wetLin = std::pow(10.0, (wetTenths / 10.0) / 20.0);
                mix = qBound(0.05, wetLin / std::max(0.001, dryLin + wetLin), 1.0);
            }
            fx.parameters[QStringLiteral("size")] = 0.5;
            fx.parameters[QStringLiteral("damping")] = 0.5;
            fx.parameters[QStringLiteral("width")] = 1.0;
            fx.parameters[QStringLiteral("mix")] = mix;
            effects.append(fx);
        } else if (name.contains(QLatin1String("Simple Delay"), Qt::CaseInsensitive)
                   || name.contains(QLatin1String("Multi-Tap Delay"), Qt::CaseInsensitive)) {
            Effect fx;
            fx.catalogId = QStringLiteral("space.echo");
            fx.name = QStringLiteral("Echo");
            fx.parameters[QStringLiteral("delay")] = 60.0;
            fx.parameters[QStringLiteral("decay")] = 0.4;
            fx.parameters[QStringLiteral("in_gain")] = 0.8;
            fx.parameters[QStringLiteral("out_gain")] = 0.88;
            effects.append(fx);
        } else if (name.contains(QLatin1String("Sony Volume"), Qt::CaseInsensitive)
                   || name == QLatin1String("Volume")) {
            if (outVolumeGain && params && paramsSize >= 4) {
                const float gain = readFloatLE(params);
                if (!std::isnan(gain) && !std::isinf(gain) && gain >= 0.0f && gain <= 4.0f)
                    *outVolumeGain *= static_cast<double>(gain);
            }
        } else if (name.contains(QLatin1String("Pitch Shift"), Qt::CaseInsensitive)) {
            if (outPitchSemitones && params && paramsSize >= 4) {
                const qint32 semis = readI32LE(params);
                if (semis >= -24 && semis <= 24 && semis != 0)
                    *outPitchSemitones = static_cast<double>(semis);
            }
        }
    }

    return effects;
}

void parseTrackEnvelopeChunk(const uint8_t *payload, qsizetype size, Track &track)
{
    if (!payload || size < 8)
        return;
    const quint32 envType = readU32LE(payload);
    const quint32 pointCount = readU32LE(payload + 4);
    if (pointCount == 0 || pointCount > 100000)
        return;

    // Each point: int64 timeTicks (8) + double value (8) + uint32 curveType (4) = 20 bytes
    constexpr qsizetype kPointStride = 20;
    if (8 + static_cast<qsizetype>(pointCount) * kPointStride > size)
        return;

    KeyframeTrack<double> *target = nullptr;
    double minVal = 0.0;
    double maxVal = 2.0;
    switch (envType) {
    case 0: // Volume
        target = &track.volumeEnvelope;
        minVal = 0.0;
        maxVal = 2.0;
        track.showVolumeEnvelope = true;
        break;
    case 1: // Pan
        target = &track.panEnvelope;
        minVal = -1.0;
        maxVal = 1.0;
        track.showPanEnvelope = true;
        break;
    case 2: // Composite level
        target = &track.compositeEnvelope;
        minVal = 0.0;
        maxVal = 1.0;
        track.showCompositeEnvelope = true;
        break;
    case 3: // Mute
        target = &track.muteEnvelope;
        minVal = 0.0;
        maxVal = 1.0;
        track.showMuteEnvelope = true;
        break;
    default:
        return;
    }

    for (quint32 i = 0; i < pointCount; ++i) {
        const uint8_t *pt = payload + 8 + static_cast<qsizetype>(i) * kPointStride;
        const qint64 ticks = static_cast<qint64>(readU64LE(pt));
        const double rawVal = readDoubleLE(pt + 8);
        const quint32 curve = readU32LE(pt + 16);
        if (std::isnan(rawVal) || std::isinf(rawVal))
            continue;
        const TimeUs tUs = qMax<TimeUs>(0, static_cast<TimeUs>(ticks / 10));
        double val = qBound(minVal, rawVal, maxVal);
        if (envType == 3)
            val = rawVal >= 0.5 ? 1.0 : 0.0;
        target->setKeyframe(tUs, val);
        if (curve == 1 || envType == 3)
            target->setEasing(tUs, Interpolation::Hold);
    }
}

struct RealEnvelopePoint
{
    quint64 timeTicks = 0;
    float value = 0.0f;
    quint32 curveType = 4;
};

struct RealEnvelopeData
{
    float minVal = 0.0f;
    float maxVal = 1.0f;
    float defaultVal = 1.0f;
    QList<RealEnvelopePoint> points;
};

bool parseRealEnvelopeDataChunk(const uint8_t *payload, qsizetype size, RealEnvelopeData *out)
{
    if (!payload || !out || size < 56)
        return false;

    const quint32 hdrSize = readU32LE(payload);
    const float minVal = readFloatLE(payload + 12);
    const float maxVal = readFloatLE(payload + 16);
    const float defaultVal = readFloatLE(payload + 20);
    const quint32 pointCount = readU32LE(payload + 24);
    const quint32 recordSize = readU32LE(payload + 52);

    if (hdrSize < 56 || recordSize < 16 || pointCount == 0 || pointCount > 100000)
        return false;
    if (std::isnan(minVal) || std::isinf(minVal) || std::isnan(maxVal) || std::isinf(maxVal) || minVal > maxVal)
        return false;

    const qsizetype dataStart = static_cast<qsizetype>(hdrSize);
    const qsizetype stride = static_cast<qsizetype>(recordSize);
    if (dataStart + static_cast<qsizetype>(pointCount) * stride > size)
        return false;

    out->minVal = minVal;
    out->maxVal = maxVal;
    out->defaultVal = defaultVal;
    out->points.clear();
    out->points.reserve(static_cast<qsizetype>(pointCount));

    for (quint32 i = 0; i < pointCount; ++i) {
        const uint8_t *pt = payload + dataStart + static_cast<qsizetype>(i) * stride;
        const float rawVal = readFloatLE(pt + 8);
        if (std::isnan(rawVal) || std::isinf(rawVal))
            continue;
        RealEnvelopePoint p;
        p.timeTicks = readU64LE(pt);
        p.value = rawVal;
        p.curveType = readU32LE(pt + 12);
        out->points.append(p);
    }
    return !out->points.isEmpty();
}

void parseRealTrackEnvelopeChunk(const uint8_t *payload, qsizetype size, Track &track)
{
    RealEnvelopeData env;
    if (!parseRealEnvelopeDataChunk(payload, size, &env))
        return;

    KeyframeTrack<double> *target = nullptr;
    bool isMute = false;
    if (track.type == TrackType::Audio) {
        if (env.minVal >= -0.01f && env.maxVal > 1.5f) {
            target = &track.volumeEnvelope;
            track.showVolumeEnvelope = true;
        } else if (env.minVal < -0.5f && env.maxVal <= 1.01f) {
            target = &track.panEnvelope;
            track.showPanEnvelope = true;
        } else if (env.minVal >= -0.01f && env.maxVal <= 1.01f) {
            target = &track.muteEnvelope;
            track.showMuteEnvelope = true;
            isMute = true;
        }
    } else if (track.type == TrackType::Video) {
        if (env.minVal >= -0.01f && env.maxVal <= 1.01f) {
            target = &track.compositeEnvelope;
            track.showCompositeEnvelope = true;
        }
    }
    if (!target)
        return;

    const double lo = static_cast<double>(env.minVal);
    const double hi = static_cast<double>(env.maxVal);
    for (const RealEnvelopePoint &pt : env.points) {
        const TimeUs tUs = ticksToUs(pt.timeTicks);
        double val = qBound(lo, static_cast<double>(pt.value), hi);
        if (isMute)
            val = pt.value >= 0.5f ? 1.0 : 0.0;
        target->setKeyframe(tUs, val);
        if (pt.curveType == 1 || isMute)
            target->setEasing(tUs, Interpolation::Hold);
    }
}

void parseRealEventVelocityChunk(const uint8_t *payload, qsizetype size,
                                 QList<QPair<quint64, double>> *outPoints)
{
    if (!outPoints)
        return;
    RealEnvelopeData env;
    if (!parseRealEnvelopeDataChunk(payload, size, &env))
        return;
    if (env.minVal > -0.5f || env.maxVal < 2.0f)
        return;

    for (const RealEnvelopePoint &pt : env.points) {
        outPoints->append(qMakePair(pt.timeTicks, qBound(-1.0, static_cast<double>(pt.value), 10.0)));
    }
}

void parseVideoTrackPropsChunk(const uint8_t *payload, qsizetype payloadSize, Track &track,
                               drift::interchange::InterchangeReport *report)
{
    if (!payload || payloadSize < 0x6c)
        return;

    // 184-byte VEGAS video track properties struct:
    //   +0x60: u32 CompositeMode (0=SrcAlpha, 1=Custom(+GUID at +0x6c), 2=Add, 3=Screen, 4=Subtract,
    //          5=Multiply, 6=Overlay, 7=HardLight, 8=SrcAlpha3D, 9=Dodge, 10=Burn, 11=Darken,
    //          12=Lighten, 13=Difference, 14=DifferenceSquared, 15=Cut)
    //   +0x68: f32 CompositeLevel (track opacity 0..1)
    const quint32 mode = readU32LE(payload + 0x60);
    const float level = readFloatLE(payload + 0x68);

    switch (mode) {
    case 0: // Source Alpha
        track.compositeBlendMode = BlendMode::Normal;
        break;
    case 1: // Custom compositor plugin GUID at +0x6c..+0x7b
        track.compositeBlendMode = BlendMode::Normal;
        if (report) {
            report->add(drift::interchange::InterchangeIssue::Severity::Degraded,
                        QStringLiteral("composite"),
                        QStringLiteral("A custom VEGAS track compositor plug-in was replaced with Normal blending."),
                        track.name);
        }
        break;
    case 2:
        track.compositeBlendMode = BlendMode::Add;
        break;
    case 3:
        track.compositeBlendMode = BlendMode::Screen;
        break;
    case 4:
        track.compositeBlendMode = BlendMode::Subtract;
        break;
    case 5:
        track.compositeBlendMode = BlendMode::Multiply;
        break;
    case 6:
        track.compositeBlendMode = BlendMode::Overlay;
        break;
    case 7:
        track.compositeBlendMode = BlendMode::HardLight;
        break;
    case 8: // 3D Source Alpha
        track.compositeBlendMode = BlendMode::Normal;
        break;
    case 9:
        track.compositeBlendMode = BlendMode::ColorDodge;
        break;
    case 10:
        track.compositeBlendMode = BlendMode::ColorBurn;
        break;
    case 11:
        track.compositeBlendMode = BlendMode::Darken;
        break;
    case 12:
        track.compositeBlendMode = BlendMode::Lighten;
        break;
    case 13:
        track.compositeBlendMode = BlendMode::Difference;
        break;
    case 14: // Difference Squared
        track.compositeBlendMode = BlendMode::Difference;
        break;
    case 15: // Cut
        track.compositeBlendMode = BlendMode::Normal;
        break;
    default:
        break;
    }

    if (!std::isnan(level) && !std::isinf(level) && level >= 0.0f && level < 0.999f
        && track.compositeEnvelope.isEmpty()) {
        track.compositeEnvelope.setKeyframe(0, static_cast<double>(qBound(0.0f, level, 1.0f)));
    }
}

QString extractPathFromPayload(const uint8_t *data, qsizetype size)
{
    if (size < 4)
        return {};

    // 1. Search for UTF-16LE "META:\" before generic ":\" so "A:\" inside "META:\" does not shadow it.
    static const uint8_t kMetaPrefix[12] = { 'M', 0, 'E', 0, 'T', 0, 'A', 0, ':', 0, '\\', 0 };
    for (qsizetype i = 0; i + 12 <= size; i += 2) {
        if (std::memcmp(data + i, kMetaPrefix, 12) == 0) {
            const QString path = readUtf16String(data, size, i);
            if (!path.isEmpty())
                return path;
        }
    }

    // 2. Search for UTF-16LE Windows drive separator ":\" (0x3a, 0x00, 0x5c, 0x00) or ":/" (0x3a, 0x00, 0x2f, 0x00)
    static const uint8_t kColonBackslash[4] = { 0x3a, 0x00, 0x5c, 0x00 };
    static const uint8_t kColonSlash[4] = { 0x3a, 0x00, 0x2f, 0x00 };
    for (qsizetype i = 0; i + 4 <= size; i += 2) {
        if (std::memcmp(data + i, kColonBackslash, 4) == 0 || std::memcmp(data + i, kColonSlash, 4) == 0) {
            const qsizetype start = (i >= 2) ? (i - 2) : i;
            const QString path = readUtf16String(data, size, start);
            if (!path.isEmpty())
                return path;
        }
    }

    // 3. Fallback to common VEGAS payload offsets (96, 102, 128, 134, 64)
    for (const qsizetype off : { 96, 102, 128, 134, 64 }) {
        if (off + 2 <= size) {
            const QString s = readUtf16String(data, size, off);
            if (!s.isEmpty() && (s.contains(QLatin1Char('/')) || s.contains(QLatin1Char('\\'))))
                return s;
        }
    }

    return {};
}

QString cleanMediaFilename(const QString &rawPath)
{
    QString s = rawPath;
    s.replace(QLatin1Char('\\'), QLatin1Char('/'));

    // Handle META:\SubClip\{<path>}
    const qsizetype openBrace = s.indexOf(QLatin1Char('{'));
    const qsizetype closeBrace = s.indexOf(QLatin1Char('}'), openBrace + 1);
    if (openBrace >= 0 && closeBrace > openBrace) {
        const QString inside = s.mid(openBrace + 1, closeBrace - openBrace - 1);
        if (inside.contains(QLatin1Char('/')) || inside.contains(QLatin1Char('.')))
            s = inside;
    }

    QString diskName = QFileInfo(s).fileName();
    const qsizetype braceIdx = diskName.indexOf(QLatin1Char('}'));
    if (braceIdx > 0 && !diskName.startsWith(QLatin1Char('{')))
        diskName = diskName.left(braceIdx);
    return diskName;
}

QString resolveMediaFile(const QString &winPath, const QString &diskName,
                         const QString &sourceDir, const QList<QDir> &searchDirs,
                         const QHash<QString, QStringList> &indexedFiles)
{
    if (diskName.isEmpty())
        return {};

    const QString normWin = QString(winPath).replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QFileInfo diskInfo(diskName);
    const QString baseName = diskInfo.completeBaseName();
    const QString ext = diskInfo.suffix().toLower();
    const QString movName = baseName + QStringLiteral(".mov");
    const QString remapFrom = qEnvironmentVariable("DRIFT_MEDIA_REMAP_FROM");
    const QString remapTo = qEnvironmentVariable("DRIFT_MEDIA_REMAP_TO");

    const bool isMov = (ext == QLatin1String("mov"));
    // Audio, images, or documents should not be redirected to .mov
    const bool isVideoCandidate = !isMov && (ext == QLatin1String("mts") || ext == QLatin1String("m2ts")
                                            || ext == QLatin1String("m2t") || ext == QLatin1String("ts")
                                            || ext == QLatin1String("mp4") || ext == QLatin1String("m4v")
                                            || ext == QLatin1String("avi") || ext == QLatin1String("mkv")
                                            || ext == QLatin1String("wmv") || ext == QLatin1String("flv")
                                            || ext == QLatin1String("webm") || ext == QLatin1String("vob")
                                            || ext.isEmpty());

    // Subpath relative matches from winPath
    // E.g. "G:/Against the Odds/Episode 4/Day 4/00017.MTS" -> checks "Day 4/00017.mov" vs "Day 4/00017.MTS"
    QStringList movSubpathCandidates;
    QStringList origSubpathCandidates;
    const QStringList winParts = normWin.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (int i = 1; i <= std::min(qsizetype(4), winParts.size()); ++i) {
        const QString sub = winParts.mid(winParts.size() - i).join(QLatin1Char('/'));
        origSubpathCandidates.append(sub);
        const QFileInfo subInfo(sub);
        const QString subDir = subInfo.path();
        const QString movSub = (subDir.isEmpty() || subDir == QLatin1String("."))
                               ? (subInfo.completeBaseName() + QStringLiteral(".mov"))
                               : (subDir + QLatin1Char('/') + subInfo.completeBaseName() + QStringLiteral(".mov"));
        movSubpathCandidates.append(movSub);
    }

    // 1. If video media, check for converted ProRes .mov FIRST (in same dir, Transcodes_ProRes, or matching subpaths)
    if (isVideoCandidate) {
        for (const QDir &dir : searchDirs) {
            if (!dir.exists())
                continue;
            for (const QString &movSub : movSubpathCandidates) {
                if (dir.exists(movSub))
                    return dir.filePath(movSub);
            }
            // Bare movName is valid if in sourceDir or in a Transcodes_ProRes directory
            if (dir == QDir(sourceDir) || dir.dirName() == QLatin1String("Transcodes_ProRes")) {
                if (dir.exists(movName))
                    return dir.filePath(movName);
            }
        }

        // Fast lookup from project tree index for .mov only when matching parent subdirectory
        const QString movLow = movName.toLower();
        if (indexedFiles.contains(movLow)) {
            const QStringList &candidates = indexedFiles.value(movLow);
            for (const QString &c : candidates) {
                if (winParts.size() >= 2 && c.contains(winParts.at(winParts.size() - 2), Qt::CaseInsensitive))
                    return c;
            }
        }

        // Environment-configured remap fallback for .mov
        if (!remapFrom.isEmpty() && !remapTo.isEmpty() && !sourceDir.isEmpty()) {
            QString altSource = sourceDir;
            if (altSource.startsWith(remapFrom))
                altSource.replace(0, remapFrom.size(), remapTo);

            if (altSource != sourceDir && QDir(altSource).exists()) {
                const QDir altDir(altSource);
                for (const QString &movSub : movSubpathCandidates) {
                    if (altDir.exists(movSub))
                        return altDir.filePath(movSub);
                }
                if (altDir == QDir(altSource) || altDir.dirName() == QLatin1String("Transcodes_ProRes")) {
                    if (altDir.exists(movName))
                        return altDir.filePath(movName);
                }
            }
        }
    }

    // 2. Direct absolute path match for original file
    const QFileInfo direct(diskName);
    if (direct.isAbsolute() && direct.exists())
        return direct.canonicalFilePath();

    const QFileInfo winInfo(normWin);
    if (winInfo.isAbsolute() && winInfo.exists())
        return winInfo.canonicalFilePath();

    // 3. Search directories for original file
    for (const QDir &dir : searchDirs) {
        if (!dir.exists())
            continue;
        for (const QString &sub : origSubpathCandidates) {
            if (dir.exists(sub))
                return dir.filePath(sub);
        }
        if (dir.exists(diskName))
            return dir.filePath(diskName);
    }

    // 4. Fast lookup from project tree index for original filename
    const QString lowName = diskName.toLower();
    if (indexedFiles.contains(lowName)) {
        const QStringList &candidates = indexedFiles.value(lowName);
        for (const QString &c : candidates) {
            if (winParts.size() >= 2 && c.contains(winParts.at(winParts.size() - 2), Qt::CaseInsensitive))
                return c;
        }
        return candidates.first();
    }

    // 5. Environment-configured remap fallback for original file
    if (!remapFrom.isEmpty() && !remapTo.isEmpty() && !sourceDir.isEmpty()) {
        QString altSource = sourceDir;
        if (altSource.startsWith(remapFrom))
            altSource.replace(0, remapFrom.size(), remapTo);

        if (altSource != sourceDir && QDir(altSource).exists()) {
            const QDir altDir(altSource);
            for (const QString &sub : origSubpathCandidates) {
                if (altDir.exists(sub))
                    return altDir.filePath(sub);
            }
            if (altDir.exists(diskName))
                return altDir.filePath(diskName);
        }
    }

    return diskName;
}

struct PanCropKeyframe
{
    qint64 timeTicks = 0;
    double w = 0.0;
    double h = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    double rot = 0.0;
};

struct PanCropData
{
    quint32 sourceWidth = 0;
    quint32 sourceHeight = 0;
    QList<PanCropKeyframe> keyframes;
    std::optional<Mask> mask;
};

PanCropData parsePanCropChunk(const uint8_t *payload, qsizetype size)
{
    PanCropData result;
    if (!payload || size < 32)
        return result;

    // 1. Locate EPCS chunk for source dimensions
    static const uint8_t kFourCCEpcs[4] = {'E', 'P', 'C', 'S'};
    for (qsizetype i = 0; i + 8 <= size; ++i) {
        if (std::memcmp(payload + i, kFourCCEpcs, 4) == 0) {
            const quint32 epcsLen = readU32LE(payload + i + 4);
            const qsizetype dataStart = i + 8;
            if (dataStart + 52 <= size && dataStart + static_cast<qsizetype>(epcsLen) <= size) {
                result.sourceWidth = readU32LE(payload + dataStart + 44);
                result.sourceHeight = readU32LE(payload + dataStart + 48);
            }
            break;
        }
    }

    // 2. Locate POSK chunks for keyframes
    static const uint8_t kFourCCPosk[4] = {'P', 'O', 'S', 'K'};
    qsizetype pos = 0;
    while (pos + 8 <= size) {
        if (std::memcmp(payload + pos, kFourCCPosk, 4) == 0) {
            const quint32 poskLen = readU32LE(payload + pos + 4);
            const qsizetype dataStart = pos + 8;
            if (poskLen >= 60 && dataStart + static_cast<qsizetype>(poskLen) <= size) {
                PanCropKeyframe kf;
                kf.timeTicks = static_cast<qint64>(readU64LE(payload + dataStart));
                kf.w = readDoubleLE(payload + dataStart + 20);
                kf.h = readDoubleLE(payload + dataStart + 28);
                kf.cx = readDoubleLE(payload + dataStart + 36);
                kf.cy = readDoubleLE(payload + dataStart + 44);
                kf.rot = readDoubleLE(payload + dataStart + 52);
                result.keyframes.append(kf);
                pos = dataStart + poskLen;
                continue;
            }
        }
        ++pos;
    }

    // 3. Locate MASK / MSKK Bezier mask path subchunks (flags + feather + vertexCount + (x, y) doubles)
    static const uint8_t kFourCCMask[4] = {'M', 'A', 'S', 'K'};
    static const uint8_t kFourCCMskk[4] = {'M', 'S', 'K', 'K'};
    const double sw = result.sourceWidth > 0 ? double(result.sourceWidth) : 1920.0;
    const double sh = result.sourceHeight > 0 ? double(result.sourceHeight) : 1080.0;
    for (qsizetype i = 0; i + 8 <= size; ++i) {
        if (std::memcmp(payload + i, kFourCCMask, 4) == 0
            || std::memcmp(payload + i, kFourCCMskk, 4) == 0) {
            const quint32 mLen = readU32LE(payload + i + 4);
            const qsizetype dStart = i + 8;
            // Header: uint32 flags (bit0 = negative/invert) + double featherPx + uint32 vertexCount
            if (mLen >= 16 && dStart + static_cast<qsizetype>(mLen) <= size) {
                const quint32 flags = readU32LE(payload + dStart);
                const double feather = readDoubleLE(payload + dStart + 4);
                const quint32 vertexCount = readU32LE(payload + dStart + 12);
                if (vertexCount >= 3 && vertexCount <= 4096
                    && 16 + static_cast<qsizetype>(vertexCount) * 16 <= static_cast<qsizetype>(mLen)) {
                    Mask mask;
                    mask.shape = MaskShape::Freeform;
                    mask.enabled = true;
                    mask.invert = (flags & 0x01) != 0;
                    if (!std::isnan(feather) && !std::isinf(feather) && feather >= 0.0)
                        mask.feather = qBound(0.0, feather, 200.0);
                    mask.vertices.reserve(static_cast<qsizetype>(vertexCount));
                    for (quint32 v = 0; v < vertexCount; ++v) {
                        const uint8_t *vp = payload + dStart + 16 + static_cast<qsizetype>(v) * 16;
                        const double vx = readDoubleLE(vp);
                        const double vy = readDoubleLE(vp + 8);
                        if (std::isnan(vx) || std::isnan(vy) || std::isinf(vx) || std::isinf(vy))
                            continue;
                        // Accept either normalized [0..1] or source-pixel coordinates.
                        const double nx = (vx > 1.5 || vx < -0.5) ? (vx / sw) : vx;
                        const double ny = (vy > 1.5 || vy < -0.5) ? (vy / sh) : vy;
                        ShapeVertex sv;
                        sv.p = QPointF(qBound(-0.5, nx, 1.5), qBound(-0.5, ny, 1.5));
                        mask.vertices.append(sv);
                    }
                    if (mask.vertices.size() >= 3) {
                        result.mask = mask;
                        break;
                    }
                }
            }
        }
    }

    return result;
}

void applyPanCropToClip(Clip &clip, const PanCropData &panCrop, int canvasWidth, int canvasHeight)
{
    if (panCrop.mask.has_value())
        clip.mask = *panCrop.mask;

    if (panCrop.keyframes.isEmpty())
        return;

    quint32 sw = panCrop.sourceWidth;
    quint32 sh = panCrop.sourceHeight;
    if (sw == 0)
        sw = (canvasWidth > 0) ? canvasWidth : 1920;
    if (sh == 0)
        sh = (canvasHeight > 0) ? canvasHeight : 1080;

    // Check if keyframes are animated (differ in position/zoom/rotation over time)
    bool isAnimated = false;
    if (panCrop.keyframes.size() > 1) {
        const auto &first = panCrop.keyframes.first();
        for (int i = 1; i < panCrop.keyframes.size(); ++i) {
            const auto &kf = panCrop.keyframes[i];
            if (std::abs(kf.w - first.w) > 0.5 || std::abs(kf.h - first.h) > 0.5
                || std::abs(kf.cx - first.cx) > 0.5 || std::abs(kf.cy - first.cy) > 0.5
                || std::abs(kf.rot - first.rot) > 0.001) {
                isAnimated = true;
                break;
            }
        }
    }

    const auto &firstKf = panCrop.keyframes.first();
    const bool isZoomedOut = (firstKf.w > sw + 1.0 || firstKf.h > sh + 1.0);

    if (!isAnimated && !isZoomedOut) {
        // P8-01: Static cropping & letterbox matching into Clip::sourceFrame and Clip::sourceFrameAngle
        const bool isIdentity = std::abs(firstKf.w - sw) < 1.0 && std::abs(firstKf.h - sh) < 1.0
                                && std::abs(firstKf.cx - sw / 2.0) < 1.0
                                && std::abs(firstKf.cy - sh / 2.0) < 1.0
                                && std::abs(firstKf.rot) < 1e-4;
        if (!isIdentity && firstKf.w > 0.0 && firstKf.h > 0.0) {
            const double cropLeft = firstKf.cx - firstKf.w / 2.0;
            const double cropTop = firstKf.cy - firstKf.h / 2.0;
            const double normX = cropLeft / static_cast<double>(sw);
            const double normY = cropTop / static_cast<double>(sh);
            const double normW = firstKf.w / static_cast<double>(sw);
            const double normH = firstKf.h / static_cast<double>(sh);
            clip.sourceFrame = drift::normalizedSourceFrame(normX, normY, normW, normH);
            const double angleDeg = qRadiansToDegrees(firstKf.rot);
            clip.sourceFrameAngle = drift::normalizedSourceAngle(angleDeg);
        }
    } else {
        // P8-02: 2D pan and zoom motion keyframes into Clip::positionX/Y, Clip::scaleX/Y, and Clip::rotation
        clip.sourceFrame = QRectF(0, 0, 1, 1);
        clip.sourceFrameAngle = 0.0;

        const double cWidth = (canvasWidth > 0) ? canvasWidth : sw;
        const double cHeight = (canvasHeight > 0) ? canvasHeight : sh;

        // If the first keyframe is placed after clip start, insert initial keyframe at t = 0
        if (panCrop.keyframes.first().timeTicks > 0) {
            const auto &kf = panCrop.keyframes.first();
            const double sx = static_cast<double>(sw) / kf.w;
            const double sy = static_cast<double>(sh) / kf.h;
            const double px = (cWidth / 2.0) - (kf.cx - sw / 2.0) * sx;
            const double py = (cHeight / 2.0) - (kf.cy - sh / 2.0) * sy;
            const double rotDeg = -qRadiansToDegrees(kf.rot);

            clip.scaleX.setKeyframe(0, sx);
            clip.scaleY.setKeyframe(0, sy);
            clip.positionX.setKeyframe(0, px);
            clip.positionY.setKeyframe(0, py);
            if (std::abs(rotDeg) > 0.001)
                clip.rotation.setKeyframe(0, rotDeg);
        }

        for (const PanCropKeyframe &kf : panCrop.keyframes) {
            if (kf.w <= 0.0 || kf.h <= 0.0)
                continue;
            const TimeUs keyTimeUs = static_cast<TimeUs>(kf.timeTicks / 10);
            const double sx = static_cast<double>(sw) / kf.w;
            const double sy = static_cast<double>(sh) / kf.h;
            const double px = (cWidth / 2.0) - (kf.cx - sw / 2.0) * sx;
            const double py = (cHeight / 2.0) - (kf.cy - sh / 2.0) * sy;
            const double rotDeg = -qRadiansToDegrees(kf.rot);

            clip.scaleX.setKeyframe(keyTimeUs, sx);
            clip.scaleY.setKeyframe(keyTimeUs, sy);
            clip.positionX.setKeyframe(keyTimeUs, px);
            clip.positionY.setKeyframe(keyTimeUs, py);
            if (std::abs(rotDeg) > 0.001 || !clip.rotation.isEmpty()) {
                clip.rotation.setKeyframe(keyTimeUs, rotDeg);
            }
        }
    }
}

} // namespace

bool isVegasData(const QByteArray &data)
{
    if (data.size() < 40)
        return false;
    return std::memcmp(data.constData(), kGuidW64Riff, 16) == 0;
}

bool isVegasProject(const QString &filePath)
{
    if (filePath.endsWith(QLatin1String(".veg"), Qt::CaseInsensitive))
        return true;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray header = file.read(40);
    return isVegasData(header);
}

Expected<Project> readProject(const QString &filePath,
                              drift::interchange::InterchangeReport *report,
                              QSet<QString> visitedPaths, int depth)
{
    const QString canon = QFileInfo(filePath).canonicalFilePath();
    if (!canon.isEmpty())
        visitedPaths.insert(canon);

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(QObject::tr("Could not open file: %1").arg(filePath));
    }
    const QByteArray data = file.readAll();
    const QString sourceDir = QFileInfo(filePath).canonicalPath();
    return readProjectData(data, sourceDir, report, visitedPaths, depth);
}

ProjectSummary parseProjectSummary(const QByteArray &data)
{
    ProjectSummary summary;
    if (data.size() < 12)
        return summary;

    const auto *bytes = reinterpret_cast<const uint8_t *>(data.constData());
    const qsizetype totalSize = data.size();

    auto assignTag = [&](const QString &tag, const QString &val) {
        if (val.isEmpty())
            return;
        if (tag == QLatin1String("INAM")) {
            if (summary.title.isEmpty()) summary.title = val;
        } else if (tag == QLatin1String("IART")) {
            if (summary.author.isEmpty()) summary.author = val;
        } else if (tag == QLatin1String("ICMT")) {
            if (summary.comments.isEmpty()) summary.comments = val;
        } else if (tag == QLatin1String("ICOP")) {
            if (summary.copyright.isEmpty()) summary.copyright = val;
        } else if (tag == QLatin1String("IENG")) {
            if (summary.engineer.isEmpty()) summary.engineer = val;
        } else if (tag == QLatin1String("ICRD")) {
            if (summary.creationDate.isEmpty()) summary.creationDate = val;
        } else if (tag == QLatin1String("ISBJ")) {
            if (summary.subject.isEmpty()) summary.subject = val;
        } else if (tag == QLatin1String("IGNR")) {
            if (summary.genre.isEmpty()) summary.genre = val;
        } else if (tag == QLatin1String("ISFT")) {
            if (summary.software.isEmpty()) summary.software = val;
        } else {
            summary.customFields.insert(tag, val);
        }
    };

    auto decodeString = [](const uint8_t *payload, qsizetype len) -> QString {
        if (len <= 0)
            return {};
        // Check if string is UTF-16LE (e.g. second byte is 0 for western text, or starts with null)
        bool isUtf16 = false;
        if (len >= 2 && (len % 2 == 0)) {
            if (payload[0] == 0 && payload[1] == 0)
                isUtf16 = true;
            else if (payload[0] != 0 && payload[1] == 0)
                isUtf16 = true;
        }
        if (isUtf16) {
            const auto *chars = reinterpret_cast<const char16_t *>(payload);
            qsizetype charCount = len / 2;
            while (charCount > 0 && chars[charCount - 1] == 0)
                --charCount;
            if (charCount > 0) {
                QString s = QString::fromUtf16(chars, charCount).trimmed();
                if (!s.isEmpty())
                    return s;
            }
        }
        // Fallback to UTF-8 / ASCII
        qsizetype byteCount = len;
        while (byteCount > 0 && payload[byteCount - 1] == 0)
            --byteCount;
        if (byteCount > 0)
            return QString::fromUtf8(reinterpret_cast<const char *>(payload), byteCount).trimmed();
        return {};
    };

    // 1. Sony Wave64 RIFF format
    if (isVegasData(data)) {
        // Find kGuidSummaryChunk or kTypeSummaryList
        qsizetype scanPos = 40;
        while (scanPos + 24 <= totalSize) {
            const void *found = std::memchr(bytes + scanPos, kGuidSummaryChunk[0], totalSize - scanPos);
            if (!found)
                break;
            const qsizetype idx = static_cast<const uint8_t *>(found) - bytes;
            if (idx + 24 > totalSize)
                break;

            if (std::memcmp(bytes + idx, kGuidSummaryChunk, 16) == 0) {
                const quint64 chunkSize = readU64LE(bytes + idx + 16);
                if (chunkSize >= 24 && idx + static_cast<qsizetype>(chunkSize) <= totalSize) {
                    const uint8_t *payload = bytes + idx + 24;
                    const qsizetype payloadSize = static_cast<qsizetype>(chunkSize - 24);
                    if (payloadSize >= 8) {
                        const quint32 fieldCount = readU32LE(payload + 4);
                        qsizetype fieldPos = 8;
                        for (quint32 f = 0; f < fieldCount && fieldPos + 8 <= payloadSize; ++f) {
                            const QString tag = QString::fromLatin1(reinterpret_cast<const char *>(payload + fieldPos), 4);
                            const quint32 fieldLen = readU32LE(payload + fieldPos + 4);
                            fieldPos += 8;
                            if (fieldPos + static_cast<qsizetype>(fieldLen) > payloadSize)
                                break;
                            const QString val = decodeString(payload + fieldPos, fieldLen);
                            assignTag(tag, val);
                            fieldPos += fieldLen;
                        }
                    }
                }
            }
            scanPos = idx + 1;
        }
    }

    // 2. Standard 4-byte RIFF / AVI / WAV LIST 'INFO' chunks
    {
        qsizetype pos = 0;
        while (pos + 12 <= totalSize) {
            const void *found = std::memchr(bytes + pos, 'L', totalSize - pos);
            if (!found)
                break;
            const qsizetype idx = static_cast<const uint8_t *>(found) - bytes;
            if (idx + 12 > totalSize)
                break;

            if (std::memcmp(bytes + idx, "LIST", 4) == 0 && std::memcmp(bytes + idx + 8, "INFO", 4) == 0) {
                const quint32 listSize = readU32LE(bytes + idx + 4);
                const qsizetype listEnd = qMin(totalSize, idx + 8 + static_cast<qsizetype>(listSize));
                qsizetype subPos = idx + 12;
                while (subPos + 8 <= listEnd) {
                    const QString tag = QString::fromLatin1(reinterpret_cast<const char *>(bytes + subPos), 4);
                    const quint32 subSize = readU32LE(bytes + subPos + 4);
                    subPos += 8;
                    if (subPos + static_cast<qsizetype>(subSize) > listEnd)
                        break;
                    const QString val = decodeString(bytes + subPos, subSize);
                    assignTag(tag, val);
                    subPos += (subSize + 1) & ~1; // 2-byte word aligned
                }
            }
            pos = idx + 1;
        }
    }

    return summary;
}

Expected<Project> readProjectData(const QByteArray &data, const QString &sourceDir,
                                  drift::interchange::InterchangeReport *report,
                                  QSet<QString> visitedPaths, int depth)
{
    if (data.size() < 64 || !isVegasData(data)) {
        return std::unexpected(QObject::tr("Not a valid VEGAS Pro project file"));
    }

    const auto *bytes = reinterpret_cast<const uint8_t *>(data.constData());
    const qsizetype totalSize = data.size();

    // Chunk 0: Project settings (starts at offset 40)
    const quint64 c0Size = readU64LE(bytes + 56);
    if (c0Size < 24 || 64 + c0Size - 24 > static_cast<quint64>(totalSize)) {
        return std::unexpected(QObject::tr("The VEGAS Pro project header is corrupted"));
    }

    const uint8_t *c0Payload = bytes + 64;
    quint32 sampleRate = 48000;
    if (c0Size >= 40)
        sampleRate = readU32LE(c0Payload + 12);
    if (sampleRate < 8000 || sampleRate > 192000)
        sampleRate = 48000;

    double fps = 23.976023976023978;
    if (c0Size >= 48) {
        const double readFps = readDoubleLE(c0Payload + 16);
        if (readFps >= 1.0 && readFps <= 240.0)
            fps = readFps;
    }

    int canvasWidth = 1920;
    int canvasHeight = 1080;
    if (c0Size >= 472) {
        const quint32 wCand = readU32LE(c0Payload + 440);
        const quint32 hCand = readU32LE(c0Payload + 444);
        if (wCand >= 320 && wCand <= 7680 && hCand >= 240 && hCand <= 4320) {
            canvasWidth = static_cast<int>(wCand);
            canvasHeight = static_cast<int>(hCand);
        }
    }

    Project project;
    project.setResolution(canvasWidth, canvasHeight);
    project.setFpsFromDouble(fps);
    project.setSampleRate(static_cast<int>(sampleRate));

    // Project summary metadata (RIFF INFO chunk: INAM, IART, ICMT, etc.)
    const ProjectSummary summary = parseProjectSummary(data);
    if (!summary.title.isEmpty())
        project.setName(summary.title);
    if (!summary.author.isEmpty())
        project.setAuthor(summary.author);
    if (!summary.comments.isEmpty()) {
        project.setDescription(summary.comments);
        project.setNotes(summary.comments);
    }
    if (!summary.copyright.isEmpty() || !summary.engineer.isEmpty()) {
        QString extra;
        if (!summary.copyright.isEmpty())
            extra += QStringLiteral("Copyright: %1").arg(summary.copyright);
        if (!summary.engineer.isEmpty()) {
            if (!extra.isEmpty()) extra += QLatin1Char('\n');
            extra += QStringLiteral("Engineer: %1").arg(summary.engineer);
        }
        if (project.description().isEmpty()) {
            project.setDescription(extra);
            project.setNotes(extra);
        } else if (!project.description().contains(summary.copyright)) {
            const QString combined = project.description() + QStringLiteral("\n") + extra;
            project.setDescription(combined);
            project.setNotes(combined);
        }
    }

    // Search directories for media resolution
    QList<QDir> searchDirs;
    if (!sourceDir.isEmpty()) {
        const QDir dir(sourceDir);
        searchDirs.append(dir);
        searchDirs.append(QDir(dir.filePath(QStringLiteral("Transcodes_ProRes"))));
        searchDirs.append(QDir(dir.filePath(QStringLiteral("../Transcodes_ProRes/") + dir.dirName())));
        searchDirs.append(QDir(dir.filePath(QStringLiteral("../Transcodes_ProRes"))));
        searchDirs.append(QDir(dir.filePath(QStringLiteral("../../Transcodes_ProRes/") + dir.dirName())));
        searchDirs.append(QDir(dir.filePath(QStringLiteral("../../Transcodes_ProRes"))));
        searchDirs.append(QDir(dir.filePath(QStringLiteral(".."))));
        searchDirs.append(QDir(dir.filePath(QStringLiteral("../.."))));

        const QString extraPaths = qEnvironmentVariable("DRIFT_MEDIA_SEARCH_PATH");
        if (!extraPaths.isEmpty()) {
            const QStringList paths = extraPaths.split(QDir::listSeparator(), Qt::SkipEmptyParts);
            for (const QString &p : paths) {
                searchDirs.append(QDir(p));
                searchDirs.append(QDir(QDir(p).filePath(QStringLiteral("Transcodes_ProRes"))));
            }
        }
    }

    // Index filenames in sourceDir and nearby project directories for fast resolution
    QHash<QString, QStringList> indexedFiles;
    if (!sourceDir.isEmpty()) {
        auto indexDirectory = [&](const QString &dirPath) {
            if (dirPath.isEmpty() || !QDir(dirPath).exists())
                return;
            QDirIterator it(dirPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            int count = 0;
            while (it.hasNext() && count < 10000) {
                it.next();
                ++count;
                indexedFiles[it.fileName().toLower()].append(it.filePath());
            }
        };

        indexDirectory(sourceDir);
        QDir parentDir(sourceDir);
        if (parentDir.cdUp()) {
            indexDirectory(parentDir.absolutePath());
            QDir grandParent(parentDir);
            if (grandParent.cdUp())
                indexDirectory(grandParent.absolutePath());
        }

        // Remap index if environment remap is specified
        const QString remapFrom = qEnvironmentVariable("DRIFT_MEDIA_REMAP_FROM");
        const QString remapTo = qEnvironmentVariable("DRIFT_MEDIA_REMAP_TO");
        if (!remapFrom.isEmpty() && !remapTo.isEmpty()) {
            QString altDir = sourceDir;
            if (altDir.startsWith(remapFrom))
                altDir.replace(0, remapFrom.size(), remapTo);
            if (altDir != sourceDir && QDir(altDir).exists()) {
                indexDirectory(altDir);
                QDir altParent(altDir);
                if (altParent.cdUp())
                    indexDirectory(altParent.absolutePath());
            }
        }
    }

    // 1. Parse Media Pool
    struct MediaEntry
    {
        QString rawFilename;
        QString resolvedPath;
        QString assetId;
        QString sequenceId;
        bool isNestedProject = false;
        bool isImage = false;
        bool isTextGenerator = false;
        bool isGenerator = false;
        QString textContent;
        TextStyle textStyle;
        double textScale = 1.0;
        QPointF textLocation{0.5, 0.5};
        QColor solidColor{0, 0, 0, 255};
        QString generatorKindId;
        QMap<QString, QVariant> generatorParams;
        QList<Effect> mediaEffects;
        quint64 subclipStartTicks = 0;
        bool subclipReversed = false;
    };
    QMap<quint32, MediaEntry> mediaPool;

    qsizetype pos = 40;
    while (pos + 24 <= totalSize) {
        const uint8_t *ptr = bytes + pos;
        const quint64 chunkSize = readU64LE(ptr + 16);
        if (chunkSize < 24 || pos + static_cast<qsizetype>(chunkSize) > totalSize)
            break;

        if (std::memcmp(ptr, kGuidW64List, 16) == 0 && pos + 40 <= totalSize
            && std::memcmp(ptr + 24, kTypeMediaPool, 16) == 0) {
            qsizetype cpos = pos + 40;
            const qsizetype cend = pos + static_cast<qsizetype>(chunkSize);
            while (cpos + 24 <= cend) {
                const uint8_t *cptr = bytes + cpos;
                const quint64 csize = readU64LE(cptr + 16);
                if (csize < 24 || cpos + static_cast<qsizetype>(csize) > cend)
                    break;

                const uint8_t *payload = cptr + 24;
                const qsizetype payloadSize = static_cast<qsizetype>(csize - 24);
                if (payloadSize >= 64) {
                    const quint32 mid = readU32LE(payload + 60);
                    const QString winPath = extractPathFromPayload(payload, payloadSize);

                    auto hasGenToken = [&](const char *token) {
                        return winPath.contains(QLatin1String(token), Qt::CaseInsensitive)
                            || containsUtf16Insensitive(payload, payloadSize, token);
                    };

                    const bool isTitles = hasGenToken("titlesandtext") || hasGenToken("protypetitler")
                                          || hasGenToken("legacytext");
                    const bool isSolid = hasGenToken("solidcolor");
                    const bool isTestPattern = hasGenToken("testpattern");
                    const bool isSmpte = isTestPattern || hasGenToken("colorbars") || hasGenToken("smptebars");
                    const bool isGradient = hasGenToken("colorgradient");
                    const bool isNoise = hasGenToken("noisetexture");
                    const bool isChecker = hasGenToken("checkerboard");
                    const bool isCreditRoll = hasGenToken("creditroll") || hasGenToken("credit roll")
                                              || hasGenToken("02FD3B60-986B-11D4");
                    const bool isTimecodeGen = hasGenToken("timecode");

                    if (isTitles) {
                        MediaEntry entry;
                        entry.isTextGenerator = true;
                        extractTitlesAndText(payload, payloadSize, &entry.textContent, &entry.textStyle,
                                             &entry.textScale, &entry.textLocation);
                        entry.rawFilename = entry.textContent.split(QLatin1Char('\n')).first().trimmed();
                        if (entry.rawFilename.size() > 30)
                            entry.rawFilename = entry.rawFilename.left(30) + QStringLiteral("…");
                        if (entry.rawFilename.isEmpty())
                            entry.rawFilename = QStringLiteral("Title");
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    if (isSolid) {
                        MediaEntry entry;
                        entry.isGenerator = true;
                        entry.generatorKindId = QStringLiteral("gen.solid");
                        extractSolidColor(payload, payloadSize, &entry.solidColor);
                        entry.generatorParams.insert(QStringLiteral("color"), generatorColorHex(entry.solidColor, true));
                        entry.rawFilename = QStringLiteral("Solid Color");
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    if (isSmpte) {
                        MediaEntry entry;
                        entry.isGenerator = true;
                        if (hasGenToken("Grid") || hasGenToken("Crosshatch")) {
                            entry.generatorKindId = QStringLiteral("gen.grid");
                        } else {
                            entry.generatorKindId = QStringLiteral("gen.bars");
                            int style = 0;
                            if (hasGenToken("Gradient") || hasGenToken("Grey") || hasGenToken("Gray"))
                                style = 2;
                            else if (hasGenToken("100%"))
                                style = 1;
                            entry.generatorParams.insert(QStringLiteral("style"), style);
                        }
                        entry.rawFilename = isTestPattern ? QStringLiteral("Test Pattern")
                                                          : QStringLiteral("SMPTE Bars");
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    if (isGradient) {
                        MediaEntry entry;
                        entry.isGenerator = true;
                        entry.generatorKindId = QStringLiteral("gen.gradient");
                        entry.generatorParams.insert(
                            QStringLiteral("type"),
                            (hasGenToken("Radial") || hasGenToken("Elliptical")) ? 1 : 0);
                        QColor c1;
                        QColor c2;
                        const bool hasC1 = extractRgbaParam(payload, payloadSize, "Color0", &c1)
                                           || extractRgbaParam(payload, payloadSize, "ColorA", &c1);
                        const bool hasC2 = extractRgbaParam(payload, payloadSize, "Color1", &c2)
                                           || extractRgbaParam(payload, payloadSize, "ColorB", &c2);
                        if (hasC1 && hasC2) {
                            entry.generatorParams.insert(QStringLiteral("stops"), 2);
                            entry.generatorParams.insert(QStringLiteral("color1"), generatorColorHex(c1, false));
                            entry.generatorParams.insert(QStringLiteral("color2"), generatorColorHex(c2, false));
                        }
                        entry.rawFilename = QStringLiteral("Color Gradient");
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    if (isNoise) {
                        MediaEntry entry;
                        entry.isGenerator = true;
                        entry.generatorKindId = QStringLiteral("gen.noise");
                        QColor cA;
                        QColor cB;
                        if (extractRgbaParam(payload, payloadSize, "ColorA", &cA))
                            entry.generatorParams.insert(QStringLiteral("colorA"), generatorColorHex(cA, true));
                        if (extractRgbaParam(payload, payloadSize, "ColorB", &cB))
                            entry.generatorParams.insert(QStringLiteral("colorB"), generatorColorHex(cB, true));
                        entry.rawFilename = QStringLiteral("Noise Texture");
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    if (isChecker) {
                        MediaEntry entry;
                        entry.isGenerator = true;
                        entry.generatorKindId = QStringLiteral("gen.checker");
                        QColor cA;
                        QColor cB;
                        if (extractRgbaParam(payload, payloadSize, "Color1", &cA)
                            || extractRgbaParam(payload, payloadSize, "ColorA", &cA)) {
                            entry.generatorParams.insert(QStringLiteral("colorA"), generatorColorHex(cA, false));
                        }
                        if (extractRgbaParam(payload, payloadSize, "Color2", &cB)
                            || extractRgbaParam(payload, payloadSize, "ColorB", &cB)) {
                            entry.generatorParams.insert(QStringLiteral("colorB"), generatorColorHex(cB, false));
                        }
                        entry.rawFilename = QStringLiteral("Checkerboard");
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    if (isCreditRoll || isTimecodeGen) {
                        MediaEntry entry;
                        entry.isTextGenerator = true;
                        entry.generatorKindId = isCreditRoll ? QStringLiteral("creditRoll") : QStringLiteral("timecode");
                        if (!isCreditRoll || !extractCreditRoll(payload, payloadSize, &entry.textContent, &entry.textStyle)) {
                            extractTitlesAndText(payload, payloadSize, &entry.textContent, &entry.textStyle,
                                                 &entry.textScale, &entry.textLocation);
                        }
                        if (entry.textContent.isEmpty()) {
                            entry.textContent = isCreditRoll ? QStringLiteral("Credits")
                                                             : QStringLiteral("00:00:00:00");
                        }
                        QString titlePreview;
                        for (const QString &ln : entry.textContent.split(QLatin1Char('\n'))) {
                            const QString trimmed = ln.trimmed();
                            if (!trimmed.isEmpty()) {
                                titlePreview = trimmed;
                                break;
                            }
                        }
                        if (titlePreview.size() > 30)
                            titlePreview = titlePreview.left(30) + QStringLiteral("…");
                        entry.rawFilename = !titlePreview.isEmpty()
                            ? titlePreview
                            : (isCreditRoll ? QStringLiteral("Credit Roll") : QStringLiteral("Timecode"));
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    const qsizetype svfxIdx = winPath.indexOf(QLatin1String("Svfx:"), 0, Qt::CaseInsensitive);
                    if (svfxIdx >= 0) {
                        QString pluginToken = winPath.mid(svfxIdx);
                        const qsizetype brace = pluginToken.indexOf(QLatin1Char('}'));
                        if (brace >= 0)
                            pluginToken = pluginToken.left(brace);
                        const qsizetype colon = pluginToken.lastIndexOf(QLatin1Char(':'));
                        QString pluginLabel = (colon >= 0 ? pluginToken.mid(colon + 1) : pluginToken).trimmed();
                        if (pluginLabel.isEmpty())
                            pluginLabel = QStringLiteral("Generator");

                        MediaEntry entry;
                        entry.isGenerator = true;
                        entry.generatorKindId = QStringLiteral("gen.solid");
                        entry.generatorParams.insert(QStringLiteral("color"), QStringLiteral("#1b1f2aff"));
                        entry.rawFilename = pluginLabel;
                        entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                        mediaPool.insert(mid, entry);
                        if (report) {
                            report->add(drift::interchange::InterchangeIssue::Severity::Degraded,
                                        QStringLiteral("generator"),
                                        QStringLiteral("An unsupported VEGAS media generator was replaced with a solid placeholder."),
                                        pluginLabel);
                        }
                        cpos += (csize + 7) & ~7;
                        continue;
                    }

                    QString diskName = cleanMediaFilename(winPath);
                    if (diskName.isEmpty() || diskName.startsWith(QLatin1Char('{')))
                        diskName = QStringLiteral("media_%1").arg(mid);

                    const QString resolved = resolveMediaFile(winPath, diskName, sourceDir, searchDirs, indexedFiles);
                    const QString assetId = QUuid::createUuid().toString(QUuid::WithoutBraces);

                    const bool isVeg = resolved.endsWith(QLatin1String(".veg"), Qt::CaseInsensitive);
                    if (isVeg && QFile::exists(resolved) && depth < 8) {
                        const QString canon = QFileInfo(resolved).canonicalFilePath();
                        if (!canon.isEmpty() && !visitedPaths.contains(canon)) {
                            QSet<QString> childVisited = visitedPaths;
                            childVisited.insert(canon);
                            auto optNested = readProject(resolved, report, childVisited, depth + 1);
                            if (!optNested.has_value() && report) {
                                report->add(drift::interchange::InterchangeIssue::Severity::Dropped,
                                            QStringLiteral("nested"),
                                            QStringLiteral("A nested VEGAS project could not be imported."),
                                            diskName);
                            }
                            if (optNested.has_value() && !optNested->tracks().isEmpty()) {
                                drift::Project nestedProj = std::move(*optNested);
                                const QString seqId = project.addSequence(nestedProj.tracks());

                                for (const auto &nAsset : nestedProj.assets()) {
                                    if (!project.assets().contains(nAsset.id)) {
                                        project.assets().insert(nAsset.id, nAsset);
                                        project.assetOrder().append(nAsset.id);
                                    }
                                }

                                for (const QString &subSeqId : nestedProj.sequenceIds()) {
                                    if (!project.hasSequence(subSeqId)) {
                                        project.addSequence(nestedProj.sequenceTracks(subSeqId), subSeqId);
                                    }
                                }

                                MediaAsset asset;
                                asset.id = assetId;
                                asset.kind = MediaKind::Composite;
                                asset.sequenceId = seqId;
                                asset.name = QFileInfo(resolved).completeBaseName();
                                asset.path = resolved;
                                asset.durationUs = nestedProj.sequenceDurationUs({});
                                asset.width = nestedProj.width() > 0 ? nestedProj.width() : canvasWidth;
                                asset.height = nestedProj.height() > 0 ? nestedProj.height() : canvasHeight;
                                asset.fps = nestedProj.fpsExact() > 0.0 ? nestedProj.fpsExact() : fps;
                                asset.editFriendly = true;

                                project.assets().insert(asset.id, asset);
                                project.assetOrder().append(asset.id);

                                MediaEntry entry;
                                entry.rawFilename = diskName;
                                entry.resolvedPath = resolved;
                                entry.assetId = assetId;
                                entry.sequenceId = seqId;
                                entry.isNestedProject = true;
                                entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                                mediaPool.insert(mid, entry);

                                cpos += (csize + 7) & ~7;
                                continue;
                            }
                        }
                    }

                    auto isStillImagePath = [](const QString &p) {
                        const QString ext = QFileInfo(p).suffix().toLower();
                        return ext == QLatin1String("png") || ext == QLatin1String("jpg")
                            || ext == QLatin1String("jpeg") || ext == QLatin1String("bmp")
                            || ext == QLatin1String("webp") || ext == QLatin1String("tif")
                            || ext == QLatin1String("tiff") || ext == QLatin1String("tga")
                            || ext == QLatin1String("gif");
                    };

                    MediaEntry entry;
                    entry.rawFilename = diskName;
                    entry.resolvedPath = resolved;
                    entry.assetId = assetId;
                    entry.isImage = isStillImagePath(resolved) || isStillImagePath(diskName);
                    entry.mediaEffects = extractVideoEffects(payload, payloadSize);
                    if (winPath.contains(QLatin1String("META:\\SubClip\\"), Qt::CaseInsensitive)) {
                        static const QRegularExpression subclipRe(
                            QStringLiteral(R"(\[(\d+)\]\[(\d+)\]\[(\d+)\]\s*$)"));
                        const QRegularExpressionMatch match = subclipRe.match(winPath);
                        if (match.hasMatch()) {
                            entry.subclipStartTicks = match.captured(1).toULongLong();
                            entry.subclipReversed = (match.captured(3).toUInt() & 1u) != 0;
                        }
                    }
                    mediaPool.insert(mid, entry);

                    MediaAsset asset;
                    asset.id = assetId;
                    asset.path = resolved;
                    asset.name = QFileInfo(resolved).fileName();
                    asset.effects = entry.mediaEffects;

                    const QFileInfo resolvedInfo(resolved);
                    if (entry.isImage) {
                        asset.kind = MediaKind::Image;
                        asset.editFriendly = true;
                        QSize imgSize;
                        if (resolvedInfo.exists() && resolvedInfo.isFile()) {
                            imgSize = QImageReader(resolved).size();
                            if (!imgSize.isValid()) {
                                const MediaInfo probed = MediaProbe::probe(resolved);
                                if (probed.ok) {
                                    for (const StreamInfo &st : probed.streams) {
                                        if (st.type == StreamInfo::Type::Video && !st.attachedPicture) {
                                            imgSize = QSize(st.width, st.height);
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                        asset.width = imgSize.isValid() ? imgSize.width() : canvasWidth;
                        asset.height = imgSize.isValid() ? imgSize.height() : canvasHeight;
                    } else if (resolvedInfo.exists() && resolvedInfo.isFile()) {
                        const MediaInfo probed = MediaProbe::probe(resolved);
                        if (probed.ok) {
                            bool hasVideo = false;
                            for (const StreamInfo &st : probed.streams) {
                                if (st.type == StreamInfo::Type::Video && !st.attachedPicture) {
                                    hasVideo = true;
                                    break;
                                }
                            }
                            asset.kind = hasVideo ? MediaKind::Video : MediaKind::Audio;
                            asset.durationUs = probed.durationUs;
                            for (const StreamInfo &st : probed.streams) {
                                if (st.type == StreamInfo::Type::Video && !st.attachedPicture) {
                                    asset.width = st.width;
                                    asset.height = st.height;
                                    asset.fps = st.fps;
                                    asset.codecName = st.codecName;
                                    if (MediaProbe::isEditFriendlyCodec(st.codecName)
                                        || resolved.endsWith(QLatin1String(".mov"), Qt::CaseInsensitive)) {
                                        asset.editFriendly = true;
                                    }
                                } else if (st.type == StreamInfo::Type::Audio) {
                                    asset.channels = st.channels;
                                    asset.sampleRate = st.sampleRate;
                                    asset.hasAudio = true;
                                    asset.hasAudioKnown = true;
                                }
                            }
                        }
                    } else {
                        const QString ext = resolvedInfo.suffix().toLower();
                        if (ext == QLatin1String("mov") || ext == QLatin1String("mp4")
                            || ext == QLatin1String("mts") || ext == QLatin1String("m2ts")
                            || ext == QLatin1String("mxf") || ext == QLatin1String("avi")
                            || ext == QLatin1String("mkv") || ext == QLatin1String("webm")
                            || ext == QLatin1String("mpg") || ext == QLatin1String("mpeg")
                            || ext == QLatin1String("wmv") || ext == QLatin1String("ts")
                            || winPath.contains(QLatin1String("titlesandtext"), Qt::CaseInsensitive)) {
                            asset.kind = MediaKind::Video;
                            asset.width = canvasWidth;
                            asset.height = canvasHeight;
                            asset.fps = fps;
                            asset.editFriendly = ext == QLatin1String("mov");
                            if (winPath.contains(QLatin1String("titlesandtext"), Qt::CaseInsensitive))
                                asset.name = QStringLiteral("Titles & Text");
                        } else {
                            asset.kind = MediaKind::Audio;
                        }
                    }

                    // Extract embedded source markers from media payload if present
                    qsizetype mScan = 0;
                    while (mScan + 16 <= payloadSize) {
                        const void *found = std::memchr(payload + mScan, kGuidMarker[0], static_cast<std::size_t>(payloadSize - mScan));
                        if (!found)
                            break;
                        const qsizetype midx = static_cast<const uint8_t *>(found) - payload;
                        if (midx + 16 > payloadSize)
                            break;
                        if (std::memcmp(payload + midx, kGuidMarker, 16) == 0) {
                            auto optMarker = parseMarkerPayload(payload + midx + 16, payloadSize - (midx + 16));
                            if (optMarker.has_value() && !optMarker->name.isEmpty()
                                && !optMarker->name.startsWith(QLatin1String("Tempo: "))) {
                                SourceMarker sm;
                                sm.id = QString::number(optMarker->id);
                                sm.timeUs = optMarker->posUs;
                                sm.name = optMarker->name;
                                asset.markers.append(sm);
                            }
                        }
                        mScan = midx + 1;
                    }

                    project.assets().insert(asset.id, asset);
                    project.assetOrder().append(asset.id);
                }
                cpos += (csize + 7) & ~7;
            }
            break;
        }
        pos += (chunkSize + 7) & ~7;
    }

    // 2. Parse Event Group List (kTypeEventGroupList)
    QList<QList<quint32>> eventGroups;
    pos = 40;
    while (pos + 24 <= totalSize) {
        const uint8_t *ptr = bytes + pos;
        const quint64 chunkSize = readU64LE(ptr + 16);
        if (chunkSize < 24 || pos + static_cast<qsizetype>(chunkSize) > totalSize)
            break;

        if (std::memcmp(ptr, kGuidW64List, 16) == 0 && pos + 40 <= totalSize
            && std::memcmp(ptr + 24, kTypeEventGroupList, 16) == 0) {
            qsizetype gpos = pos + 40;
            const qsizetype gend = pos + static_cast<qsizetype>(chunkSize);
            while (gpos + 24 <= gend) {
                const uint8_t *gptr = bytes + gpos;
                const quint64 gsize = readU64LE(gptr + 16);
                if (gsize < 24 || gpos + static_cast<qsizetype>(gsize) > gend)
                    break;

                if (std::memcmp(gptr, kChunkEventGroup, 16) == 0) {
                    const uint8_t *gpayload = gptr + 24;
                    const qsizetype gpayloadSize = static_cast<qsizetype>(gsize - 24);
                    if (gpayloadSize >= 16) {
                        const quint32 eventCount = readU32LE(gpayload + 8);
                        if (eventCount > 0 && gpayloadSize >= static_cast<qsizetype>(16 + eventCount * 8)) {
                            QList<quint32> groupEvents;
                            groupEvents.reserve(eventCount);
                            for (quint32 i = 0; i < eventCount; ++i) {
                                const quint32 evId = readU32LE(gpayload + 16 + i * 8);
                                groupEvents.append(evId);
                            }
                            eventGroups.append(groupEvents);
                        }
                    }
                }
                gpos += (gsize + 7) & ~7;
            }
            break;
        }
        pos += (chunkSize + 7) & ~7;
    }

    // 3. Parse Timeline Tracks & Events
    project.tracks().clear();
    QHash<quint32, QPair<int, int>> eventIdToClipLoc;
    pos = 40;
    int trackNumber = 1;
    while (pos + 24 <= totalSize) {
        const uint8_t *ptr = bytes + pos;
        const quint64 chunkSize = readU64LE(ptr + 16);
        if (chunkSize < 24 || pos + static_cast<qsizetype>(chunkSize) > totalSize)
            break;

        if (std::memcmp(ptr, kGuidW64List, 16) == 0 && pos + 40 <= totalSize
            && std::memcmp(ptr + 24, kTypeTimeline, 16) == 0) {
            qsizetype tpos = pos + 40;
            const qsizetype tend = pos + static_cast<qsizetype>(chunkSize);
            while (tpos + 40 <= tend) {
                const quint64 tsize = readU64LE(bytes + tpos + 16);
                if (tsize < 40 || tpos + static_cast<qsizetype>(tsize) > tend)
                    break;

                if (std::memcmp(bytes + tpos, kGuidW64List, 16) == 0
                    && std::memcmp(bytes + tpos + 24, kTypeTrack, 16) == 0) {
                    // Track Header
                    TrackType trackType = TrackType::Video;
                    bool trackMuted = false;
                    bool trackSolo = false;
                    QString trackCustomName;

                    if (tpos + 64 <= tend) {
                        const quint64 tcsize = readU64LE(bytes + tpos + 56);
                        if (tcsize >= 24 && tpos + 40 + static_cast<qsizetype>(tcsize) <= tend) {
                            const uint8_t *cpayload = bytes + tpos + 64;
                            const qsizetype cpayloadSize = static_cast<qsizetype>(tcsize - 24);

                            if (cpayloadSize >= 8) {
                                const quint32 flags = readU32LE(cpayload + 4);
                                trackSolo = (flags & 0x01) != 0;
                                trackMuted = (flags & 0x02) != 0;
                            }
                            if (cpayloadSize >= 20) {
                                const quint32 nameBytes = readU32LE(cpayload + 16);
                                if (nameBytes > 0 && cpayloadSize >= 56 + static_cast<qsizetype>(nameBytes)) {
                                    const qsizetype strLen = std::min<qsizetype>(cpayloadSize - 56, nameBytes);
                                    trackCustomName = readUtf16String(cpayload + 56, strLen, 0).trimmed();
                                }
                            }
                            if (cpayloadSize >= 36) {
                                const quint32 trackTypeCode = readU32LE(cpayload + 32);
                                trackType = (trackTypeCode == 2) ? TrackType::Video : TrackType::Audio;
                            }
                        }
                    }

                    Track track;
                    track.type = trackType;
                    track.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                    track.number = trackNumber++;
                    track.muted = trackMuted;
                    track.hidden = (trackType == TrackType::Video) ? trackMuted : false;
                    track.solo = trackSolo;
                    if (trackType == TrackType::Video) {
                        const uint8_t *tPtr = bytes + tpos;
                        const qsizetype tScan = static_cast<qsizetype>(std::min<quint64>(tsize, 1024));
                        if (findUtf16(tPtr, tScan, "CompositeMultiply") >= 0)
                            track.compositeBlendMode = BlendMode::Multiply;
                        else if (findUtf16(tPtr, tScan, "CompositeScreen") >= 0)
                            track.compositeBlendMode = BlendMode::Screen;
                        else if (findUtf16(tPtr, tScan, "CompositeOverlay") >= 0)
                            track.compositeBlendMode = BlendMode::Overlay;
                        else if (findUtf16(tPtr, tScan, "CompositeAdd") >= 0)
                            track.compositeBlendMode = BlendMode::Add;
                        else if (findUtf16(tPtr, tScan, "CompositeDifference") >= 0)
                            track.compositeBlendMode = BlendMode::Difference;
                        else if (findUtf16(tPtr, tScan, "CompositeDarken") >= 0)
                            track.compositeBlendMode = BlendMode::Darken;
                        else if (findUtf16(tPtr, tScan, "CompositeLighten") >= 0)
                            track.compositeBlendMode = BlendMode::Lighten;
                    }
                    if (!trackCustomName.isEmpty()) {
                        track.name = trackCustomName;
                    } else {
                        track.name = QStringLiteral("Track %1 (%2)")
                                          .arg(track.number)
                                          .arg(trackType == TrackType::Video ? QStringLiteral("video")
                                                                             : QStringLiteral("audio"));
                    }

                    QHash<QString, QString> clipTransitionKinds;
                    qsizetype evpos = tpos + 40;
                    const qsizetype evend = tpos + static_cast<qsizetype>(tsize);
                    while (evpos + 24 <= evend) {
                        const quint64 evsize = readU64LE(bytes + evpos + 16);
                        if (evsize < 24 || evpos + static_cast<qsizetype>(evsize) > evend)
                            break;

                        if (evsize >= 40 && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                            && std::memcmp(bytes + evpos + 24, kTypeEventContainer, 16) == 0) {
                            qsizetype epos = evpos + 40;
                            const qsizetype eend = evpos + static_cast<qsizetype>(evsize);
                            while (epos + 40 <= eend) {
                                const quint64 esize = readU64LE(bytes + epos + 16);
                                if (esize < 40 || epos + static_cast<qsizetype>(esize) > eend)
                                    break;

                                if (std::memcmp(bytes + epos, kGuidW64List, 16) == 0
                                    && std::memcmp(bytes + epos + 24, kTypeEvent, 16) == 0) {
                                    qsizetype cpos = epos + 40;
                                    const qsizetype cend = epos + static_cast<qsizetype>(esize);
                                    quint64 startTicks = 0;
                                    quint64 durTicks = 0;
                                    quint64 fadeInTicks = 0;
                                    quint64 fadeOutTicks = 0;
                                    quint64 srcInTicks = 0;
                                    quint32 mid = 0;
                                    quint32 eventId = 0;
                                    quint32 eventActiveTakeIndex = 0;
                                    double playbackRate = 1.0;
                                    double eventLevel = 1.0;
                                    double eventNormalizeGain = 1.0;
                                    FadeCurve eventFadeInCurve = FadeCurve::Smooth;
                                    FadeCurve eventFadeOutCurve = FadeCurve::Smooth;
                                    bool eventMuted = false;
                                    bool eventLocked = false;
                                    VelocityEnvelope eventVelocity;
                                    QList<QPair<quint64, double>> realVelocityPoints;
                                    QList<Effect> takeEffects;
                                    QList<Effect> eventAudioEffects;
                                    double eventAudioFxGain = 1.0;
                                    double eventAudioFxPitch = 0.0;
                                    QString eventTransitionKind;
                                    SmartZoomData eventSmartZoom;
                                    PanCropData panCropData;
                                    struct VegasParsedTake {
                                        quint64 srcInTicks = 0;
                                        quint32 mid = 0;
                                        bool isActive = false;
                                        QList<Effect> effects;
                                    };
                                    QList<VegasParsedTake> parsedTakes;

                                    while (cpos + 24 <= cend) {
                                        const uint8_t *cptr = bytes + cpos;
                                        const quint64 csize = readU64LE(cptr + 16);
                                        if (csize < 24 || cpos + static_cast<qsizetype>(csize) > cend)
                                            break;

                                        const uint8_t *cpayload = cptr + 24;
                                        const qsizetype cpayloadSize = static_cast<qsizetype>(csize - 24);

                                        if (std::memcmp(cptr, kChunkEventTime, 16) == 0) {
                                            if (cpayloadSize >= 32) {
                                                startTicks = readU64LE(cpayload + 16);
                                                durTicks = readU64LE(cpayload + 24);
                                            }
                                            if (cpayloadSize >= 36) {
                                                eventActiveTakeIndex = readU32LE(cpayload + 32);
                                            }
                                            if (cpayloadSize >= 48) {
                                                const double rate = readDoubleLE(cpayload + 40);
                                                if (!std::isnan(rate) && !std::isinf(rate) && rate >= 0.01 && rate <= 100.0)
                                                    playbackRate = rate;
                                            }
                                            if (cpayloadSize >= 68) {
                                                eventId = readU32LE(cpayload + 64);
                                            }
                                            if (cpayloadSize >= 152) {
                                                fadeInTicks = readU64LE(cpayload + 136);
                                                fadeOutTicks = readU64LE(cpayload + 144);
                                            }
                                            if (cpayloadSize >= 184) {
                                                const float lvl = readFloatLE(cpayload + 108);
                                                if (!std::isnan(lvl) && !std::isinf(lvl) && lvl >= 0.0f && lvl <= 1.0f)
                                                    eventLevel = static_cast<double>(lvl);
                                                const float norm = readFloatLE(cpayload + 112);
                                                if (!std::isnan(norm) && !std::isinf(norm) && norm > 0.01f
                                                    && std::abs(norm - 1.0f) > 1e-4f) {
                                                    eventNormalizeGain = qBound(0.01, static_cast<double>(norm), 16.0);
                                                }
                                                if (const auto ci = mapVegasFadeCurve(readI32LE(cpayload + 116), false))
                                                    eventFadeInCurve = *ci;
                                                if (const auto co = mapVegasFadeCurve(readI32LE(cpayload + 120), true))
                                                    eventFadeOutCurve = *co;
                                            }
                                            if (findUtf16(cpayload, cpayloadSize, "EventMute") >= 0)
                                                eventMuted = true;
                                            if (findUtf16(cpayload, cpayloadSize, "EventLocked") >= 0)
                                                eventLocked = true;
                                            const qsizetype velPos = findUtf16(cpayload, cpayloadSize, "EventVelocity");
                                            if (velPos >= 0) {
                                                const qsizetype vStart = velPos + static_cast<qsizetype>(std::strlen("EventVelocity") * 2) + 2;
                                                if (vStart + 4 <= cpayloadSize) {
                                                    const quint32 count = readU32LE(cpayload + vStart);
                                                    if (count > 0 && count <= 1024
                                                        && vStart + 4 + static_cast<qsizetype>(count) * 16 <= cpayloadSize) {
                                                        QList<VelocityPoint> vPts;
                                                        for (quint32 vi = 0; vi < count; ++vi) {
                                                            const double vp = readDoubleLE(cpayload + vStart + 4 + vi * 16);
                                                            const double vv = readDoubleLE(cpayload + vStart + 4 + vi * 16 + 8);
                                                            if (!std::isnan(vp) && !std::isnan(vv)) {
                                                                VelocityPoint pt;
                                                                pt.pos = qBound(0.0, vp, 1.0);
                                                                pt.velocity = qBound(-1.0, vv, 10.0);
                                                                vPts.append(pt);
                                                            }
                                                        }
                                                        if (!vPts.isEmpty()) {
                                                            eventVelocity.setPoints(vPts);
                                                            eventVelocity.setEnabled(true);
                                                        }
                                                    }
                                                }
                                            }
                                        } else if (std::memcmp(cptr, kChunkEventTake, 16) == 0) {
                                            if (cpayloadSize >= 40) {
                                                srcInTicks = readU64LE(cpayload + 16);
                                                const quint32 takeFlags = readU32LE(cpayload + 32);
                                                mid = readU32LE(cpayload + 36);
                                                parsedTakes.append({srcInTicks, mid, (takeFlags & 0x20u) != 0, {}});
                                            }
                                        } else if ((std::memcmp(cptr, kGuidW64List, 16) == 0 && cpayloadSize >= 16
                                                    && std::memcmp(cpayload, kListEventFx, 16) == 0)
                                                   || std::memcmp(cptr, kListEventFx, 16) == 0) {
                                            qsizetype fpos = (std::memcmp(cptr, kGuidW64List, 16) == 0) ? (cpos + 40) : (cpos + 24);
                                            const qsizetype fend = cpos + static_cast<qsizetype>(csize);
                                            while (fpos + 24 <= fend) {
                                                const uint8_t *fptr = bytes + fpos;
                                                const quint64 fsize = readU64LE(fptr + 16);
                                                if (fsize < 24 || fpos + static_cast<qsizetype>(fsize) > fend)
                                                    break;
                                                const uint8_t *fpayload = fptr + 24;
                                                const qsizetype fpayloadSize = static_cast<qsizetype>(fsize - 24);
                                                const QList<Effect> fx = extractVideoEffects(fpayload, fpayloadSize);
                                                if (!fx.isEmpty()) {
                                                    takeEffects.append(fx);
                                                    if (!parsedTakes.isEmpty())
                                                        parsedTakes.last().effects.append(fx);
                                                }
                                                const SmartZoomData sz = extractSmartZoom(fpayload, fpayloadSize);
                                                if (sz.active)
                                                    eventSmartZoom = sz;
                                                fpos += (fsize + 7) & ~7;
                                            }
                                        } else if ((std::memcmp(cptr, kGuidW64List, 16) == 0 && cpayloadSize >= 16
                                                    && std::memcmp(cpayload, kListEventDirectShowAudioFx, 16) == 0)
                                                   || std::memcmp(cptr, kListEventDirectShowAudioFx, 16) == 0) {
                                            const bool isList = (std::memcmp(cptr, kGuidW64List, 16) == 0);
                                            const qsizetype fxOff = isList ? 40 : 24;
                                            if (csize > static_cast<quint64>(fxOff)) {
                                                const QList<Effect> afx = extractDirectShowAudioGraph(
                                                    cptr + fxOff, static_cast<qsizetype>(csize) - fxOff,
                                                    /*isTrackDefaultChain=*/false, &eventAudioFxGain,
                                                    &eventAudioFxPitch);
                                                eventAudioEffects.append(afx);
                                            }
                                        } else if ((std::memcmp(cptr, kGuidW64List, 16) == 0 && cpayloadSize >= 16
                                                    && std::memcmp(cpayload, kListEventFadeTransition, 16) == 0)
                                                   || std::memcmp(cptr, kChunkEventFadeTransition, 16) == 0) {
                                            const bool isList = (std::memcmp(cptr, kGuidW64List, 16) == 0);
                                            const qsizetype off = isList ? 40 : 24;
                                            if (csize > static_cast<quint64>(off)) {
                                                const QString kind = extractTransitionKindId(
                                                    cptr + off, static_cast<qsizetype>(csize) - off);
                                                if (!kind.isEmpty())
                                                    eventTransitionKind = kind;
                                            }
                                        } else if (std::memcmp(cptr, kChunkEventPanCrop, 16) == 0) {
                                            panCropData = parsePanCropChunk(cpayload, cpayloadSize);
                                        } else if (std::memcmp(cptr, kGuidW64List, 16) == 0 && cpayloadSize >= 16
                                                   && std::memcmp(cpayload, kListRealEventEnvelope, 16) == 0) {
                                            qsizetype envPos = cpos + 40;
                                            const qsizetype envEnd = cpos + static_cast<qsizetype>(csize);
                                            while (envPos + 24 <= envEnd) {
                                                const uint8_t *envPtr = bytes + envPos;
                                                const quint64 envSize = readU64LE(envPtr + 16);
                                                if (envSize < 24 || envPos + static_cast<qsizetype>(envSize) > envEnd)
                                                    break;
                                                if (std::memcmp(envPtr, kChunkRealEnvelopeData, 16) == 0) {
                                                    parseRealEventVelocityChunk(
                                                        envPtr + 24, static_cast<qsizetype>(envSize - 24),
                                                        &realVelocityPoints);
                                                }
                                                envPos += (envSize + 7) & ~7;
                                            }
                                        }
                                        cpos += (csize + 7) & ~7;
                                    }

                                    int activeTakeIdx = 0;
                                    if (!parsedTakes.isEmpty()) {
                                        bool foundActiveFlag = false;
                                        for (int ti = 0; ti < parsedTakes.size(); ++ti) {
                                            if (parsedTakes.at(ti).isActive) {
                                                activeTakeIdx = ti;
                                                foundActiveFlag = true;
                                                break;
                                            }
                                        }
                                        if (!foundActiveFlag && eventActiveTakeIndex < static_cast<quint32>(parsedTakes.size()))
                                            activeTakeIdx = static_cast<int>(eventActiveTakeIndex);
                                        srcInTicks = parsedTakes.at(activeTakeIdx).srcInTicks;
                                        mid = parsedTakes.at(activeTakeIdx).mid;
                                        if (parsedTakes.size() > 1 && !parsedTakes.at(activeTakeIdx).effects.isEmpty())
                                            takeEffects = parsedTakes.at(activeTakeIdx).effects;
                                    }

                                    if (durTicks > 0) {
                                        Clip clip;
                                        clip.id = QUuid::createUuid().toString(QUuid::WithoutBraces);

                                        bool isNested = false;
                                        QString nestedSeqId;
                                        if (mediaPool.contains(mid)) {
                                            const MediaEntry &m = mediaPool[mid];
                                            clip.assetId = m.assetId;
                                            clip.path = m.resolvedPath;
                                            clip.name = QFileInfo(m.resolvedPath).fileName();
                                            if (m.isTextGenerator) {
                                                clip.type = ClipType::Text;
                                                clip.name = m.rawFilename.isEmpty() ? QStringLiteral("Title") : m.rawFilename;
                                                clip.textContent = m.textContent;
                                                clip.textStyle = m.textStyle;
                                                clip.textLayoutMode = TextLayoutMode::AutoHeight;
                                                clip.textPaddingInsideBounds = true;
                                                clip.assetId.clear();
                                                clip.path.clear();
                                                if (m.textScale > 0.01 && std::abs(m.textScale - 1.0) > 0.01) {
                                                    clip.scaleX.setKeyframe(0, m.textScale);
                                                    clip.scaleY.setKeyframe(0, m.textScale);
                                                }
                                            } else if (m.isGenerator) {
                                                clip.type = ClipType::Generator;
                                                clip.name = m.rawFilename.isEmpty() ? QStringLiteral("Generator") : m.rawFilename;
                                                clip.procedural.packageId = m.generatorKindId;
                                                if (const GeneratorKind *kind = generatorKind(m.generatorKindId)) {
                                                    clip.procedural.parameters =
                                                        generatorDefaultParameters(*kind, m.generatorParams);
                                                } else {
                                                    clip.procedural.parameters = m.generatorParams;
                                                }
                                                clip.procedural.seed = int(qHash(clip.id) & 0x7fffffff) % 100000;
                                                clip.assetId.clear();
                                                clip.path.clear();
                                            } else if (m.isNestedProject && !m.sequenceId.isEmpty()) {
                                                isNested = true;
                                                nestedSeqId = m.sequenceId;
                                                clip.name = QFileInfo(m.resolvedPath).completeBaseName();
                                            }
                                            if (clip.assetId.isEmpty()) {
                                                for (const Effect &fx : m.mediaEffects) {
                                                    clip.effects.append(fx);
                                                }
                                            }
                                        } else {
                                            clip.name = QStringLiteral("clip_%1").arg(track.clips.size());
                                        }

                                        for (const Effect &fx : takeEffects) {
                                            clip.effects.append(fx);
                                        }

                                        if (isNested) {
                                            if (trackType == TrackType::Video) {
                                                clip.type = ClipType::Composite;
                                                clip.sequenceId = nestedSeqId;
                                            } else {
                                                clip.type = ClipType::Audio;
                                                clip.sequenceId = nestedSeqId;
                                            }
                                        } else if (clip.type != ClipType::Text && clip.type != ClipType::Shape
                                                   && clip.type != ClipType::Generator) {
                                            if (trackType == TrackType::Video && mediaPool.contains(mid)
                                                && mediaPool[mid].isImage) {
                                                clip.type = ClipType::Image;
                                            } else {
                                                clip.type = (trackType == TrackType::Video) ? ClipType::Video
                                                                                            : ClipType::Audio;
                                            }
                                        }

                                        quint64 effectiveSrcInTicks = srcInTicks;
                                        if (mediaPool.contains(mid)) {
                                            const MediaEntry &me = mediaPool[mid];
                                            if (!me.isTextGenerator && !me.isGenerator && !me.isNestedProject) {
                                                effectiveSrcInTicks += me.subclipStartTicks;
                                                if (me.subclipReversed)
                                                    clip.reverse = true;
                                            }
                                        }

                                        if (!realVelocityPoints.isEmpty() && eventVelocity.isEmpty()) {
                                            QList<VelocityPoint> vPts;
                                            vPts.reserve(realVelocityPoints.size());
                                            for (const auto &pt : realVelocityPoints) {
                                                VelocityPoint vp;
                                                vp.pos = qBound(0.0,
                                                                static_cast<double>(pt.first) / static_cast<double>(durTicks),
                                                                1.0);
                                                vp.velocity = pt.second;
                                                vPts.append(vp);
                                            }
                                            eventVelocity.setPoints(vPts);
                                            eventVelocity.setEnabled(true);
                                        }

                                        // Round 100ns ticks to nearest microsecond from timeline-absolute endpoints so
                                        // abutting VEGAS events never drift by 1 us across truncation boundaries.
                                        const TimeUs startUs = ticksToUs(startTicks);
                                        const TimeUs endUs = ticksToUs(startTicks + durTicks);
                                        const TimeUs timelineDurUs = std::max<TimeUs>(1, endUs - startUs);
                                        const TimeUs srcDurUs = (std::abs(playbackRate - 1.0) > 1e-6)
                                            ? static_cast<TimeUs>(std::llround(static_cast<double>(timelineDurUs) * playbackRate))
                                            : timelineDurUs;
                                        clip.timelineStart = startUs;
                                        clip.timelineDuration = timelineDurUs;
                                        clip.srcIn = ticksToUs(effectiveSrcInTicks);
                                        clip.srcOut = clip.srcIn + srcDurUs;
                                        clip.speed = playbackRate;
                                        clip.fadeInUs = ticksToUs(fadeInTicks);
                                        clip.fadeOutUs = ticksToUs(fadeOutTicks);
                                        clip.fadeInCurve = eventFadeInCurve;
                                        clip.fadeOutCurve = eventFadeOutCurve;
                                        clip.enabled = !eventMuted;
                                        clip.locked = eventLocked;
                                        if (eventVelocity.enabled() && !eventVelocity.isEmpty())
                                            clip.velocityEnvelope = eventVelocity;
                                        if (!eventAudioEffects.isEmpty())
                                            clip.audioEffects.append(eventAudioEffects);
                                        if (std::abs(eventAudioFxGain - 1.0) > 1e-4) {
                                            const double cur = clip.volume.isEmpty() ? 1.0 : clip.volume.evaluateAt(0);
                                            clip.volume.setKeyframe(0, qBound(0.0, cur * eventAudioFxGain, 4.0));
                                        }
                                        if (eventLevel < 0.999) {
                                            if (trackType == TrackType::Video) {
                                                if (clip.opacity.isEmpty())
                                                    clip.opacity.setKeyframe(0, eventLevel);
                                            } else if (trackType == TrackType::Audio) {
                                                const double cur = clip.volume.isEmpty() ? 1.0 : clip.volume.evaluateAt(0);
                                                clip.volume.setKeyframe(0, qBound(0.0, cur * eventLevel, 4.0));
                                            }
                                        }
                                        if (trackType == TrackType::Audio && std::abs(eventNormalizeGain - 1.0) > 1e-4)
                                            clip.normalizeGain = eventNormalizeGain;
                                        if (std::abs(eventAudioFxPitch) > 1e-4)
                                            clip.pitchSemitones = eventAudioFxPitch;

                                        if (trackType == TrackType::Video) {
                                            if ((panCropData.sourceWidth == 0 || panCropData.sourceHeight == 0)
                                                && mediaPool.contains(mid)) {
                                                if (const MediaAsset *a = project.asset(mediaPool[mid].assetId)) {
                                                    panCropData.sourceWidth = a->width > 0 ? a->width : canvasWidth;
                                                    panCropData.sourceHeight = a->height > 0 ? a->height : canvasHeight;
                                                }
                                            }
                                            applyPanCropToClip(clip, panCropData, canvasWidth, canvasHeight);
                                            if (eventSmartZoom.active) {
                                                auto scaleTrack = [&](KeyframeTrack<double> &kt, double factor) {
                                                    if (kt.isEmpty()) {
                                                        kt.setKeyframe(0, factor);
                                                    } else {
                                                        const auto keys = kt.keyframes();
                                                        for (auto it = keys.constBegin(); it != keys.constEnd(); ++it)
                                                            kt.setKeyframe(it.key(), it.value().value * factor);
                                                    }
                                                };
                                                auto offsetTrack = [&](KeyframeTrack<double> &kt, double delta) {
                                                    if (std::abs(delta) < 1e-4)
                                                        return;
                                                    if (kt.isEmpty()) {
                                                        kt.setKeyframe(0, delta);
                                                    } else {
                                                        const auto keys = kt.keyframes();
                                                        for (auto it = keys.constBegin(); it != keys.constEnd(); ++it)
                                                            kt.setKeyframe(it.key(), it.value().value + delta);
                                                    }
                                                };
                                                scaleTrack(clip.scaleX, eventSmartZoom.zoom);
                                                scaleTrack(clip.scaleY, eventSmartZoom.zoom);
                                                const double dx = (0.5 - eventSmartZoom.centerX) * canvasWidth * (eventSmartZoom.zoom - 1.0);
                                                const double dy = (eventSmartZoom.centerY - 0.5) * canvasHeight * (eventSmartZoom.zoom - 1.0);
                                                offsetTrack(clip.positionX, dx);
                                                offsetTrack(clip.positionY, dy);
                                            }
                                        }

                                        if (parsedTakes.size() > 1) {
                                            for (int ti = 0; ti < parsedTakes.size(); ++ti) {
                                                const VegasParsedTake &pt = parsedTakes.at(ti);
                                                ClipTake take;
                                                take.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                                                if (mediaPool.contains(pt.mid)) {
                                                    const MediaEntry &m = mediaPool[pt.mid];
                                                    take.assetId = m.assetId;
                                                    take.path = m.resolvedPath;
                                                    take.name = m.rawFilename.isEmpty() ? QFileInfo(m.resolvedPath).fileName() : m.rawFilename;
                                                } else {
                                                    take.name = QStringLiteral("Take %1").arg(ti + 1);
                                                }
                                                take.srcIn = static_cast<TimeUs>(pt.srcInTicks / 10);
                                                take.srcOut = take.srcIn + srcDurUs;
                                                take.effects = pt.effects;
                                                clip.takes.append(take);
                                            }
                                            clip.activeTakeIndex = activeTakeIdx;
                                        }

                                        track.clips.append(clip);
                                        if (!eventTransitionKind.isEmpty())
                                            clipTransitionKinds.insert(clip.id, eventTransitionKind);
                                        if (eventId > 0) {
                                            eventIdToClipLoc.insert(eventId, qMakePair(project.tracks().size(), track.clips.size() - 1));
                                        }
                                    }
                                }
                                epos += (esize + 7) & ~7;
                            }
                        } else if (evsize >= 40 && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                                   && std::memcmp(bytes + evpos + 24, kListAudioTrack, 16) == 0) {
                            qsizetype apos = evpos + 40;
                            const qsizetype aend = evpos + static_cast<qsizetype>(evsize);
                            while (apos + 24 <= aend) {
                                const uint8_t *aptr = bytes + apos;
                                const quint64 asize = readU64LE(aptr + 16);
                                if (asize < 24 || apos + static_cast<qsizetype>(asize) > aend)
                                    break;

                                if (std::memcmp(aptr, kChunkAudioTrackProps, 16) == 0) {
                                    const uint8_t *apayload = aptr + 24;
                                    const qsizetype apayloadSize = static_cast<qsizetype>(asize - 24);
                                    if (apayloadSize >= 16) {
                                        const float vol = readFloatLE(apayload + 12);
                                        if (!std::isnan(vol) && !std::isinf(vol) && vol >= 0.0f)
                                            track.volume = static_cast<double>(vol);
                                    }
                                    if (apayloadSize >= 20) {
                                        float pan = readFloatLE(apayload + 16);
                                        if (pan == 0.0f && apayloadSize >= 24)
                                            pan = readFloatLE(apayload + 20);
                                        if (!std::isnan(pan) && !std::isinf(pan))
                                            track.pan = qBound(-1.0, static_cast<double>(pan), 1.0);
                                    }
                                } else if (std::memcmp(aptr, kChunkTrackEnvelope, 16) == 0) {
                                    parseTrackEnvelopeChunk(aptr + 24, static_cast<qsizetype>(asize - 24), track);
                                } else if (std::memcmp(aptr, kGuidW64List, 16) == 0 && asize >= 40
                                           && std::memcmp(aptr + 24, kListTrackDirectShowAudioFx, 16) == 0) {
                                    double trackGain = 1.0;
                                    const QList<Effect> afx = extractDirectShowAudioGraph(
                                        aptr + 40, static_cast<qsizetype>(asize - 40),
                                        /*isTrackDefaultChain=*/true, &trackGain);
                                    for (const Effect &e : afx)
                                        track.audioEffects.append(e);
                                    if (std::abs(trackGain - 1.0) > 1e-4)
                                        track.volume = qBound(0.0, track.volume * trackGain, 4.0);
                                } else if ((std::memcmp(aptr, kGuidW64List, 16) == 0 && asize >= 40
                                            && (std::memcmp(aptr + 24, kListTrackAudioFx, 16) == 0
                                                || std::memcmp(aptr + 24, kListEventFx, 16) == 0))
                                           || std::memcmp(aptr, kChunkEventEffect, 16) == 0) {
                                    const QList<Effect> afx = extractAudioEffects(aptr + 24, static_cast<qsizetype>(asize - 24));
                                    for (const Effect &e : afx)
                                        track.audioEffects.append(e);
                                }
                                apos += (asize + 7) & ~7;
                            }
                        } else if (std::memcmp(bytes + evpos, kChunkAudioTrackProps, 16) == 0) {
                            const uint8_t *apayload = bytes + evpos + 24;
                            const qsizetype apayloadSize = static_cast<qsizetype>(evsize - 24);
                            if (apayloadSize >= 16) {
                                const float vol = readFloatLE(apayload + 12);
                                if (!std::isnan(vol) && !std::isinf(vol) && vol >= 0.0f)
                                    track.volume = static_cast<double>(vol);
                            }
                            if (apayloadSize >= 20) {
                                float pan = readFloatLE(apayload + 16);
                                if (pan == 0.0f && apayloadSize >= 24)
                                    pan = readFloatLE(apayload + 20);
                                if (!std::isnan(pan) && !std::isinf(pan))
                                    track.pan = qBound(-1.0, static_cast<double>(pan), 1.0);
                            }
                        } else if (evsize >= 40 && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                                   && std::memcmp(bytes + evpos + 24, kListTrackEnvelopes, 16) == 0) {
                            qsizetype envPos = evpos + 40;
                            const qsizetype envEnd = evpos + static_cast<qsizetype>(evsize);
                            while (envPos + 24 <= envEnd) {
                                const uint8_t *envPtr = bytes + envPos;
                                const quint64 envSize = readU64LE(envPtr + 16);
                                if (envSize < 24 || envPos + static_cast<qsizetype>(envSize) > envEnd)
                                    break;
                                if (std::memcmp(envPtr, kChunkTrackEnvelope, 16) == 0) {
                                    parseTrackEnvelopeChunk(envPtr + 24, static_cast<qsizetype>(envSize - 24), track);
                                }
                                envPos += (envSize + 7) & ~7;
                            }
                        } else if (std::memcmp(bytes + evpos, kChunkTrackEnvelope, 16) == 0) {
                            parseTrackEnvelopeChunk(bytes + evpos + 24, static_cast<qsizetype>(evsize - 24), track);
                        } else if (evsize >= 40 && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                                   && std::memcmp(bytes + evpos + 24, kListRealTrackEnvelope, 16) == 0) {
                            qsizetype envPos = evpos + 40;
                            const qsizetype envEnd = evpos + static_cast<qsizetype>(evsize);
                            while (envPos + 24 <= envEnd) {
                                const uint8_t *envPtr = bytes + envPos;
                                const quint64 envSize = readU64LE(envPtr + 16);
                                if (envSize < 24 || envPos + static_cast<qsizetype>(envSize) > envEnd)
                                    break;
                                if (std::memcmp(envPtr, kChunkRealEnvelopeData, 16) == 0) {
                                    parseRealTrackEnvelopeChunk(envPtr + 24, static_cast<qsizetype>(envSize - 24), track);
                                }
                                envPos += (envSize + 7) & ~7;
                            }
                        } else if ((evsize >= 40 && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                                    && std::memcmp(bytes + evpos + 24, kListTrackDirectShowAudioFx, 16) == 0)
                                   || std::memcmp(bytes + evpos, kListTrackDirectShowAudioFx, 16) == 0) {
                            const bool isList = (std::memcmp(bytes + evpos, kGuidW64List, 16) == 0);
                            const qsizetype fxOff = isList ? 40 : 24;
                            if (evsize > static_cast<quint64>(fxOff) && trackType == TrackType::Audio) {
                                double trackGain = 1.0;
                                const QList<Effect> afx = extractDirectShowAudioGraph(
                                    bytes + evpos + fxOff, static_cast<qsizetype>(evsize) - fxOff,
                                    /*isTrackDefaultChain=*/true, &trackGain);
                                for (const Effect &e : afx)
                                    track.audioEffects.append(e);
                                if (std::abs(trackGain - 1.0) > 1e-4)
                                    track.volume = qBound(0.0, track.volume * trackGain, 4.0);
                            }
                        } else if (trackType == TrackType::Video && evsize >= 40
                                   && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                                   && std::memcmp(bytes + evpos + 24, kListTrackAudioFx, 16) == 0) {
                            qsizetype subPos = evpos + 40;
                            const qsizetype subEnd = evpos + static_cast<qsizetype>(evsize);
                            while (subPos + 24 <= subEnd) {
                                const uint8_t *subPtr = bytes + subPos;
                                const quint64 subSize = readU64LE(subPtr + 16);
                                if (subSize < 24 || subPos + static_cast<qsizetype>(subSize) > subEnd)
                                    break;
                                const qsizetype subPayloadSize = static_cast<qsizetype>(subSize - 24);
                                if (std::memcmp(subPtr, kChunkVideoTrackProps, 16) == 0) {
                                    parseVideoTrackPropsChunk(subPtr + 24, subPayloadSize, track, report);
                                } else if (subPayloadSize > 0) {
                                    for (const Effect &e : extractVideoEffects(subPtr + 24, subPayloadSize))
                                        track.effects.append(e);
                                }
                                subPos += (subSize + 7) & ~7;
                            }
                        } else if (trackType == TrackType::Video
                                   && std::memcmp(bytes + evpos, kChunkVideoTrackProps, 16) == 0) {
                            parseVideoTrackPropsChunk(bytes + evpos + 24, static_cast<qsizetype>(evsize - 24),
                                                      track, report);
                        } else if ((evsize >= 40 && std::memcmp(bytes + evpos, kGuidW64List, 16) == 0
                                    && (std::memcmp(bytes + evpos + 24, kListTrackAudioFx, 16) == 0
                                        || std::memcmp(bytes + evpos + 24, kListEventFx, 16) == 0
                                        || std::memcmp(bytes + evpos + 24, kListTrackVideoFx, 16) == 0))
                                   || std::memcmp(bytes + evpos, kListEventFx, 16) == 0
                                   || std::memcmp(bytes + evpos, kListTrackVideoFx, 16) == 0
                                   || std::memcmp(bytes + evpos, kChunkEventEffect, 16) == 0) {
                            const bool isList = (std::memcmp(bytes + evpos, kGuidW64List, 16) == 0);
                            const qsizetype fxOff = isList ? 40 : 24;
                            const uint8_t *fxPayload = bytes + evpos + fxOff;
                            const qsizetype fxPayloadSize = static_cast<qsizetype>(evsize) - fxOff;
                            if (fxPayloadSize > 0) {
                                if (trackType == TrackType::Audio) {
                                    for (const Effect &e : extractAudioEffects(fxPayload, fxPayloadSize))
                                        track.audioEffects.append(e);
                                } else {
                                    for (const Effect &e : extractVideoEffects(fxPayload, fxPayloadSize))
                                        track.effects.append(e);
                                }
                            }
                        }
                        evpos += (evsize + 7) & ~7;
                    }

                    detectTransitionsForTrack(track, clipTransitionKinds);

                    if (!track.clips.isEmpty()) {
                        bool allText = true;
                        for (const auto &c : track.clips) {
                            if (c.type != ClipType::Text) {
                                allText = false;
                                break;
                            }
                        }
                        if (allText)
                            track.type = TrackType::Text;
                    }

                    project.tracks().append(track);
                }
                tpos += (tsize + 7) & ~7;
            }
            break;
        }
        pos += (chunkSize + 7) & ~7;
    }

    if (project.tracks().isEmpty()) {
        return std::unexpected(QObject::tr("No timeline tracks found in the VEGAS Pro project"));
    }

    // Link clips via native VEGAS event groups (kTypeEventGroupList)
    for (const QList<quint32> &group : eventGroups) {
        if (group.size() < 2)
            continue;

        int matchedCount = 0;
        for (quint32 evId : group) {
            if (eventIdToClipLoc.contains(evId))
                ++matchedCount;
        }
        if (matchedCount < 2)
            continue;

        QString commonLinkId;
        bool hasVideo = false;
        bool hasAudio = false;

        for (quint32 evId : group) {
            if (!eventIdToClipLoc.contains(evId))
                continue;
            const auto loc = eventIdToClipLoc.value(evId);
            if (loc.first < project.tracks().size() && loc.second < project.tracks()[loc.first].clips.size()) {
                const Clip &c = project.tracks()[loc.first].clips[loc.second];
                if (!c.linkId.isEmpty()) {
                    commonLinkId = c.linkId;
                    break;
                }
            }
        }

        if (commonLinkId.isEmpty()) {
            commonLinkId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }

        for (quint32 evId : group) {
            if (!eventIdToClipLoc.contains(evId))
                continue;
            const auto loc = eventIdToClipLoc.value(evId);
            if (loc.first < project.tracks().size() && loc.second < project.tracks()[loc.first].clips.size()) {
                Clip &c = project.tracks()[loc.first].clips[loc.second];
                c.linkId = commonLinkId;
                if (project.tracks()[loc.first].type == TrackType::Video)
                    hasVideo = true;
                else if (project.tracks()[loc.first].type == TrackType::Audio)
                    hasAudio = true;
            }
        }

        if (hasVideo && hasAudio) {
            for (quint32 evId : group) {
                if (!eventIdToClipLoc.contains(evId))
                    continue;
                const auto loc = eventIdToClipLoc.value(evId);
                if (loc.first < project.tracks().size() && loc.second < project.tracks()[loc.first].clips.size()) {
                    if (project.tracks()[loc.first].type == TrackType::Video) {
                        project.tracks()[loc.first].clips[loc.second].suppressEmbeddedAudio = true;
                    }
                }
            }
        }
    }

    // Fallback: Symmetrically link companion video and audio clips sharing the same asset and timeline span
    for (Track &vTrack : project.tracks()) {
        if (vTrack.type != TrackType::Video)
            continue;
        for (Clip &vClip : vTrack.clips) {
            if (!vClip.linkId.isEmpty() || vClip.assetId.isEmpty())
                continue;
            for (Track &aTrack : project.tracks()) {
                if (aTrack.type != TrackType::Audio)
                    continue;
                for (Clip &aClip : aTrack.clips) {
                    if (!aClip.linkId.isEmpty() || aClip.assetId != vClip.assetId)
                        continue;
                    if (qAbs(aClip.timelineStart - vClip.timelineStart) <= 1000 &&
                        qAbs(aClip.timelineDuration - vClip.timelineDuration) <= 1000) {
                        const QString commonLinkId = QUuid::createUuid().toString(QUuid::WithoutBraces);
                        vClip.linkId = commonLinkId;
                        aClip.linkId = commonLinkId;
                        if (vClip.type == ClipType::Composite)
                            vClip.suppressEmbeddedAudio = true;
                        break;
                    }
                }
                if (!vClip.linkId.isEmpty())
                    break;
            }
        }
    }

    // 4. Parse Timeline Markers and Regions (kTypeMarkerList and kGuidMarker)
    if (depth == 0) {
        qsizetype markerListStart = -1;
        qsizetype markerListEnd = -1;

        qsizetype lpos = 40;
        while (lpos + 24 <= totalSize) {
            const uint8_t *lptr = bytes + lpos;
            const quint64 chunkSize = readU64LE(lptr + 16);
            if (chunkSize < 24 || lpos + static_cast<qsizetype>(chunkSize) > totalSize)
                break;

            if (std::memcmp(lptr, kGuidW64List, 16) == 0 && lpos + 40 <= totalSize
                && std::memcmp(lptr + 24, kTypeMarkerList, 16) == 0) {
                markerListStart = lpos + 40;
                markerListEnd = lpos + static_cast<qsizetype>(chunkSize);
                break;
            }
            lpos += (chunkSize + 7) & ~7;
        }

        qsizetype scanPos = 40;
        while (scanPos + 16 <= totalSize) {
            const void *found = std::memchr(bytes + scanPos, kGuidMarker[0], static_cast<std::size_t>(totalSize - scanPos));
            if (!found)
                break;
            const qsizetype idx = static_cast<const uint8_t *>(found) - bytes;
            if (idx + 16 > totalSize)
                break;

            if (std::memcmp(bytes + idx, kGuidMarker, 16) == 0) {
                const bool inMarkerList = (markerListStart >= 0 && idx >= markerListStart && idx < markerListEnd);
                auto optMarker = parseMarkerPayload(bytes + idx + 16, totalSize - (idx + 16));
                if (optMarker.has_value()) {
                    const ParsedMarker &m = *optMarker;
                    const bool isTempo = m.name.startsWith(QLatin1String("Tempo: "));
                    if (!isTempo && (inMarkerList || !m.name.isEmpty())) {
                        if (m.isRegion) {
                            const QString baseLabel = m.name.isEmpty()
                                ? QStringLiteral("Region %1").arg(m.id)
                                : m.name;
                            Bookmark bmIn;
                            bmIn.timeUs = m.posUs;
                            bmIn.label = baseLabel;
                            project.bookmarks().append(bmIn);

                            if (m.durUs > 0) {
                                Bookmark bmOut;
                                bmOut.timeUs = m.posUs + m.durUs;
                                bmOut.label = QStringLiteral("%1 (Out)").arg(baseLabel);
                                project.bookmarks().append(bmOut);

                                Region region;
                                region.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                                region.startUs = m.posUs;
                                region.endUs = m.posUs + m.durUs;
                                region.label = baseLabel;
                                project.regions().append(region);
                            }
                        } else {
                            Bookmark bm;
                            bm.timeUs = m.posUs;
                            bm.label = m.name.isEmpty()
                                ? QStringLiteral("Marker %1").arg(m.id)
                                : m.name;
                            project.bookmarks().append(bm);
                        }
                    }
                }
            }
            scanPos = idx + 1;
        }

        if (!project.bookmarks().isEmpty()) {
            QList<Bookmark> uniqueBookmarks;
            for (const Bookmark &bm : project.bookmarks()) {
                bool exists = false;
                for (const Bookmark &u : uniqueBookmarks) {
                    if (u.timeUs == bm.timeUs && u.label == bm.label) {
                        exists = true;
                        break;
                    }
                }
                if (!exists)
                    uniqueBookmarks.append(bm);
            }
            std::sort(uniqueBookmarks.begin(), uniqueBookmarks.end(),
                      [](const Bookmark &a, const Bookmark &b) {
                          if (a.timeUs != b.timeUs)
                              return a.timeUs < b.timeUs;
                          return a.label < b.label;
                      });
            project.bookmarks() = std::move(uniqueBookmarks);
        }

        if (!project.regions().isEmpty()) {
            QList<Region> uniqueRegions;
            for (const Region &r : project.regions()) {
                bool exists = false;
                for (const Region &u : uniqueRegions) {
                    if (u.startUs == r.startUs && u.endUs == r.endUs && u.label == r.label) {
                        exists = true;
                        break;
                    }
                }
                if (!exists)
                    uniqueRegions.append(r);
            }
            std::stable_sort(uniqueRegions.begin(), uniqueRegions.end(),
                             [](const Region &a, const Region &b) {
                                 if (a.startUs != b.startUs)
                                     return a.startUs < b.startUs;
                                 return a.label < b.label;
                             });
            project.regions() = std::move(uniqueRegions);
        }

        for (const QString &seqId : project.sequenceIds()) {
            if (!project.openSequenceTabs().contains(seqId))
                project.openSequenceTabs().append(seqId);
        }
    }

    // 5. Parse Audio Master Bus & Sub-Buses (kTypeAudioBusList e42b0d22...)
    {
        auto extractBusName = [](const uint8_t *payload, qsizetype payloadSize) -> QString {
            const qsizetype egPos = findUtf16(payload, payloadSize, "Empty Graph");
            const qsizetype limit = (egPos >= 0) ? egPos : payloadSize;
            QStringList candidates;
            QString current;
            for (qsizetype i = 0; i + 1 < limit; i += 2) {
                const char16_t ch = static_cast<char16_t>(payload[i] | (payload[i + 1] << 8));
                if (ch >= 0x20 && ch <= 0x7e) {
                    current.append(QChar(ch));
                } else {
                    if (current.size() >= 2)
                        candidates.append(current.trimmed());
                    current.clear();
                }
            }
            if (current.size() >= 2)
                candidates.append(current.trimmed());

            for (const QString &c : candidates) {
                if (c == QLatin1String("Master") || c == QLatin1String("Preview"))
                    return c;
            }
            for (qsizetype i = candidates.size() - 1; i >= 0; --i) {
                const QString &c = candidates.at(i);
                if (c.contains(QLatin1String("Sound Mapper"), Qt::CaseInsensitive)
                    || c.contains(QLatin1String("Surround Mapper"), Qt::CaseInsensitive)
                    || c == QLatin1String("Left/Right Front")
                    || c == QLatin1String("Stereo")
                    || c == QLatin1String("Surround")) {
                    continue;
                }
                return c;
            }
            return {};
        };

        qsizetype pos = 40;
        while (pos + 40 <= totalSize) {
            const uint8_t *ptr = bytes + pos;
            const quint64 size = readU64LE(ptr + 16);
            if (size < 24 || pos + static_cast<qsizetype>(size) > totalSize)
                break;
            if (std::memcmp(ptr, kGuidW64List, 16) == 0
                && std::memcmp(ptr + 24, kTypeAudioBusList, 16) == 0) {
                qsizetype bpos = pos + 40;
                const qsizetype bend = pos + static_cast<qsizetype>(size);
                while (bpos + 24 <= bend) {
                    const uint8_t *bptr = bytes + bpos;
                    const quint64 bsize = readU64LE(bptr + 16);
                    if (bsize < 24 || bpos + static_cast<qsizetype>(bsize) > bend)
                        break;
                    if (std::memcmp(bptr, kChunkAudioBus, 16) == 0) {
                        const uint8_t *bpayload = bptr + 24;
                        const qsizetype bpayloadSize = static_cast<qsizetype>(bsize - 24);
                        const QString busName = extractBusName(bpayload, bpayloadSize);
                        if (busName != QLatin1String("Preview")) {
                            const QList<Effect> busFx = extractDirectShowAudioGraph(
                                bpayload, bpayloadSize, /*isTrackDefaultChain=*/false);
                            if (busName == QLatin1String("Master")) {
                                for (const Effect &fx : busFx)
                                    project.masterAudioEffects().append(fx);
                            } else if (!busName.isEmpty()) {
                                AudioBus bus;
                                bus.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                                bus.name = busName;
                                bus.audioEffects = busFx;
                                project.audioBuses().append(bus);
                            }
                        }
                    }
                    bpos += (bsize + 7) & ~7;
                }
            }
            pos += (size + 7) & ~7;
        }
    }

    // 6. Parse Media Pool Bins / Folders (kTypeBinRoot 135c58aa... / kTypeBinNode 31af8cca...)
    {
        std::function<void(qsizetype, qsizetype, const QString &)> parseBinTree =
            [&](qsizetype start, qsizetype end, const QString &parentFolderId) {
                QString currentFolderId = parentFolderId;
                qsizetype p = start;
                while (p + 24 <= end) {
                    const uint8_t *ptr = bytes + p;
                    const quint64 size = readU64LE(ptr + 16);
                    if (size < 24 || p + static_cast<qsizetype>(size) > end)
                        break;
                    const qsizetype pend = p + static_cast<qsizetype>(size);

                    if (std::memcmp(ptr, kGuidW64List, 16) == 0 && size >= 40) {
                        const uint8_t *ltype = ptr + 24;
                        if (std::memcmp(ltype, kTypeBinRoot, 16) == 0) {
                            parseBinTree(p + 40, pend, parentFolderId);
                        } else if (std::memcmp(ltype, kTypeBinNode, 16) == 0) {
                            QString nodeFolderId = parentFolderId;
                            // First pass: inspect kChunkBinNodeData (32af8cca...) to create folder or assign asset
                            qsizetype c = p + 40;
                            while (c + 24 <= pend) {
                                const uint8_t *cptr = bytes + c;
                                const quint64 csize = readU64LE(cptr + 16);
                                if (csize < 24 || c + static_cast<qsizetype>(csize) > pend)
                                    break;
                                if (std::memcmp(cptr, kChunkBinNodeData, 16) == 0 && csize >= 48) {
                                    const uint8_t *dp = cptr + 24;
                                    const qsizetype dsize = static_cast<qsizetype>(csize - 24);
                                    const quint32 hdrSize = readU32LE(dp);
                                    const quint32 nameBytes = readU32LE(dp + 4);
                                    const quint32 mid = readU32LE(dp + 12);
                                    const quint32 nodeType = readU32LE(dp + 20);
                                    if (nodeType == 1 && nameBytes >= 2 && hdrSize < static_cast<quint32>(dsize)
                                        && static_cast<qsizetype>(hdrSize) + static_cast<qsizetype>(nameBytes) <= dsize) {
                                        QString folderName = QString::fromUtf16(
                                            reinterpret_cast<const char16_t *>(dp + hdrSize),
                                            static_cast<qsizetype>(nameBytes / 2));
                                        while (folderName.endsWith(QChar(u'\0')))
                                            folderName.chop(1);
                                        folderName = folderName.trimmed();
                                        if (!folderName.isEmpty()) {
                                            BinFolder folder;
                                            folder.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                                            folder.name = folderName;
                                            folder.parentId = parentFolderId;
                                            project.addBinFolder(folder);
                                            nodeFolderId = folder.id;
                                        }
                                    } else if (nodeType == 2 && !parentFolderId.isEmpty() && mediaPool.contains(mid)) {
                                        if (MediaAsset *asset = project.asset(mediaPool[mid].assetId)) {
                                            if (asset->folderId.isEmpty())
                                                asset->folderId = parentFolderId;
                                        }
                                    }
                                }
                                c += (csize + 7) & ~7;
                            }
                            // Second pass: recurse into nested bin nodes / roots
                            parseBinTree(p + 40, pend, nodeFolderId);
                        }
                    }
                    p += (size + 7) & ~7;
                }
            };
        parseBinTree(40, totalSize, QString());
    }

    if (report) {
        for (const QString &plugin : collectUnmappedPluginsFromData(data)) {
            if (plugin.contains(QLatin1String("Stabilize"), Qt::CaseInsensitive)) {
                report->add(drift::interchange::InterchangeIssue::Severity::Degraded,
                            QStringLiteral("stabilize"),
                            QStringLiteral("VEGAS Stabilize was detected; run Stabilization in the Inspector to re-stabilize affected clips."),
                            plugin);
            } else if (plugin.contains(QLatin1String("colormatch"), Qt::CaseInsensitive)) {
                report->add(drift::interchange::InterchangeIssue::Severity::Dropped,
                            QStringLiteral("effect"),
                            QStringLiteral("VEGAS Color Match uses histogram image transfer and has no automatic equivalent."),
                            plugin);
            } else {
                report->add(drift::interchange::InterchangeIssue::Severity::Dropped,
                            QStringLiteral("effect"),
                            QStringLiteral("This VEGAS plugin is not supported and was dropped."),
                            plugin);
            }
        }
    }

    project.ensureTrackIds();
    return project;
}

QStringList collectUnmappedPluginsFromData(const QByteArray &data)
{
    if (data.isEmpty())
        return {};

    static const QSet<QString> kHandledOfxSuffixes = {
        QStringLiteral("levels"),
        QStringLiteral("colorcorrector"),
        QStringLiteral("colorcorrectorsecondary"),
        QStringLiteral("sharpen"),
        QStringLiteral("unsharpmask"),
        QStringLiteral("vignette"),
        QStringLiteral("colorbalance"),
        QStringLiteral("smart_zoom"),
        QStringLiteral("chromakeyer"),
        QStringLiteral("invert"),
        QStringLiteral("starburstvelvetmatter"),
        QStringLiteral("titlesandtext"),
        QStringLiteral("protypetitler"),
        QStringLiteral("legacytext"),
        QStringLiteral("solidcolor"),
        QStringLiteral("creditroll"),
        QStringLiteral("timecode"),
        QStringLiteral("testpattern"),
        QStringLiteral("colorbars"),
        QStringLiteral("smptebars"),
        QStringLiteral("colorgradient"),
        QStringLiteral("noisetexture"),
        QStringLiteral("checkerboard"),
        QStringLiteral("flash"),
        QStringLiteral("linearwipe"),
        QStringLiteral("push"),
        QStringLiteral("slide"),
        QStringLiteral("barndoor"),
        QStringLiteral("venetianblinds"),
        QStringLiteral("zoom"),
        QStringLiteral("iris"),
        QStringLiteral("clockwipe"),
        QStringLiteral("gradientwipe"),
        QStringLiteral("dip"),
        QStringLiteral("fadetocolor"),
        QStringLiteral("dissolve"),
        QStringLiteral("crosseffect"),
    };

    QMap<QString, int> counts;
    const uint8_t *bytes = reinterpret_cast<const uint8_t *>(data.constData());
    const qsizetype totalSize = data.size();

    // 1. Scan UTF-16LE {Svfx:...} OFX plugin strings
    qsizetype pos = 0;
    while ((pos = findUtf16(bytes, totalSize, "{Svfx:", pos)) >= 0) {
        const qsizetype start = pos + 12; // after "{Svfx:"
        qsizetype end = start;
        while (end + 1 < totalSize && (end - start) < 320) {
            const char16_t ch = static_cast<char16_t>(bytes[end] | (bytes[end + 1] << 8));
            if (ch == u'}' || ch == u'\0')
                break;
            end += 2;
        }
        if (end > start && end + 1 < totalSize) {
            const QString fullId = QString::fromUtf16(reinterpret_cast<const char16_t *>(bytes + start),
                                                      static_cast<qsizetype>((end - start) / 2)).trimmed();
            const qsizetype colon = fullId.lastIndexOf(QLatin1Char(':'));
            const QString suffix = (colon >= 0 ? fullId.mid(colon + 1) : fullId).trimmed();
            if (!suffix.isEmpty() && !kHandledOfxSuffixes.contains(suffix.toLower())) {
                QString display = fullId;
                if (display.startsWith(QLatin1String("com.sonycreativesoftware:"), Qt::CaseInsensitive))
                    display = display.mid(25);
                else if (display.startsWith(QLatin1String("com.vegascreativesoftware:"), Qt::CaseInsensitive))
                    display = display.mid(26);
                counts[display] += 1;
            }
        }
        pos = end + 2;
    }

    // 2. Scan VST3 / VST audio plugins: "(VST3, 64 Bit)" or "(VST, 64 Bit)"
    for (const char *vstTag : {"(VST3, 64 Bit)", "(VST, 64 Bit)"}) {
        qsizetype vpos = 0;
        while ((vpos = findUtf16(bytes, totalSize, vstTag, vpos)) >= 0) {
            // Walk backwards past NUL/size fields to find the preceding UTF-16LE plugin name
            qsizetype scan = std::max<qsizetype>(0, vpos - 160);
            QString bestName;
            for (qsizetype p = vpos - 4; p >= scan; p -= 2) {
                const char16_t ch = static_cast<char16_t>(bytes[p] | (bytes[p + 1] << 8));
                if (ch == u'\0' && !bestName.isEmpty()) {
                    if (bestName.size() >= 3)
                        break;
                    bestName.clear();
                } else if (ch >= 0x20 && ch <= 0x7e) {
                    bestName.prepend(QChar(ch));
                } else if (!bestName.isEmpty()) {
                    break;
                }
            }
            const QString trimmed = bestName.trimmed();
            if (trimmed.size() >= 3 && !trimmed.contains(QLatin1String("Empty Graph")))
                counts[trimmed + QStringLiteral(" (VST)")] += 1;
            vpos += 28;
        }
    }

    QStringList out;
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        if (out.size() >= 40)
            break;
        out.append(it.value() > 1
                       ? QStringLiteral("%1 (%2×)").arg(it.key()).arg(it.value())
                       : it.key());
    }
    return out;
}

QStringList collectUnmappedPlugins(const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return collectUnmappedPluginsFromData(file.readAll());
}

} // namespace drift::vegas
