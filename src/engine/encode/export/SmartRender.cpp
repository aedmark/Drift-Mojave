#include "engine/encode/export/SmartRender.h"

#include "core/project/Project.h"
#include "engine/decode/probe/GopIndex.h"
#include "engine/decode/probe/MediaProbe.h"
#include "engine/encode/export/Exporter.h"

#include <QFileInfo>
#include <QHash>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/mathematics.h>
#include <libavutil/pixfmt.h>
}

namespace drift {

namespace {

QString avErrorText(int rc)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(rc, buf, sizeof(buf));
    return QString::fromLocal8Bit(buf);
}

bool keyTrackIsConstant(const KeyframeTrack<double> &kt, double expected)
{
    if (kt.isEmpty())
        return true;
    if (kt.keyframes().size() > 1)
        return false;
    return qAbs(kt.keyframes().constBegin()->value - expected) < 1e-4;
}

bool clipVisualUnmodified(const Clip &clip, int projectWidth, int projectHeight)
{
    if (!clip.enabled || clip.type != ClipType::Video)
        return false;
    if (clip.path.isEmpty() || !QFileInfo::exists(clip.path))
        return false;
    if (clip.blendMode != BlendMode::Normal)
        return false;
    if (!clip.effects.isEmpty())
        return false;
    if (clip.flipH || clip.flipV || clip.layer3d || clip.reverse || clip.loops())
        return false;
    if (clip.hasSpeedCurve() || clip.velocityEnvelope.enabled() || !qFuzzyCompare(clip.speed, 1.0))
        return false;
    if (clip.fadeInUs > 0 || clip.fadeOutUs > 0)
        return false;
    if (clip.sourceFrame != QRectF(0, 0, 1, 1) || !qFuzzyIsNull(clip.sourceFrameAngle)
        || clip.rotationCorrection != 0)
        return false;

    if (!keyTrackIsConstant(clip.opacity, 1.0)
        || !keyTrackIsConstant(clip.scaleX, 1.0)
        || !keyTrackIsConstant(clip.scaleY, 1.0)
        || !keyTrackIsConstant(clip.rotation, 0.0)
        || !keyTrackIsConstant(clip.positionX, projectWidth * 0.5)
        || !keyTrackIsConstant(clip.positionY, projectHeight * 0.5)) {
        return false;
    }
    return true;
}

struct ProbedVideoProps {
    bool ok = false;
    int streamIndex = -1;
    AVCodecID codecId = AV_CODEC_ID_NONE;
    int width = 0;
    int height = 0;
    AVPixelFormat pixFmt = AV_PIX_FMT_NONE;
    int colorPrimaries = AVCOL_PRI_UNSPECIFIED;
    int colorTrc = AVCOL_TRC_UNSPECIFIED;
    int colorSpace = AVCOL_SPC_UNSPECIFIED;
    int colorRange = AVCOL_RANGE_UNSPECIFIED;
    int sarNum = 0;
    int sarDen = 1;
    int profile = AV_PROFILE_UNKNOWN;
    int videoDelay = 0;
};

ProbedVideoProps probeVideoProps(const QString &path)
{
    ProbedVideoProps props;
    if (path.isEmpty() || !QFileInfo::exists(path))
        return props;
    AVFormatContext *fmt = nullptr;
    if (openMediaInput(&fmt, path) < 0 || !fmt)
        return props;
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        return props;
    }
    const int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (idx >= 0 && fmt->streams[idx] && fmt->streams[idx]->codecpar) {
        const AVStream *st = fmt->streams[idx];
        const AVCodecParameters *cp = st->codecpar;
        props.ok = true;
        props.streamIndex = idx;
        props.codecId = cp->codec_id;
        props.width = cp->width;
        props.height = cp->height;
        props.pixFmt = static_cast<AVPixelFormat>(cp->format);
        props.colorPrimaries = cp->color_primaries;
        props.colorTrc = cp->color_trc;
        props.colorSpace = cp->color_space;
        props.colorRange = cp->color_range;
        const AVRational sar =
            (cp->sample_aspect_ratio.num > 0 && cp->sample_aspect_ratio.den > 0)
                ? cp->sample_aspect_ratio
                : st->sample_aspect_ratio;
        if (sar.num > 0 && sar.den > 0) {
            props.sarNum = sar.num;
            props.sarDen = sar.den;
        }
        props.profile = cp->profile;
        props.videoDelay = std::max(0, cp->video_delay);
    }
    avformat_close_input(&fmt);
    return props;
}

bool pixFmtCompatibleForFamily(const QString &targetCodecId, const QString &codecFamily,
                               AVPixelFormat srcFmt)
{
    if (codecFamily == QLatin1String("prores"))
        return true;

    if (targetCodecId.endsWith(QLatin1String("_10"))) {
        return srcFmt == AV_PIX_FMT_YUV420P10LE || srcFmt == AV_PIX_FMT_P010LE;
    }
    if (targetCodecId.endsWith(QLatin1String("_12"))) {
        return srcFmt == AV_PIX_FMT_YUV420P12LE;
    }
    return srcFmt == AV_PIX_FMT_YUV420P || srcFmt == AV_PIX_FMT_YUVJ420P
           || srcFmt == AV_PIX_FMT_NV12;
}

void appendBe32(QByteArray &out, uint32_t v)
{
    const char buf[4] = {
        char((v >> 24) & 0xff),
        char((v >> 16) & 0xff),
        char((v >> 8) & 0xff),
        char(v & 0xff),
    };
    out.append(buf, 4);
}

uint32_t readBeN(const uint8_t *p, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; ++i)
        v = (v << 8) | uint32_t(p[i]);
    return v;
}

bool isAnnexBStart(const uint8_t *data, int size)
{
    if (size >= 4 && data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1)
        return true;
    if (size >= 3 && data[0] == 0 && data[1] == 0 && data[2] == 1)
        return true;
    return false;
}

// Iterates Annex-B NAL units (without start codes) in [data, data + size).
template <typename Fn>
void forEachAnnexBNalu(const uint8_t *data, int size, Fn &&fn)
{
    int i = 0;
    auto findStart = [&](int from, int *scLen) -> int {
        for (int k = from; k + 2 < size; ++k) {
            if (data[k] == 0 && data[k + 1] == 0) {
                if (data[k + 2] == 1) {
                    *scLen = 3;
                    return k;
                }
                if (k + 3 < size && data[k + 2] == 0 && data[k + 3] == 1) {
                    *scLen = 4;
                    return k;
                }
            }
        }
        return -1;
    };

    int scLen = 0;
    int pos = findStart(i, &scLen);
    while (pos >= 0) {
        const int naluStart = pos + scLen;
        int nextScLen = 0;
        const int nextPos = findStart(naluStart, &nextScLen);
        const int naluEnd = (nextPos >= 0) ? nextPos : size;
        if (naluEnd > naluStart)
            fn(data + naluStart, naluEnd - naluStart);
        if (nextPos < 0)
            break;
        pos = nextPos;
        scLen = nextScLen;
    }
}

bool isParamSetNalu(int codecId, uint8_t firstByte)
{
    if (codecId == AV_CODEC_ID_H264) {
        const uint8_t nt = firstByte & 0x1fu;
        return nt == 7 || nt == 8; // SPS or PPS
    }
    if (codecId == AV_CODEC_ID_HEVC) {
        const uint8_t nt = (firstByte >> 1) & 0x3fu;
        return nt == 32 || nt == 33 || nt == 34; // VPS, SPS, PPS
    }
    return false;
}

} // namespace

QString smartRenderCodecFamily(const QString &videoCodecId)
{
    if (videoCodecId.startsWith(QLatin1String("h264")))
        return QStringLiteral("h264");
    if (videoCodecId.startsWith(QLatin1String("h265"))
        || videoCodecId.startsWith(QLatin1String("hevc")))
        return QStringLiteral("hevc");
    if (videoCodecId == QLatin1String("prores"))
        return QStringLiteral("prores");
    return {};
}

bool isHardwareCodecId(const QString &videoCodecId)
{
    return videoCodecId.contains(QLatin1String("_nvenc"))
           || videoCodecId.contains(QLatin1String("_qsv"))
           || videoCodecId.contains(QLatin1String("_amf"))
           || videoCodecId.contains(QLatin1String("_vaapi"))
           || videoCodecId.contains(QLatin1String("_videotoolbox"))
           || videoCodecId.contains(QLatin1String("_mediacodec"));
}

void appendNaluPrefix(QByteArray &out, const uint8_t *nalu, int naluLen, bool annexB)
{
    if (annexB) {
        static const char kStartCode[4] = {0, 0, 0, 1};
        out.append(kStartCode, 4);
    } else {
        appendBe32(out, uint32_t(naluLen));
    }
    out.append(reinterpret_cast<const char *>(nalu), naluLen);
}

QByteArray extractParamSetNalus(int codecId, const uint8_t *extradata, int extradataSize,
                                  bool annexB, int *nalLengthSizeOut)
{
    if (nalLengthSizeOut)
        *nalLengthSizeOut = 4;
    if (!extradata || extradataSize <= 0)
        return {};
    if (codecId != AV_CODEC_ID_H264 && codecId != AV_CODEC_ID_HEVC)
        return {};

    QByteArray out;
    if (isAnnexBStart(extradata, extradataSize)) {
        forEachAnnexBNalu(extradata, extradataSize, [&](const uint8_t *nalu, int naluLen) {
            if (naluLen > 0 && isParamSetNalu(codecId, nalu[0]))
                appendNaluPrefix(out, nalu, naluLen, annexB);
        });
        return out;
    }

    if (codecId == AV_CODEC_ID_H264 && extradataSize >= 7 && extradata[0] == 1) {
        if (nalLengthSizeOut)
            *nalLengthSizeOut = (extradata[4] & 0x03) + 1;
        int pos = 5;
        const int numSps = extradata[pos++] & 0x1f;
        for (int i = 0; i < numSps && pos + 2 <= extradataSize; ++i) {
            const int len = (int(extradata[pos]) << 8) | int(extradata[pos + 1]);
            pos += 2;
            if (len <= 0 || pos + len > extradataSize)
                return out;
            appendNaluPrefix(out, extradata + pos, len, annexB);
            pos += len;
        }
        if (pos < extradataSize) {
            const int numPps = extradata[pos++];
            for (int i = 0; i < numPps && pos + 2 <= extradataSize; ++i) {
                const int len = (int(extradata[pos]) << 8) | int(extradata[pos + 1]);
                pos += 2;
                if (len <= 0 || pos + len > extradataSize)
                    return out;
                appendNaluPrefix(out, extradata + pos, len, annexB);
                pos += len;
            }
        }
        return out;
    }

    if (codecId == AV_CODEC_ID_HEVC && extradataSize >= 23 && extradata[0] == 1) {
        if (nalLengthSizeOut)
            *nalLengthSizeOut = (extradata[21] & 0x03) + 1;
        const int numArrays = extradata[22];
        int pos = 23;
        for (int a = 0; a < numArrays && pos + 3 <= extradataSize; ++a) {
            const uint8_t naluType = extradata[pos] & 0x3f;
            const int numNalus = (int(extradata[pos + 1]) << 8) | int(extradata[pos + 2]);
            pos += 3;
            const bool keep = (naluType == 32 || naluType == 33 || naluType == 34);
            for (int n = 0; n < numNalus && pos + 2 <= extradataSize; ++n) {
                const int len = (int(extradata[pos]) << 8) | int(extradata[pos + 1]);
                pos += 2;
                if (len < 0 || pos + len > extradataSize)
                    return out;
                if (keep && len > 0)
                    appendNaluPrefix(out, extradata + pos, len, annexB);
                pos += len;
            }
        }
    }
    return out;
}

QByteArray normalizePacketNalFormat(const uint8_t *data, int size, int srcNalLengthSize,
                                    bool toAnnexB)
{
    if (!data || size <= 0)
        return {};

    const bool inputAnnexB = isAnnexBStart(data, size);
    if (inputAnnexB == toAnnexB && (toAnnexB || srcNalLengthSize == 4))
        return QByteArray(reinterpret_cast<const char *>(data), size);

    QByteArray out;
    out.reserve(size + 32);
    if (inputAnnexB) {
        forEachAnnexBNalu(data, size, [&](const uint8_t *nalu, int naluLen) {
            appendNaluPrefix(out, nalu, naluLen, toAnnexB);
        });
        return out;
    }

    const int nLen = std::clamp(srcNalLengthSize, 1, 4);
    int pos = 0;
    while (pos + nLen <= size) {
        const uint32_t len = readBeN(data + pos, nLen);
        pos += nLen;
        if (len == 0 || pos + int(len) > size)
            return QByteArray(reinterpret_cast<const char *>(data), size);
        appendNaluPrefix(out, data + pos, int(len), toAnnexB);
        pos += int(len);
    }
    return out;
}

bool packetHasParamSet(int codecId, const uint8_t *data, int size, bool annexB)
{
    if (!data || size < 5)
        return false;
    if (annexB) {
        bool found = false;
        forEachAnnexBNalu(data, size, [&](const uint8_t *nalu, int naluLen) {
            if (naluLen > 0 && isParamSetNalu(codecId, nalu[0]))
                found = true;
        });
        return found;
    }
    int pos = 0;
    while (pos + 4 <= size) {
        const uint32_t len = readBeN(data + pos, 4);
        pos += 4;
        if (len == 0 || pos + int(len) > size)
            break;
        if (isParamSetNalu(codecId, data[pos]))
            return true;
        pos += int(len);
    }
    return false;
}

QByteArray prependParamSets(int codecId, const QByteArray &paramNalus, const uint8_t *pktData,
                            int pktSize, int srcNalLengthSize, bool toAnnexB)
{
    QByteArray normalized = normalizePacketNalFormat(pktData, pktSize, srcNalLengthSize, toAnnexB);
    if (paramNalus.isEmpty()
        || packetHasParamSet(codecId, reinterpret_cast<const uint8_t *>(normalized.constData()),
                             normalized.size(), toAnnexB)) {
        return normalized;
    }
    QByteArray combined;
    combined.reserve(paramNalus.size() + normalized.size());
    combined.append(paramNalus);
    combined.append(normalized);
    return combined;
}

SmartRenderSourceColor probeSmartRenderSourceColor(const QString &sourcePath)
{
    const ProbedVideoProps props = probeVideoProps(sourcePath);
    SmartRenderSourceColor out;
    if (!props.ok)
        return out;
    out.valid = true;
    out.colorPrimaries = props.colorPrimaries;
    out.colorTrc = props.colorTrc;
    out.colorSpace = props.colorSpace;
    out.colorRange = props.colorRange;
    out.sarNum = props.sarNum;
    out.sarDen = props.sarDen;
    out.profile = props.profile;
    out.videoDelay = props.videoDelay;
    return out;
}

SmartRenderPlan analyzeSmartRender(const Project &project, const ExportSettings &settings)
{
    SmartRenderPlan plan;
    plan.targetCodecId = settings.videoCodecId;
    plan.codecFamily = smartRenderCodecFamily(settings.videoCodecId);
    plan.isLongGop = (plan.codecFamily == QLatin1String("h264")
                      || plan.codecFamily == QLatin1String("hevc"));

    if (!settings.smartRender) {
        plan.reasons.append(QObject::tr("Smart Render is disabled in export settings."));
        return plan;
    }
    if (settings.audioOnly || settings.gifExport || settings.streamCopy || settings.packetSink) {
        plan.reasons.append(QObject::tr("Smart Render only applies to normal video exports."));
        return plan;
    }
    if (plan.codecFamily.isEmpty()) {
        plan.reasons.append(QObject::tr("Smart Render supports H.264, H.265/HEVC, and ProRes exports."));
        return plan;
    }

    TimeUs rangeStartUs = 0;
    TimeUs rangeEndUs = 0;
    QString rangeError;
    resolveExportRange(project, settings, &rangeStartUs, &rangeEndUs, &rangeError);
    if (!rangeError.isEmpty() || rangeEndUs <= rangeStartUs) {
        plan.reasons.append(rangeError.isEmpty() ? QObject::tr("Export range is empty.") : rangeError);
        return plan;
    }
    plan.totalDurationUs = rangeEndUs - rangeStartUs;

    if (!project.masterVideoEffects().isEmpty()) {
        plan.reasons.append(QObject::tr("Master video effects require full re-encoding."));
        plan.reencodedDurationUs = plan.totalDurationUs;
        return plan;
    }

    const int exportW = settings.targetHeight > 0 && project.height() > 0
                            ? qMax(2, static_cast<int>(llround(double(project.width())
                                                               * settings.targetHeight
                                                               / double(project.height())))
                                          & ~1)
                            : project.width();
    const int exportH = settings.targetHeight > 0 ? settings.targetHeight : project.height();
    const double exportFps = (settings.fpsNum > 0 && settings.fpsDen > 0)
                                 ? (double(settings.fpsNum) / double(settings.fpsDen))
                                 : project.fpsExact();
    const TimeUs tolUs = std::max<TimeUs>(2000, llround(0.5e6 / std::max(1.0, exportFps)));

    QHash<QString, ProbedVideoProps> probeCache;
    QHash<QString, GopIndex> gopCache;

    const QList<Track> &tracks = project.tracks();
    for (const Track &track : tracks) {
        if (track.type != TrackType::Video || track.hidden || track.excludeFromExport)
            continue;
        if (!track.effects.isEmpty() || !track.motion.isDefault()
            || track.compositeBlendMode != BlendMode::Normal)
            continue;

        for (const Clip &clip : track.clips) {
            if (clip.timelineDuration <= 0 || !clipVisualUnmodified(clip, project.width(), project.height()))
                continue;
            const TimeUs segStart = std::max(clip.timelineStart, rangeStartUs);
            const TimeUs segEnd = std::min(clip.timelineEnd(), rangeEndUs);
            if (segEnd <= segStart)
                continue;

            const MediaAsset *asset = project.asset(clip.assetId);
            if (!asset || asset->kind != MediaKind::Video)
                continue;
            if (asset->width > 0 && asset->width != exportW)
                continue;
            if (asset->height > 0 && asset->height != exportH)
                continue;
            if (asset->fps > 0.0 && exportFps > 0.0 && qAbs(asset->fps - exportFps) > 0.05)
                continue;

            bool inTransition = false;
            for (const Transition &tr : track.transitions) {
                if (tr.fromClipId == clip.id || tr.toClipId == clip.id) {
                    inTransition = true;
                    break;
                }
            }
            if (inTransition)
                continue;

            bool overlapped = false;
            for (const Track &otherTrack : tracks) {
                if (otherTrack.hidden || otherTrack.excludeFromExport
                    || otherTrack.type == TrackType::Audio)
                    continue;
                for (const Clip &otherClip : otherTrack.clips) {
                    if (otherClip.id == clip.id || !otherClip.enabled)
                        continue;
                    if (otherClip.timelineStart < segEnd && otherClip.timelineEnd() > segStart) {
                        overlapped = true;
                        break;
                    }
                }
                if (overlapped)
                    break;
            }
            if (overlapped)
                continue;

            const TimeUs clipSrcIn = clip.srcIn + (segStart - clip.timelineStart);
            const TimeUs clipSrcOut = clip.srcIn + (segEnd - clip.timelineStart);

            if (plan.codecFamily == QLatin1String("prores")) {
                const bool isProResCodec =
                    asset->codecName.contains(QLatin1String("prores"), Qt::CaseInsensitive);
                const bool isMov = asset->path.endsWith(QLatin1String(".mov"), Qt::CaseInsensitive);
                if (!isProResCodec || !isMov)
                    continue;

                SmartRenderSpan sp;
                sp.kind = SmartRenderSpanKind::StreamCopy;
                sp.clipId = clip.id;
                sp.sourcePath = clip.path;
                sp.timelineStartUs = segStart;
                sp.timelineEndUs = segEnd;
                sp.srcInUs = clipSrcIn;
                sp.srcOutUs = clipSrcOut;
                plan.spans.append(sp);
                continue;
            }

            if (!probeCache.contains(clip.path))
                probeCache.insert(clip.path, probeVideoProps(clip.path));
            const ProbedVideoProps &props = probeCache.value(clip.path);
            if (!props.ok || props.width != exportW || props.height != exportH)
                continue;

            const bool codecOk =
                (plan.codecFamily == QLatin1String("h264") && props.codecId == AV_CODEC_ID_H264)
                || (plan.codecFamily == QLatin1String("hevc") && props.codecId == AV_CODEC_ID_HEVC);
            if (!codecOk)
                continue;
            if (!pixFmtCompatibleForFamily(settings.videoCodecId, plan.codecFamily, props.pixFmt))
                continue;

            if (!gopCache.contains(clip.path))
                gopCache.insert(clip.path, loadOrBuildGopIndex(clip.path));
            const GopIndex &gop = gopCache.value(clip.path);
            if (!gop.ok || gop.gops.isEmpty())
                continue;

            int firstCopyGop = -1;
            for (int gi = 0; gi < gop.gops.size(); ++gi) {
                const GopSpan &g = gop.gops.at(gi);
                const bool startsCleanly = g.closedGop || (gi == 0 && g.startPtsUs <= tolUs);
                if (startsCleanly && g.startPtsUs >= clipSrcIn - tolUs
                    && g.endPtsUs <= clipSrcOut + tolUs) {
                    firstCopyGop = gi;
                    break;
                }
            }
            if (firstCopyGop < 0)
                continue;

            int lastCopyGop = firstCopyGop;
            while (lastCopyGop + 1 < gop.gops.size()) {
                const GopSpan &nextG = gop.gops.at(lastCopyGop + 1);
                if (nextG.endPtsUs > clipSrcOut + tolUs)
                    break;
                // Only extend continuously across GOPs (an open-GOP CRA directly following
                // a copied GOP can decode cleanly when its predecessor is contiguous).
                ++lastCopyGop;
            }

            const TimeUs copySrcIn = gop.gops.at(firstCopyGop).startPtsUs;
            const TimeUs copySrcOut = gop.gops.at(lastCopyGop).endPtsUs;
            const TimeUs copyTlStart = std::clamp(
                segStart + std::max<TimeUs>(0, copySrcIn - clipSrcIn), segStart, segEnd);
            const TimeUs copyTlEnd = std::clamp(
                segStart + std::min<TimeUs>(segEnd - segStart, std::max<TimeUs>(0, copySrcOut - clipSrcIn)),
                copyTlStart, segEnd);

            if (copyTlEnd <= copyTlStart + tolUs)
                continue;

            if (copyTlStart > segStart + tolUs) {
                SmartRenderSpan lead;
                lead.kind = SmartRenderSpanKind::ReencodeBoundary;
                lead.clipId = clip.id;
                lead.sourcePath = clip.path;
                lead.videoStreamIndex = props.streamIndex;
                lead.timelineStartUs = segStart;
                lead.timelineEndUs = copyTlStart;
                lead.srcInUs = clipSrcIn;
                lead.srcOutUs = copySrcIn;
                lead.gopCount = 1;
                plan.spans.append(lead);
                ++plan.reencodedBoundaryGopCount;
            }

            SmartRenderSpan copy;
            copy.kind = SmartRenderSpanKind::StreamCopy;
            copy.clipId = clip.id;
            copy.sourcePath = clip.path;
            copy.videoStreamIndex = props.streamIndex;
            copy.timelineStartUs = copyTlStart;
            copy.timelineEndUs = copyTlEnd;
            copy.srcInUs = copySrcIn;
            copy.srcOutUs = copySrcOut;
            copy.gopCount = lastCopyGop - firstCopyGop + 1;
            plan.spans.append(copy);

            if (copyTlEnd + tolUs < segEnd) {
                SmartRenderSpan trail;
                trail.kind = SmartRenderSpanKind::ReencodeBoundary;
                trail.clipId = clip.id;
                trail.sourcePath = clip.path;
                trail.videoStreamIndex = props.streamIndex;
                trail.timelineStartUs = copyTlEnd;
                trail.timelineEndUs = segEnd;
                trail.srcInUs = copySrcOut;
                trail.srcOutUs = clipSrcOut;
                trail.gopCount = 1;
                plan.spans.append(trail);
                ++plan.reencodedBoundaryGopCount;
            }
        }
    }

    std::sort(plan.spans.begin(), plan.spans.end(),
              [](const SmartRenderSpan &a, const SmartRenderSpan &b) {
                  if (a.timelineStartUs != b.timelineStartUs)
                      return a.timelineStartUs < b.timelineStartUs;
                  return a.timelineEndUs < b.timelineEndUs;
              });

    for (const SmartRenderSpan &sp : plan.spans) {
        if (sp.kind == SmartRenderSpanKind::StreamCopy) {
            plan.copiedDurationUs += std::max<TimeUs>(0, sp.timelineEndUs - sp.timelineStartUs);
            plan.copiedGopCount += sp.gopCount;
            ++plan.copiedSegmentCount;
        }
    }
    plan.copiedDurationUs = std::min(plan.copiedDurationUs, plan.totalDurationUs);
    plan.reencodedDurationUs = std::max<TimeUs>(0, plan.totalDurationUs - plan.copiedDurationUs);
    plan.copiedPercent = plan.totalDurationUs > 0
                             ? (100.0 * double(plan.copiedDurationUs) / double(plan.totalDurationUs))
                             : 0.0;
    plan.eligible = (plan.copiedSegmentCount > 0 && plan.copiedDurationUs > 0);

    if (plan.eligible && plan.isLongGop && isHardwareCodecId(settings.videoCodecId)) {
        plan.usesSoftwareBoundaryEncoder = true;
        plan.warnings.append(QObject::tr(
            "Boundary GOPs will encode with software %1 for frame-accurate closed-GOP splicing.")
                                 .arg(plan.codecFamily == QLatin1String("hevc")
                                          ? QStringLiteral("x265")
                                          : QStringLiteral("x264")));
    } else if (!plan.eligible) {
        plan.reasons.append(QObject::tr(
            "No unmodified %1 segments aligned cleanly to whole GOPs.")
                                .arg(plan.codecFamily.toUpper()));
    }

    return plan;
}

LongGopPacketCopier::~LongGopPacketCopier()
{
    close();
    if (m_inPkt)
        av_packet_free(&m_inPkt);
}

void LongGopPacketCopier::close()
{
    if (m_inFmt)
        avformat_close_input(&m_inFmt);
    m_videoIdx = -1;
    m_openPath.clear();
    m_nalLengthSize = 4;
    m_sourceParamNalus.clear();
}

bool LongGopPacketCopier::copySpan(const SmartRenderSpan &span, TimeUs rangeStartUs,
                                   AVRational frameRate, AVFormatContext *outFmt,
                                   AVStream *vstream, int64_t *maxWrittenDtsInOut,
                                   int64_t *copiedFramesOut, QString *errorOut,
                                   const std::function<bool(int64_t)> &onCopied,
                                   bool *cancelledOut)
{
    if (copiedFramesOut)
        *copiedFramesOut = 0;
    if (cancelledOut)
        *cancelledOut = false;
    if (!outFmt || !vstream || !vstream->codecpar || span.sourcePath.isEmpty()
        || !QFileInfo::exists(span.sourcePath)) {
        return false;
    }

    const AVCodecParameters *outCp = vstream->codecpar;
    const bool outAnnexB = (outCp->extradata_size < 4 || outCp->extradata[0] != 1);
    if (m_openPath != span.sourcePath || m_lastOutputAnnexB != outAnnexB) {
        close();
        if (openMediaInput(&m_inFmt, span.sourcePath) < 0 || !m_inFmt) {
            close();
            return false;
        }
        m_inFmt->flags |= AVFMT_FLAG_GENPTS;
        if (avformat_find_stream_info(m_inFmt, nullptr) < 0) {
            close();
            return false;
        }
        m_videoIdx = av_find_best_stream(m_inFmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (m_videoIdx < 0) {
            close();
            return false;
        }
        const AVCodecParameters *cp = m_inFmt->streams[m_videoIdx]->codecpar;
        if (!cp || cp->codec_id != outCp->codec_id || cp->width != outCp->width
            || cp->height != outCp->height) {
            close();
            return false;
        }
        m_sourceParamNalus = extractParamSetNalus(cp->codec_id, cp->extradata,
                                                     cp->extradata_size, outAnnexB,
                                                     &m_nalLengthSize);
        m_lastOutputAnnexB = outAnnexB;
        m_openPath = span.sourcePath;
    }

    if (!m_inPkt) {
        m_inPkt = av_packet_alloc();
        if (!m_inPkt)
            return false;
    }

    const AVStream *inStream = m_inFmt->streams[m_videoIdx];
    const AVRational usTb{1, 1000000};
    const int64_t seekTs = av_rescale_q(std::max<TimeUs>(0, span.srcInUs), usTb, inStream->time_base);
    if (av_seek_frame(m_inFmt, m_videoIdx, seekTs, AVSEEK_FLAG_BACKWARD) < 0)
        return false;

    const double fps =
        (frameRate.num > 0 && frameRate.den > 0) ? double(frameRate.num) / double(frameRate.den) : 30.0;
    const TimeUs tolUs = std::max<TimeUs>(2000, llround(0.45e6 / std::max(1.0, fps)));
    const TimeUs defaultDurUs = std::max<TimeUs>(1, llround(1e6 / std::max(1.0, fps)));

    bool started = false;
    TimeUs firstKeyPtsUs = span.srcInUs;
    int64_t copied = 0;

    while (av_read_frame(m_inFmt, m_inPkt) >= 0) {
        if (m_inPkt->stream_index != m_videoIdx) {
            av_packet_unref(m_inPkt);
            continue;
        }

        const int64_t rawPts = (m_inPkt->pts != AV_NOPTS_VALUE) ? m_inPkt->pts : m_inPkt->dts;
        const int64_t rawDts = (m_inPkt->dts != AV_NOPTS_VALUE) ? m_inPkt->dts : rawPts;
        if (rawPts == AV_NOPTS_VALUE) {
            av_packet_unref(m_inPkt);
            continue;
        }

        const TimeUs pktPtsUs = av_rescale_q(rawPts, inStream->time_base, usTb);
        const TimeUs pktDtsUs = av_rescale_q(rawDts, inStream->time_base, usTb);

        if (!started) {
            const bool isKey = (m_inPkt->flags & AV_PKT_FLAG_KEY) != 0;
            if (!isKey || pktPtsUs < span.srcInUs - tolUs) {
                av_packet_unref(m_inPkt);
                continue;
            }
            if (pktPtsUs >= span.srcOutUs - tolUs) {
                av_packet_unref(m_inPkt);
                break;
            }
            started = true;
            firstKeyPtsUs = pktPtsUs;
        } else if (pktPtsUs >= span.srcOutUs - tolUs) {
            av_packet_unref(m_inPkt);
            break;
        }

        const bool isKey = (m_inPkt->flags & AV_PKT_FLAG_KEY) != 0;
        const QByteArray payload =
            isKey ? prependParamSets(outCp->codec_id, m_sourceParamNalus, m_inPkt->data,
                                     m_inPkt->size, m_nalLengthSize, outAnnexB)
                  : normalizePacketNalFormat(m_inPkt->data, m_inPkt->size, m_nalLengthSize, outAnnexB);
        if (payload.isEmpty()) {
            av_packet_unref(m_inPkt);
            if (errorOut)
                *errorOut = QStringLiteral("Empty video packet during stream copy");
            return false;
        }

        AVPacket *outPkt = av_packet_alloc();
        if (!outPkt || av_new_packet(outPkt, payload.size()) < 0) {
            if (outPkt)
                av_packet_free(&outPkt);
            av_packet_unref(m_inPkt);
            return false;
        }
        std::memcpy(outPkt->data, payload.constData(), size_t(payload.size()));
        outPkt->flags = m_inPkt->flags;
        outPkt->stream_index = vstream->index;
        outPkt->pos = -1;

        const TimeUs outPtsUs = (span.timelineStartUs - rangeStartUs) + (pktPtsUs - firstKeyPtsUs);
        const TimeUs reorderOffsetUs = pktPtsUs - pktDtsUs;
        const TimeUs outDtsUs = outPtsUs - reorderOffsetUs;
        const TimeUs pktDurUs = m_inPkt->duration > 0
                                    ? av_rescale_q(m_inPkt->duration, inStream->time_base, usTb)
                                    : defaultDurUs;

        outPkt->pts = av_rescale_q(outPtsUs, usTb, vstream->time_base);
        outPkt->dts = av_rescale_q(outDtsUs, usTb, vstream->time_base);
        outPkt->duration = std::max<int64_t>(1, av_rescale_q(pktDurUs, usTb, vstream->time_base));

        if (maxWrittenDtsInOut) {
            if (*maxWrittenDtsInOut != AV_NOPTS_VALUE && outPkt->dts <= *maxWrittenDtsInOut)
                outPkt->dts = *maxWrittenDtsInOut + 1;
            if (outPkt->pts < outPkt->dts)
                outPkt->pts = outPkt->dts;
            *maxWrittenDtsInOut = outPkt->dts;
        }

        av_packet_unref(m_inPkt);
        const int wrc = av_interleaved_write_frame(outFmt, outPkt);
        av_packet_free(&outPkt);
        if (wrc < 0) {
            if (errorOut)
                *errorOut = QStringLiteral("Could not write stream-copied GOP packet: %1")
                                .arg(avErrorText(wrc));
            return false;
        }
        ++copied;
        if (onCopied && (copied % 8 == 0) && !onCopied(copied)) {
            if (cancelledOut)
                *cancelledOut = true;
            return false;
        }
    }

    if (copiedFramesOut)
        *copiedFramesOut = copied;
    return copied > 0;
}

} // namespace drift
