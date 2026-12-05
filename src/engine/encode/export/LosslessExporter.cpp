#include "engine/encode/export/LosslessExporter.h"

#include "core/project/Project.h"
#include "engine/audio/AudioMixer.h"
#include "engine/decode/probe/GopIndex.h"
#include "engine/decode/probe/MediaProbe.h"
#include "engine/encode/export/Exporter.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/opt.h>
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

bool clipVideoUnmodified(const Clip &clip, int projectWidth, int projectHeight, QString *reason)
{
    if (clip.type != ClipType::Video) {
        if (reason)
            *reason = QObject::tr("Non-video clip '%1' requires rendering").arg(clip.name);
        return false;
    }
    if (clip.path.isEmpty() || !QFileInfo::exists(clip.path)) {
        if (reason)
            *reason = QObject::tr("Source media missing for '%1'").arg(clip.name);
        return false;
    }
    if (clip.blendMode != BlendMode::Normal) {
        if (reason)
            *reason = QObject::tr("Clip '%1' uses a non-normal blend mode").arg(clip.name);
        return false;
    }
    if (!clip.effects.isEmpty()) {
        if (reason)
            *reason = QObject::tr("Clip '%1' has video effects applied").arg(clip.name);
        return false;
    }
    if (clip.flipH || clip.flipV || clip.layer3d || clip.reverse || clip.loops()) {
        if (reason)
            *reason = QObject::tr("Clip '%1' uses flip, 3D, reverse, or looping").arg(clip.name);
        return false;
    }
    if (clip.hasSpeedCurve() || clip.velocityEnvelope.enabled() || !qFuzzyCompare(clip.speed, 1.0)) {
        if (reason)
            *reason = QObject::tr("Clip '%1' has a speed or velocity change").arg(clip.name);
        return false;
    }
    if (clip.fadeInUs > 0 || clip.fadeOutUs > 0) {
        if (reason)
            *reason = QObject::tr("Clip '%1' has video fades").arg(clip.name);
        return false;
    }
    if (clip.sourceFrame != QRectF(0, 0, 1, 1) || !qFuzzyIsNull(clip.sourceFrameAngle)
        || clip.rotationCorrection != 0) {
        if (reason)
            *reason = QObject::tr("Clip '%1' is cropped or rotated").arg(clip.name);
        return false;
    }
    if (!keyTrackIsConstant(clip.opacity, 1.0)
        || !keyTrackIsConstant(clip.scaleX, 1.0)
        || !keyTrackIsConstant(clip.scaleY, 1.0)
        || !keyTrackIsConstant(clip.rotation, 0.0)
        || !keyTrackIsConstant(clip.positionX, projectWidth * 0.5)
        || !keyTrackIsConstant(clip.positionY, projectHeight * 0.5)) {
        if (reason)
            *reason = QObject::tr("Clip '%1' has transform or opacity keyframes").arg(clip.name);
        return false;
    }
    return true;
}

bool clipAudioUnmodified(const Clip &clip)
{
    if (clip.suppressEmbeddedAudio)
        return false;
    if (!clip.audioEffects.isEmpty())
        return false;
    if (!keyTrackIsConstant(clip.volume, 1.0) || !qFuzzyCompare(clip.normalizeGain, 1.0))
        return false;
    if (clip.audioFadeInUs > 0 || clip.audioFadeOutUs > 0)
        return false;
    if (!qFuzzyIsNull(clip.pitchSemitones) || clip.invertPhase)
        return false;
    return true;
}

struct ProbedSource {
    bool ok = false;
    QString error;
    int videoStreamIndex = -1;
    AVCodecID videoCodecId = AV_CODEC_ID_NONE;
    QString videoCodecName;
    int width = 0;
    int height = 0;
    int pixFmt = AV_PIX_FMT_NONE;
    int profile = AV_PROFILE_UNKNOWN;
    double fps = 0.0;
    QByteArray videoExtradata;
    QList<int> audioStreamIndices;
    QList<AVCodecID> audioCodecIds;
    QList<QString> audioCodecNames;
    QList<int> audioSampleRates;
    QList<int> audioChannels;
    GopIndex gop;
};

ProbedSource probeSource(const QString &path)
{
    ProbedSource out;
    AVFormatContext *fmt = nullptr;
    int rc = openMediaInput(&fmt, path);
    if (rc < 0) {
        out.error = avErrorText(rc);
        return out;
    }
    rc = avformat_find_stream_info(fmt, nullptr);
    if (rc < 0) {
        out.error = avErrorText(rc);
        avformat_close_input(&fmt);
        return out;
    }

    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream *st = fmt->streams[i];
        if (!st || !st->codecpar)
            continue;
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0
            && out.videoStreamIndex < 0) {
            out.videoStreamIndex = int(i);
            out.videoCodecId = st->codecpar->codec_id;
            const AVCodecDescriptor *desc = avcodec_descriptor_get(st->codecpar->codec_id);
            out.videoCodecName = desc ? QString::fromUtf8(desc->name) : QStringLiteral("unknown");
            out.width = st->codecpar->width;
            out.height = st->codecpar->height;
            out.pixFmt = st->codecpar->format;
            out.profile = st->codecpar->profile;
            if (st->avg_frame_rate.den > 0 && st->avg_frame_rate.num > 0)
                out.fps = av_q2d(st->avg_frame_rate);
            else if (st->r_frame_rate.den > 0 && st->r_frame_rate.num > 0)
                out.fps = av_q2d(st->r_frame_rate);
            if (st->codecpar->extradata && st->codecpar->extradata_size > 0) {
                out.videoExtradata = QByteArray(reinterpret_cast<const char *>(st->codecpar->extradata),
                                                st->codecpar->extradata_size);
            }
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            out.audioStreamIndices.append(int(i));
            out.audioCodecIds.append(st->codecpar->codec_id);
            const AVCodecDescriptor *desc = avcodec_descriptor_get(st->codecpar->codec_id);
            out.audioCodecNames.append(desc ? QString::fromUtf8(desc->name) : QStringLiteral("unknown"));
            out.audioSampleRates.append(st->codecpar->sample_rate);
            out.audioChannels.append(st->codecpar->ch_layout.nb_channels);
        }
    }
    avformat_close_input(&fmt);

    if (out.videoStreamIndex < 0) {
        out.error = QObject::tr("File contains no video stream: %1").arg(path);
        return out;
    }

    out.gop = loadOrBuildGopIndex(path);
    if (!out.gop.ok || out.gop.frames.isEmpty()) {
        out.error = out.gop.errorString.isEmpty()
                        ? QObject::tr("Could not index GOP structure for %1").arg(path)
                        : out.gop.errorString;
        return out;
    }
    if (out.fps <= 0.1 && out.gop.avgFps > 0.1)
        out.fps = out.gop.avgFps;

    out.ok = true;
    return out;
}

QString pickLosslessContainer(const QString &firstSourcePath, AVCodecID videoCodecId,
                              bool hasAudio, bool streamCopyAudio, AVCodecID audioCodecId)
{
    const QString ext = QFileInfo(firstSourcePath).suffix().toLower();
    if (ext == QLatin1String("mkv"))
        return QStringLiteral("mkv");
    if (ext == QLatin1String("mov")) {
        if (!hasAudio || !streamCopyAudio || audioCodecId != AV_CODEC_ID_OPUS)
            return QStringLiteral("mov");
    }
    if (ext == QLatin1String("mp4") || ext == QLatin1String("m4v")) {
        const bool vOk = videoCodecId == AV_CODEC_ID_H264 || videoCodecId == AV_CODEC_ID_HEVC
                         || videoCodecId == AV_CODEC_ID_AV1 || videoCodecId == AV_CODEC_ID_MPEG4;
        const bool aOk = !hasAudio || !streamCopyAudio || audioCodecId == AV_CODEC_ID_AAC
                         || audioCodecId == AV_CODEC_ID_MP3 || audioCodecId == AV_CODEC_ID_AC3;
        if (vOk && aOk)
            return QStringLiteral("mp4");
    }
    if (ext == QLatin1String("webm")) {
        const bool vOk = videoCodecId == AV_CODEC_ID_VP8 || videoCodecId == AV_CODEC_ID_VP9
                         || videoCodecId == AV_CODEC_ID_AV1;
        const bool aOk = !hasAudio || !streamCopyAudio || audioCodecId == AV_CODEC_ID_OPUS
                         || audioCodecId == AV_CODEC_ID_VORBIS;
        if (vOk && aOk)
            return QStringLiteral("webm");
    }
    if (ext == QLatin1String("ts") || ext == QLatin1String("m2ts") || ext == QLatin1String("mts")) {
        if (!hasAudio || !streamCopyAudio || audioCodecId == AV_CODEC_ID_AAC
            || audioCodecId == AV_CODEC_ID_AC3 || audioCodecId == AV_CODEC_ID_MP2)
            return QStringLiteral("mkv");
    }
    return QStringLiteral("mkv");
}

AVSampleFormat pickAudioSampleFmt(const AVCodec *codec)
{
    const void *configs = nullptr;
    if (!codec
        || avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0, &configs,
                                        nullptr)
               < 0
        || !configs)
        return AV_SAMPLE_FMT_FLTP;
    const auto *fmts = static_cast<const AVSampleFormat *>(configs);
    for (const AVSampleFormat *p = fmts; *p != AV_SAMPLE_FMT_NONE; ++p) {
        if (*p == AV_SAMPLE_FMT_FLTP)
            return *p;
    }
    for (const AVSampleFormat *p = fmts; *p != AV_SAMPLE_FMT_NONE; ++p) {
        if (*p == AV_SAMPLE_FMT_S16P)
            return *p;
    }
    return fmts[0];
}

void fillInterleavedAudioFrame(AVFrame *frame, AVSampleFormat fmt, const float *interleaved, int samples)
{
    if (fmt == AV_SAMPLE_FMT_FLTP) {
        auto *left = reinterpret_cast<float *>(frame->data[0]);
        auto *right = reinterpret_cast<float *>(frame->data[1]);
        for (int i = 0; i < samples; ++i) {
            left[i] = interleaved[i * 2];
            right[i] = interleaved[i * 2 + 1];
        }
    } else if (fmt == AV_SAMPLE_FMT_S16P) {
        auto *left = reinterpret_cast<int16_t *>(frame->data[0]);
        auto *right = reinterpret_cast<int16_t *>(frame->data[1]);
        for (int i = 0; i < samples; ++i) {
            left[i] = static_cast<int16_t>(std::clamp(interleaved[i * 2], -1.0f, 1.0f) * 32767.0f);
            right[i] = static_cast<int16_t>(std::clamp(interleaved[i * 2 + 1], -1.0f, 1.0f) * 32767.0f);
        }
    } else if (fmt == AV_SAMPLE_FMT_S16) {
        auto *dst = reinterpret_cast<int16_t *>(frame->data[0]);
        for (int i = 0; i < samples * 2; ++i)
            dst[i] = static_cast<int16_t>(std::clamp(interleaved[i], -1.0f, 1.0f) * 32767.0f);
    } else {
        std::memcpy(frame->data[0], interleaved, size_t(samples) * 2 * sizeof(float));
    }
}

bool encodeWriteAudioFrame(AVFormatContext *fmt, AVCodecContext *actx, AVStream *stream,
                           AVFrame *frame, AVPacket *pkt, int64_t *lastOutDts, QString *errorOut)
{
    int rc = avcodec_send_frame(actx, frame);
    if (rc < 0) {
        if (errorOut)
            *errorOut = QObject::tr("Audio encoder rejected a frame: %1").arg(avErrorText(rc));
        return false;
    }
    while (rc >= 0) {
        rc = avcodec_receive_packet(actx, pkt);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF)
            break;
        if (rc < 0) {
            if (errorOut)
                *errorOut = QObject::tr("Failed to receive encoded audio packet: %1").arg(avErrorText(rc));
            return false;
        }
        av_packet_rescale_ts(pkt, actx->time_base, stream->time_base);
        pkt->stream_index = stream->index;
        if (pkt->dts == AV_NOPTS_VALUE)
            pkt->dts = pkt->pts;
        if (*lastOutDts != AV_NOPTS_VALUE && pkt->dts <= *lastOutDts)
            pkt->dts = *lastOutDts + 1;
        if (pkt->pts != AV_NOPTS_VALUE && pkt->pts < pkt->dts)
            pkt->pts = pkt->dts;
        *lastOutDts = pkt->dts;
        rc = av_interleaved_write_frame(fmt, pkt);
        av_packet_unref(pkt);
        if (rc < 0) {
            if (errorOut)
                *errorOut = QObject::tr("Failed to write audio packet: %1").arg(avErrorText(rc));
            return false;
        }
    }
    return true;
}

void applyLosslessMetadataAndChapters(AVFormatContext *fmt, const Project &project,
                                      const ExportSettings &settings,
                                      const QList<LosslessSegment> &segments,
                                      const QList<TimeUs> &segOutStarts,
                                      const QList<TimeUs> &segOutEnds)
{
    if (!fmt)
        return;
    auto setIf = [fmt](const char *key, const QString &value) {
        if (value.isEmpty())
            return;
        const QByteArray utf8 = value.toUtf8();
        av_dict_set(&fmt->metadata, key, utf8.constData(), 0);
    };
    setIf("title", settings.metadataTitle);
    setIf("artist", settings.metadataArtist);
    setIf("album", settings.metadataAlbum);
    setIf("comment", settings.metadataComment);

    if (!settings.embedChapters || segments.isEmpty() || segments.size() != segOutStarts.size())
        return;

    auto mapTimelineToOutUs = [&](TimeUs tlUs) -> TimeUs {
        for (int i = 0; i < segments.size(); ++i) {
            const LosslessSegment &seg = segments.at(i);
            if (tlUs <= seg.timelineStartUs)
                return segOutStarts.at(i);
            if (tlUs <= seg.timelineEndUs) {
                const TimeUs frac = tlUs - seg.timelineStartUs;
                return std::min(segOutStarts.at(i) + frac, segOutEnds.at(i));
            }
        }
        return segOutEnds.constLast();
    };

    struct ChapterItem {
        int64_t startMs = 0;
        int64_t endMs = 0;
        QString title;
    };
    QList<ChapterItem> chapters;
    const TimeUs minTl = segments.constFirst().timelineStartUs;
    const TimeUs maxTl = segments.constLast().timelineEndUs;

    if (!project.regions().isEmpty()) {
        QList<Region> regs = project.regions();
        std::sort(regs.begin(), regs.end(), [](const Region &a, const Region &b) {
            return a.startUs < b.startUs;
        });
        for (const Region &r : regs) {
            const TimeUs s = std::max(r.startUs, minTl);
            const TimeUs e = std::min(r.endUs, maxTl);
            if (e <= s)
                continue;
            const TimeUs outS = mapTimelineToOutUs(s);
            const TimeUs outE = mapTimelineToOutUs(e);
            if (outE <= outS)
                continue;
            chapters.append({outS / 1000, outE / 1000,
                             r.label.isEmpty() ? QStringLiteral("Chapter") : r.label});
        }
    } else if (!project.bookmarks().isEmpty()) {
        QList<Bookmark> bms = project.bookmarks();
        std::sort(bms.begin(), bms.end(), [](const Bookmark &a, const Bookmark &b) {
            return a.timeUs < b.timeUs;
        });
        for (int i = 0; i < bms.size(); ++i) {
            const TimeUs s = std::max(bms.at(i).timeUs, minTl);
            const TimeUs nextUs = (i + 1 < bms.size()) ? bms.at(i + 1).timeUs : maxTl;
            const TimeUs e = std::min(nextUs, maxTl);
            if (e <= s)
                continue;
            const TimeUs outS = mapTimelineToOutUs(s);
            const TimeUs outE = mapTimelineToOutUs(e);
            if (outE <= outS)
                continue;
            chapters.append({outS / 1000, outE / 1000,
                             bms.at(i).label.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : bms.at(i).label});
        }
    }

    if (chapters.isEmpty())
        return;

    fmt->chapters = static_cast<AVChapter **>(av_calloc(size_t(chapters.size()), sizeof(AVChapter *)));
    if (!fmt->chapters)
        return;
    fmt->nb_chapters = 0;
    for (int i = 0; i < chapters.size(); ++i) {
        AVChapter *ch = static_cast<AVChapter *>(av_mallocz(sizeof(AVChapter)));
        if (!ch)
            continue;
        ch->id = i + 1;
        ch->time_base = AVRational{1, 1000};
        ch->start = chapters.at(i).startMs;
        ch->end = chapters.at(i).endMs;
        const QByteArray utf8 = chapters.at(i).title.toUtf8();
        av_dict_set(&ch->metadata, "title", utf8.constData(), 0);
        fmt->chapters[fmt->nb_chapters++] = ch;
    }
}

} // namespace

KeyframeCutMode parseKeyframeCutMode(const QString &mode)
{
    const QString lower = mode.trimmed().toLower();
    if (lower == QLatin1String("next"))
        return KeyframeCutMode::Next;
    if (lower == QLatin1String("strict"))
        return KeyframeCutMode::Strict;
    return KeyframeCutMode::Previous;
}

QString keyframeCutModeToString(KeyframeCutMode mode)
{
    switch (mode) {
    case KeyframeCutMode::Next:
        return QStringLiteral("next");
    case KeyframeCutMode::Strict:
        return QStringLiteral("strict");
    case KeyframeCutMode::Previous:
    default:
        return QStringLiteral("previous");
    }
}

LosslessCutPlan LosslessExporter::analyze(const Project &project, const ExportSettings &settings)
{
    LosslessCutPlan plan;

    if (settings.audioOnly || settings.gifExport) {
        plan.reasons.append(QObject::tr("Lossless stream copy applies only to video exports"));
        return plan;
    }
    if (settings.targetHeight > 0 && settings.targetHeight != project.height()) {
        plan.reasons.append(QObject::tr("Resolution scaling (%1p) requires re-encoding").arg(settings.targetHeight));
    }
    if (settings.fpsNum > 0 && settings.fpsDen > 0) {
        const double reqFps = double(settings.fpsNum) / double(settings.fpsDen);
        if (std::abs(reqFps - project.fpsExact()) > 0.05) {
            plan.reasons.append(QObject::tr("Frame rate conversion requires re-encoding"));
        }
    }

    TimeUs rangeStartUs = 0;
    TimeUs rangeEndUs = 0;
    QString rangeErr;
    resolveExportRange(project, settings, &rangeStartUs, &rangeEndUs, &rangeErr);
    if (rangeEndUs <= rangeStartUs) {
        plan.reasons.append(rangeErr.isEmpty() ? QObject::tr("Nothing to export in the selected range") : rangeErr);
        return plan;
    }

    if (!project.masterVideoEffects().isEmpty())
        plan.reasons.append(QObject::tr("Master video effects require re-encoding"));

    const QList<Track> &tracks = project.tracks();
    bool hasVisualSolo = false;
    bool hasAudioSolo = false;
    for (const Track &t : tracks) {
        if (t.excludeFromExport)
            continue;
        if (t.solo && !t.hidden && (t.type == TrackType::Video || t.type == TrackType::Text || t.type == TrackType::Shape))
            hasVisualSolo = true;
        if (t.solo && !t.muted && (t.type == TrackType::Audio || t.type == TrackType::Video))
            hasAudioSolo = true;
    }

    struct RawSeg {
        const Track *track = nullptr;
        const Clip *clip = nullptr;
        TimeUs tlStart = 0;
        TimeUs tlEnd = 0;
        TimeUs reqSrcIn = 0;
        TimeUs reqSrcOut = 0;
    };
    QList<RawSeg> rawSegs;
    bool hasExternalAudioClips = false;
    bool hasAudioEditReasons = settings.normalizeLoudness || !project.masterAudioEffects().isEmpty() || hasAudioSolo;

    for (const Track &track : tracks) {
        if (track.excludeFromExport)
            continue;

        const bool trackVisiblyActive = !track.hidden
                                        && (!hasVisualSolo || track.solo || track.type == TrackType::Adjustment);
        const bool trackAudioActive = !track.muted && (!hasAudioSolo || track.solo);

        if (track.type == TrackType::Audio) {
            if (trackAudioActive) {
                for (const Clip &clip : track.clips) {
                    if (clip.enabled && clip.timelineDuration > 0
                        && clip.timelineStart < rangeEndUs && clip.timelineEnd() > rangeStartUs) {
                        hasExternalAudioClips = true;
                    }
                }
            }
            continue;
        }

        if (track.type != TrackType::Video) {
            if (trackVisiblyActive) {
                for (const Clip &clip : track.clips) {
                    if (clip.enabled && clip.timelineDuration > 0
                        && clip.timelineStart < rangeEndUs && clip.timelineEnd() > rangeStartUs) {
                        plan.reasons.append(QObject::tr("Overlay or adjustment clip '%1' requires re-encoding")
                                                .arg(clip.name.isEmpty() ? trackTypeToString(track.type) : clip.name));
                    }
                }
            }
            continue;
        }

        if (!trackVisiblyActive) {
            if (trackAudioActive) {
                for (const Clip &clip : track.clips) {
                    if (clip.enabled && clip.timelineDuration > 0 && !clip.suppressEmbeddedAudio
                        && clip.timelineStart < rangeEndUs && clip.timelineEnd() > rangeStartUs) {
                        hasExternalAudioClips = true;
                    }
                }
            }
            continue;
        }

        bool trackHasActiveClips = false;
        for (const Clip &clip : track.clips) {
            if (!clip.enabled || clip.timelineDuration <= 0)
                continue;
            const TimeUs tlStart = std::max(clip.timelineStart, rangeStartUs);
            const TimeUs tlEnd = std::min(clip.timelineEnd(), rangeEndUs);
            if (tlEnd <= tlStart)
                continue;
            trackHasActiveClips = true;

            QString reason;
            if (!clipVideoUnmodified(clip, project.width(), project.height(), &reason)) {
                plan.reasons.append(reason);
                continue;
            }
            if (!trackAudioActive || !track.audioEffects.isEmpty() || !qFuzzyCompare(track.volume, 1.0)
                || !qFuzzyIsNull(track.pan) || !track.volumeEnvelope.isEmpty() || !track.panEnvelope.isEmpty()
                || !track.muteEnvelope.isEmpty() || !clipAudioUnmodified(clip)) {
                hasAudioEditReasons = true;
            }

            const TimeUs reqIn = clip.srcIn + (tlStart - clip.timelineStart);
            const TimeUs reqOut = clip.srcIn + (tlEnd - clip.timelineStart);
            if (reqOut > reqIn)
                rawSegs.append({&track, &clip, tlStart, tlEnd, reqIn, reqOut});
        }

        if (trackHasActiveClips) {
            if (!track.effects.isEmpty() || !track.motion.isDefault()
                || track.compositeBlendMode != BlendMode::Normal || !track.compositeEnvelope.isEmpty()) {
                plan.reasons.append(QObject::tr("Track '%1' has video effects or motion transforms")
                                        .arg(track.name.isEmpty() ? QStringLiteral("Video") : track.name));
            }
            for (const Transition &tr : track.transitions) {
                if (tr.durationUs > 0) {
                    plan.reasons.append(QObject::tr("Track transitions require re-encoding"));
                    break;
                }
            }
        }
    }

    if (rawSegs.isEmpty() && plan.reasons.isEmpty())
        plan.reasons.append(QObject::tr("No eligible video clips in the selected range"));

    std::sort(rawSegs.begin(), rawSegs.end(), [](const RawSeg &a, const RawSeg &b) {
        if (a.tlStart != b.tlStart)
            return a.tlStart < b.tlStart;
        return a.tlEnd < b.tlEnd;
    });

    for (int i = 1; i < rawSegs.size(); ++i) {
        const TimeUs gap = rawSegs.at(i).tlStart - rawSegs.at(i - 1).tlEnd;
        if (gap < -1000) {
            plan.reasons.append(QObject::tr("Overlapping video clips require compositing/re-encoding"));
            break;
        }
        if (gap > 2000)
            plan.closesTimelineGaps = true;
    }

    if (plan.closesTimelineGaps) {
        plan.warnings.append(QObject::tr("Empty gaps between clips are closed when stream-copying segments"));
    }

    if (!plan.reasons.isEmpty())
        return plan;

    QHash<QString, ProbedSource> probed;
    for (const RawSeg &rs : std::as_const(rawSegs)) {
        if (!probed.contains(rs.clip->path))
            probed.insert(rs.clip->path, probeSource(rs.clip->path));
        const ProbedSource &src = probed.value(rs.clip->path);
        if (!src.ok) {
            plan.reasons.append(src.error);
            return plan;
        }
    }

    const ProbedSource &firstSrc = probed.value(rawSegs.constFirst().clip->path);
    plan.videoCodec = firstSrc.videoCodecName;
    plan.width = firstSrc.width;
    plan.height = firstSrc.height;
    plan.fps = firstSrc.fps;

    bool allHaveMatchedAudio = true;
    bool noneHaveAudio = true;
    AVCodecID refAudioCodecId = AV_CODEC_ID_NONE;
    QString refAudioCodecName;
    int refSampleRate = 0;
    int refChannels = 0;

    const KeyframeCutMode cutMode = parseKeyframeCutMode(settings.keyframeCutMode);
    const double fps = firstSrc.fps > 0.1 ? firstSrc.fps : 30.0;
    const TimeUs tolUs = std::max<TimeUs>(2000, llround(0.5e6 / fps));

    for (int i = 0; i < rawSegs.size(); ++i) {
        const RawSeg &rs = rawSegs.at(i);
        const ProbedSource &src = probed.value(rs.clip->path);

        if (src.videoCodecId != firstSrc.videoCodecId || src.width != firstSrc.width
            || src.height != firstSrc.height || src.pixFmt != firstSrc.pixFmt
            || src.profile != firstSrc.profile
            || (!firstSrc.videoExtradata.isEmpty() && !src.videoExtradata.isEmpty()
                && src.videoExtradata != firstSrc.videoExtradata)) {
            plan.reasons.append(QObject::tr("All concatenated clips must share the same video codec, resolution, and pixel format"));
            return plan;
        }

        int aStreamIdx = -1;
        if (!src.audioStreamIndices.isEmpty()) {
            const int ordinal = std::clamp(rs.clip->audioStreamIndex, 0, int(src.audioStreamIndices.size()) - 1);
            aStreamIdx = src.audioStreamIndices.at(ordinal);
            noneHaveAudio = false;
            if (refAudioCodecId == AV_CODEC_ID_NONE) {
                refAudioCodecId = src.audioCodecIds.at(ordinal);
                refAudioCodecName = src.audioCodecNames.at(ordinal);
                refSampleRate = src.audioSampleRates.at(ordinal);
                refChannels = src.audioChannels.at(ordinal);
            } else if (src.audioCodecIds.at(ordinal) != refAudioCodecId
                       || src.audioSampleRates.at(ordinal) != refSampleRate
                       || src.audioChannels.at(ordinal) != refChannels) {
                allHaveMatchedAudio = false;
            }
        } else {
            allHaveMatchedAudio = false;
        }

        LosslessSegment seg;
        seg.clipId = rs.clip->id;
        seg.sourcePath = rs.clip->path;
        seg.videoStreamIndex = src.videoStreamIndex;
        seg.audioStreamIndex = aStreamIdx;
        seg.timelineStartUs = rs.tlStart;
        seg.timelineEndUs = rs.tlEnd;
        seg.requestedSrcInUs = rs.reqSrcIn;
        seg.requestedSrcOutUs = rs.reqSrcOut;

        if (src.gop.isKeyframeCutSafe(rs.reqSrcIn, tolUs, false)) {
            const auto k = src.gop.nearestKeyframeUs(rs.reqSrcIn, GopSearchDir::Nearest, false);
            seg.actualSrcInUs = k.value_or(rs.reqSrcIn);
            seg.inWasSnapped = false;
        } else {
            if (cutMode == KeyframeCutMode::Strict) {
                plan.reasons.append(QObject::tr("Clip '%1' In-point is not aligned to a keyframe (Strict mode)")
                                        .arg(rs.clip->name));
                return plan;
            }
            if (cutMode == KeyframeCutMode::Next) {
                const auto nextK = src.gop.nearestKeyframeUs(rs.reqSrcIn, GopSearchDir::Next, false);
                if (!nextK || *nextK >= rs.reqSrcOut) {
                    plan.reasons.append(QObject::tr("Clip '%1' has no keyframe before its Out-point (Next keyframe mode)")
                                            .arg(rs.clip->name));
                    return plan;
                }
                seg.actualSrcInUs = *nextK;
            } else {
                const auto prevK = src.gop.nearestKeyframeUs(rs.reqSrcIn, GopSearchDir::Previous, false);
                seg.actualSrcInUs = prevK.value_or(src.gop.frames.constFirst().ptsUs);
            }
            seg.inWasSnapped = true;
            seg.inSnapDeltaUs = seg.actualSrcInUs - rs.reqSrcIn;
            plan.maxSnapDeltaUs = std::max(plan.maxSnapDeltaUs, std::abs(seg.inSnapDeltaUs));
            ++plan.snappedCutCount;
        }

        if (src.gop.isKeyframeCutSafe(rs.reqSrcOut, tolUs, false)) {
            const auto k = src.gop.nearestKeyframeUs(rs.reqSrcOut, GopSearchDir::Nearest, false);
            if (k && *k > seg.actualSrcInUs)
                seg.actualSrcOutUs = *k;
            else
                seg.actualSrcOutUs = rs.reqSrcOut;
        } else {
            seg.actualSrcOutUs = rs.reqSrcOut;
        }

        if (seg.actualSrcOutUs <= seg.actualSrcInUs) {
            plan.reasons.append(QObject::tr("Segment for '%1' has zero length after keyframe alignment").arg(rs.clip->name));
            return plan;
        }

        plan.totalDurationUs += (seg.actualSrcOutUs - seg.actualSrcInUs);
        plan.segments.append(seg);
    }

    if (!hasExternalAudioClips && !hasAudioEditReasons && allHaveMatchedAudio && refAudioCodecId != AV_CODEC_ID_NONE) {
        plan.hasAudio = true;
        plan.streamCopyAudio = true;
        plan.audioCodec = refAudioCodecName;
    } else if (!hasExternalAudioClips && !hasAudioEditReasons && noneHaveAudio) {
        plan.hasAudio = false;
        plan.streamCopyAudio = false;
    } else {
        plan.hasAudio = true;
        plan.streamCopyAudio = false;
        plan.audioCodec = QStringLiteral("aac (mixed)");
        plan.warnings.append(QObject::tr("Audio tracks were edited or replaced; video will stream-copy losslessly while audio is mixed and re-encoded"));
    }

    if (plan.snappedCutCount > 0) {
        plan.warnings.append(QObject::tr("%1 cut point(s) adjusted to keyframe boundaries (max shift %2 ms)")
                                 .arg(plan.snappedCutCount)
                                 .arg(double(plan.maxSnapDeltaUs) / 1000.0, 0, 'f', 0));
    }

    plan.container = pickLosslessContainer(plan.segments.constFirst().sourcePath, firstSrc.videoCodecId,
                                           plan.hasAudio, plan.streamCopyAudio, refAudioCodecId);
    if (!plan.streamCopyAudio && plan.container == QLatin1String("webm"))
        plan.audioCodec = QStringLiteral("opus (mixed)");
    plan.eligible = true;
    return plan;
}

bool LosslessExporter::run(const Project &project, const ExportSettings &settings,
                           const QString &outputPath, QString *errorOut,
                           const ProgressFn &onProgress)
{
    auto fail = [&](const QString &msg) {
        if (errorOut)
            *errorOut = msg;
        return false;
    };

    const LosslessCutPlan plan = analyze(project, settings);
    if (!plan.eligible) {
        return fail(plan.reasons.isEmpty() ? QObject::tr("Timeline is not eligible for lossless stream copy")
                                           : plan.reasons.join(QStringLiteral("; ")));
    }

    // Open the first input briefly to copy exact AVCodecParameters into the output muxer.
    AVFormatContext *firstIn = nullptr;
    if (const int rc = openMediaInput(&firstIn, plan.segments.constFirst().sourcePath); rc < 0)
        return fail(QObject::tr("Could not open source media: %1").arg(avErrorText(rc)));
    if (const int rc = avformat_find_stream_info(firstIn, nullptr); rc < 0) {
        avformat_close_input(&firstIn);
        return fail(QObject::tr("Could not read stream info: %1").arg(avErrorText(rc)));
    }

    const QString tmpPath = outputPath + QStringLiteral(".part");
    QFile::remove(tmpPath);
    const QByteArray outUtf8 = outputPath.toUtf8();
    const QByteArray tmpUtf8 = tmpPath.toUtf8();

    AVFormatContext *out = nullptr;
    const AVOutputFormat *oformat = av_guess_format(nullptr, outUtf8.constData(), nullptr);
    if (!oformat) {
        const QString fmtName =
            plan.container == QLatin1String("mkv") ? QStringLiteral("matroska") : plan.container;
        oformat = av_guess_format(fmtName.toUtf8().constData(), nullptr, nullptr);
    }
    if (oformat)
        avformat_alloc_output_context2(&out, oformat, nullptr, tmpUtf8.constData());
    if (!out) {
        avformat_close_input(&firstIn);
        return fail(QObject::tr("Could not create output muxer"));
    }

    AVCodecContext *actx = nullptr;
    AVFrame *aframe = nullptr;
    AVPacket *encPkt = nullptr;
    AVFormatContext *curIn = nullptr;
    QString curInPath;
    bool ok = false;
    bool headerWritten = false;
    QString error;

    auto cleanup = [&](bool removeTmp) {
        if (encPkt)
            av_packet_free(&encPkt);
        if (aframe)
            av_frame_free(&aframe);
        if (actx)
            avcodec_free_context(&actx);
        if (curIn) {
            avformat_close_input(&curIn);
            curIn = nullptr;
        }
        if (out) {
            if (out->pb && !(out->oformat->flags & AVFMT_NOFILE))
                avio_closep(&out->pb);
            avformat_free_context(out);
            out = nullptr;
        }
        if (removeTmp)
            QFile::remove(tmpPath);
    };

    const AVStream *refInV = firstIn->streams[plan.segments.constFirst().videoStreamIndex];
    AVStream *outV = avformat_new_stream(out, nullptr);
    if (!outV || avcodec_parameters_copy(outV->codecpar, refInV->codecpar) < 0) {
        avformat_close_input(&firstIn);
        cleanup(true);
        return fail(QObject::tr("Could not create output video stream"));
    }
    outV->codecpar->codec_tag = 0;
    outV->time_base = refInV->time_base;
    outV->sample_aspect_ratio = refInV->sample_aspect_ratio;
    outV->avg_frame_rate = refInV->avg_frame_rate;
    outV->r_frame_rate = refInV->r_frame_rate;
    outV->disposition = refInV->disposition;
    av_dict_copy(&outV->metadata, refInV->metadata, 0);

    AVStream *outA = nullptr;
    const int mixSampleRate = project.sampleRate() > 0 ? project.sampleRate() : 48000;
    AVSampleFormat audioSampleFmt = AV_SAMPLE_FMT_FLTP;
    int audioFrameSize = 1024;

    if (plan.hasAudio && plan.streamCopyAudio) {
        const AVStream *refInA = firstIn->streams[plan.segments.constFirst().audioStreamIndex];
        outA = avformat_new_stream(out, nullptr);
        if (!outA || avcodec_parameters_copy(outA->codecpar, refInA->codecpar) < 0) {
            avformat_close_input(&firstIn);
            cleanup(true);
            return fail(QObject::tr("Could not create output audio stream"));
        }
        outA->codecpar->codec_tag = 0;
        outA->time_base = refInA->time_base;
        av_dict_copy(&outA->metadata, refInA->metadata, 0);
    } else if (plan.hasAudio) {
        const bool isWebm = QFileInfo(outputPath).suffix().toLower() == QLatin1String("webm")
                            || plan.container == QLatin1String("webm");
        const AVCodec *acodec = avcodec_find_encoder(isWebm ? AV_CODEC_ID_OPUS : AV_CODEC_ID_AAC);
        if (!acodec)
            acodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (!acodec) {
            avformat_close_input(&firstIn);
            cleanup(true);
            return fail(QObject::tr("No compatible audio encoder available"));
        }
        outA = avformat_new_stream(out, nullptr);
        actx = avcodec_alloc_context3(acodec);
        if (!outA || !actx) {
            avformat_close_input(&firstIn);
            cleanup(true);
            return fail(QObject::tr("Could not allocate audio encoder"));
        }
        audioSampleFmt = pickAudioSampleFmt(acodec);
        actx->sample_fmt = audioSampleFmt;
        actx->sample_rate = mixSampleRate;
        av_channel_layout_default(&actx->ch_layout, 2);
        actx->bit_rate = static_cast<int64_t>(qMax(64, settings.audioBitrateKbps)) * 1000;
        actx->time_base = AVRational{1, mixSampleRate};
        if (out->oformat->flags & AVFMT_GLOBALHEADER)
            actx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(actx, acodec, nullptr) < 0) {
            avformat_close_input(&firstIn);
            cleanup(true);
            return fail(QObject::tr("Could not open audio encoder"));
        }
        avcodec_parameters_from_context(outA->codecpar, actx);
        outA->time_base = actx->time_base;
        audioFrameSize = actx->frame_size > 0 ? actx->frame_size : 1024;
        aframe = av_frame_alloc();
        encPkt = av_packet_alloc();
        if (!aframe || !encPkt) {
            avformat_close_input(&firstIn);
            cleanup(true);
            return fail(QObject::tr("Out of memory"));
        }
        aframe->format = audioSampleFmt;
        aframe->sample_rate = mixSampleRate;
        av_channel_layout_copy(&aframe->ch_layout, &actx->ch_layout);
        aframe->nb_samples = audioFrameSize;
        if (av_frame_get_buffer(aframe, 0) < 0) {
            avformat_close_input(&firstIn);
            cleanup(true);
            return fail(QObject::tr("Could not allocate audio frame"));
        }
    }

    // Keep firstIn open if it's also the first segment's path.
    curIn = firstIn;
    curInPath = plan.segments.constFirst().sourcePath;

    if (!(out->oformat->flags & AVFMT_NOFILE)) {
        if (const int rc = avio_open(&out->pb, tmpUtf8.constData(), AVIO_FLAG_WRITE); rc < 0) {
            cleanup(true);
            return fail(QObject::tr("Could not open output file: %1").arg(avErrorText(rc)));
        }
    }

    // Pre-seed chapters using nominal segment lengths; exact spliced lengths differ by at most a frame.
    QList<TimeUs> approxStarts;
    QList<TimeUs> approxEnds;
    TimeUs approxCursor = 0;
    for (const LosslessSegment &seg : plan.segments) {
        approxStarts.append(approxCursor);
        approxCursor += std::max<TimeUs>(1, seg.actualSrcOutUs - seg.actualSrcInUs);
        approxEnds.append(approxCursor);
    }
    applyLosslessMetadataAndChapters(out, project, settings, plan.segments, approxStarts, approxEnds);

    AVDictionary *muxOpts = nullptr;
    const QString outExt = QFileInfo(outputPath).suffix().toLower();
    if (outExt == QLatin1String("mp4") || outExt == QLatin1String("mov")
        || outExt == QLatin1String("m4v")) {
        av_dict_set(&muxOpts, "movflags", "+faststart", 0);
    }
    if (const int rc = avformat_write_header(out, &muxOpts); rc < 0) {
        av_dict_free(&muxOpts);
        cleanup(true);
        return fail(QObject::tr("Could not write output header: %1").arg(avErrorText(rc)));
    }
    av_dict_free(&muxOpts);
    headerWritten = true;

    ::AudioMixer mixer;
    if (plan.hasAudio && !plan.streamCopyAudio) {
        mixer.setProject(&project);
        if (settings.normalizeLoudness) {
            TimeUs minTl = plan.segments.constFirst().timelineStartUs;
            TimeUs maxTl = plan.segments.constLast().timelineEndUs;
            mixer.setMasterVolume(Exporter::computeLoudnessGain(
                project, minTl, std::max<TimeUs>(1, maxTl - minTl), mixSampleRate, settings.targetLufs));
        }
    }

    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        cleanup(true);
        return fail(QObject::tr("Out of memory"));
    }

    int64_t lastOutVideoDts = AV_NOPTS_VALUE;
    int64_t lastOutAudioDts = AV_NOPTS_VALUE;
    TimeUs videoCursorUs = 0;
    std::vector<float> audioBuffer;
    int64_t audioPtsSamples = 0;
    const double totalSpanUs = std::max(1.0, double(plan.totalDurationUs));
    const double fps = plan.fps > 0.1 ? plan.fps : 30.0;
    const TimeUs frameDurFallbackUs = std::max<TimeUs>(1, llround(double(kUsPerSecond) / fps));
    const TimeUs tolUs = std::max<TimeUs>(2000, frameDurFallbackUs / 2);

    auto flushMixedAudio = [&](bool drainAll) -> bool {
        while (static_cast<int64_t>(audioBuffer.size()) >= static_cast<int64_t>(audioFrameSize) * 2) {
            if (av_frame_make_writable(aframe) < 0) {
                error = QObject::tr("Audio frame not writable");
                return false;
            }
            aframe->nb_samples = audioFrameSize;
            fillInterleavedAudioFrame(aframe, audioSampleFmt, audioBuffer.data(), audioFrameSize);
            aframe->pts = audioPtsSamples;
            audioPtsSamples += audioFrameSize;
            if (!encodeWriteAudioFrame(out, actx, outA, aframe, encPkt, &lastOutAudioDts, &error))
                return false;
            audioBuffer.erase(audioBuffer.begin(), audioBuffer.begin() + audioFrameSize * 2);
        }
        if (drainAll && !audioBuffer.empty()) {
            const int remaining = static_cast<int>(audioBuffer.size() / 2);
            if (av_frame_make_writable(aframe) < 0) {
                error = QObject::tr("Audio frame not writable");
                return false;
            }
            aframe->nb_samples = remaining;
            fillInterleavedAudioFrame(aframe, audioSampleFmt, audioBuffer.data(), remaining);
            aframe->pts = audioPtsSamples;
            audioPtsSamples += remaining;
            if (!encodeWriteAudioFrame(out, actx, outA, aframe, encPkt, &lastOutAudioDts, &error))
                return false;
            audioBuffer.clear();
        }
        return true;
    };

    ok = true;
    for (int segIdx = 0; ok && segIdx < plan.segments.size(); ++segIdx) {
        const LosslessSegment &seg = plan.segments.at(segIdx);
        if (curInPath != seg.sourcePath) {
            if (curIn) {
                avformat_close_input(&curIn);
                curIn = nullptr;
            }
            if (const int rc = openMediaInput(&curIn, seg.sourcePath); rc < 0) {
                error = QObject::tr("Could not open '%1': %2").arg(seg.sourcePath, avErrorText(rc));
                ok = false;
                break;
            }
            if (const int rc = avformat_find_stream_info(curIn, nullptr); rc < 0) {
                error = QObject::tr("Could not read '%1': %2").arg(seg.sourcePath, avErrorText(rc));
                ok = false;
                break;
            }
            curInPath = seg.sourcePath;
        }

        const AVStream *inV = curIn->streams[seg.videoStreamIndex];
        const AVStream *inA = (plan.streamCopyAudio && seg.audioStreamIndex >= 0)
                                  ? curIn->streams[seg.audioStreamIndex]
                                  : nullptr;
        const int64_t vStartTs = inV->start_time != AV_NOPTS_VALUE ? inV->start_time : 0;
        const int64_t aStartTs = (inA && inA->start_time != AV_NOPTS_VALUE) ? inA->start_time : 0;

        const TimeUs seekUs = std::max<TimeUs>(0, seg.actualSrcInUs - 50000);
        const int64_t seekTarget = av_rescale_q(seekUs, {1, kUsPerSecond}, inV->time_base) + vStartTs;
        av_seek_frame(curIn, seg.videoStreamIndex, seekTarget, AVSEEK_FLAG_BACKWARD);

        bool sawKey = false;
        bool videoDone = false;
        bool audioDone = !plan.streamCopyAudio || !inA;
        TimeUs segBasePtsUs = seg.actualSrcInUs;
        TimeUs segLastVideoEndUs = seg.actualSrcInUs;
        TimeUs segLastFrameDurUs = frameDurFallbackUs;

        while (ok && av_read_frame(curIn, pkt) >= 0) {
            const int si = pkt->stream_index;
            if (si == seg.videoStreamIndex) {
                if (videoDone) {
                    av_packet_unref(pkt);
                    if (audioDone)
                        break;
                    continue;
                }
                const int64_t rawPts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
                const int64_t rawDts = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : rawPts;
                if (rawPts == AV_NOPTS_VALUE) {
                    av_packet_unref(pkt);
                    continue;
                }
                const TimeUs ptsUs = av_rescale_q(rawPts - vStartTs, inV->time_base, {1, kUsPerSecond});
                const TimeUs dtsUs = av_rescale_q(rawDts - vStartTs, inV->time_base, {1, kUsPerSecond});
                const TimeUs durUs = pkt->duration > 0
                                         ? av_rescale_q(pkt->duration, inV->time_base, {1, kUsPerSecond})
                                         : frameDurFallbackUs;

                if (!sawKey) {
                    if (!(pkt->flags & AV_PKT_FLAG_KEY) || ptsUs < seg.actualSrcInUs - tolUs) {
                        av_packet_unref(pkt);
                        continue;
                    }
                    sawKey = true;
                    segBasePtsUs = ptsUs;
                    segLastVideoEndUs = ptsUs;
                }

                // Skip leading open-GOP B-frames whose display PTS precedes the keyframe.
                if (ptsUs < segBasePtsUs) {
                    av_packet_unref(pkt);
                    continue;
                }

                // Stop cleanly before any reference/key packet past actualSrcOutUs so no trailing
                // B-frame is written without its backward reference.
                const bool isDisposable = (pkt->flags & AV_PKT_FLAG_DISPOSABLE) != 0;
                if (ptsUs >= seg.actualSrcOutUs - 500) {
                    if (!isDisposable || (pkt->flags & AV_PKT_FLAG_KEY) != 0
                        || dtsUs >= seg.actualSrcOutUs + 250000) {
                        videoDone = true;
                        av_packet_unref(pkt);
                        if (audioDone)
                            break;
                        continue;
                    }
                    av_packet_unref(pkt);
                    continue;
                }

                segLastFrameDurUs = std::max<TimeUs>(1, durUs);
                segLastVideoEndUs = std::max(segLastVideoEndUs, ptsUs + segLastFrameDurUs);

                const TimeUs outPtsUs = videoCursorUs + (ptsUs - segBasePtsUs);
                const TimeUs outDtsUs = videoCursorUs + (dtsUs - segBasePtsUs);
                pkt->pts = av_rescale_q(outPtsUs, {1, kUsPerSecond}, outV->time_base);
                pkt->dts = av_rescale_q(outDtsUs, {1, kUsPerSecond}, outV->time_base);
                if (pkt->duration > 0)
                    pkt->duration = av_rescale_q(pkt->duration, inV->time_base, outV->time_base);
                if (lastOutVideoDts != AV_NOPTS_VALUE && pkt->dts <= lastOutVideoDts)
                    pkt->dts = lastOutVideoDts + 1;
                if (pkt->pts < pkt->dts)
                    pkt->pts = pkt->dts;
                lastOutVideoDts = pkt->dts;
                pkt->stream_index = outV->index;
                pkt->pos = -1;

                const int wrc = av_interleaved_write_frame(out, pkt);
                av_packet_unref(pkt);
                if (wrc < 0) {
                    error = QObject::tr("Failed to write video packet: %1").arg(avErrorText(wrc));
                    ok = false;
                    break;
                }

                if (onProgress) {
                    const double frac = std::clamp(double(outPtsUs) / totalSpanUs, 0.0, 0.99);
                    if (!onProgress(frac)) {
                        error = QObject::tr("Cancelled");
                        ok = false;
                        break;
                    }
                }
            } else if (plan.streamCopyAudio && inA && si == seg.audioStreamIndex) {
                if (!sawKey || audioDone) {
                    av_packet_unref(pkt);
                    if (videoDone && audioDone)
                        break;
                    continue;
                }
                const int64_t rawPts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
                const int64_t rawDts = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : rawPts;
                if (rawPts == AV_NOPTS_VALUE) {
                    av_packet_unref(pkt);
                    continue;
                }
                const TimeUs ptsUs = av_rescale_q(rawPts - aStartTs, inA->time_base, {1, kUsPerSecond});
                const TimeUs dtsUs = av_rescale_q(rawDts - aStartTs, inA->time_base, {1, kUsPerSecond});
                const TimeUs aCutoffUs = videoDone ? segLastVideoEndUs : seg.actualSrcOutUs;

                if (ptsUs < segBasePtsUs - 5000) {
                    av_packet_unref(pkt);
                    continue;
                }
                if (ptsUs >= aCutoffUs) {
                    audioDone = true;
                    av_packet_unref(pkt);
                    if (videoDone)
                        break;
                    continue;
                }

                const TimeUs outPtsUs = std::max<TimeUs>(0, videoCursorUs + (ptsUs - segBasePtsUs));
                const TimeUs outDtsUs = std::max<TimeUs>(0, videoCursorUs + (dtsUs - segBasePtsUs));
                pkt->pts = av_rescale_q(outPtsUs, {1, kUsPerSecond}, outA->time_base);
                pkt->dts = av_rescale_q(outDtsUs, {1, kUsPerSecond}, outA->time_base);
                if (pkt->duration > 0)
                    pkt->duration = av_rescale_q(pkt->duration, inA->time_base, outA->time_base);
                if (lastOutAudioDts != AV_NOPTS_VALUE && pkt->dts <= lastOutAudioDts)
                    pkt->dts = lastOutAudioDts + 1;
                if (pkt->pts < pkt->dts)
                    pkt->pts = pkt->dts;
                lastOutAudioDts = pkt->dts;
                pkt->stream_index = outA->index;
                pkt->pos = -1;

                const int wrc = av_interleaved_write_frame(out, pkt);
                av_packet_unref(pkt);
                if (wrc < 0) {
                    error = QObject::tr("Failed to write audio packet: %1").arg(avErrorText(wrc));
                    ok = false;
                    break;
                }
            } else {
                av_packet_unref(pkt);
            }
        }

        if (!ok)
            break;

        const TimeUs segDurUs = std::max<TimeUs>(frameDurFallbackUs, segLastVideoEndUs - segBasePtsUs);

        if (plan.hasAudio && !plan.streamCopyAudio) {
            const TimeUs tlMixStartUs = std::max<TimeUs>(0, seg.timelineStartUs + (segBasePtsUs - seg.requestedSrcInUs));
            const int64_t targetTotalSamples =
                std::max<int64_t>(0, llround(double(videoCursorUs + segDurUs) * mixSampleRate / 1e6));
            int64_t segSamplesRemaining = std::max<int64_t>(0, targetTotalSamples - (audioPtsSamples + int64_t(audioBuffer.size() / 2)));
            int64_t segSamplesMixed = 0;
            while (segSamplesRemaining > 0) {
                const int64_t chunk = std::min<int64_t>(audioFrameSize * 8, segSamplesRemaining);
                const size_t base = audioBuffer.size();
                audioBuffer.resize(base + size_t(chunk) * 2);
                const TimeUs mixAtUs = tlMixStartUs + (segSamplesMixed * kUsPerSecond) / mixSampleRate;
                mixer.mix(mixAtUs, int(chunk), mixSampleRate, audioBuffer.data() + base);
                segSamplesMixed += chunk;
                segSamplesRemaining -= chunk;
                if (!flushMixedAudio(false)) {
                    ok = false;
                    break;
                }
            }
        }

        videoCursorUs += segDurUs;
    }

    av_packet_free(&pkt);

    if (ok && plan.hasAudio && !plan.streamCopyAudio) {
        if (!flushMixedAudio(true)
            || !encodeWriteAudioFrame(out, actx, outA, nullptr, encPkt, &lastOutAudioDts, &error)) {
            ok = false;
        }
    }

    if (ok && headerWritten) {
        if (const int rc = av_write_trailer(out); rc < 0) {
            error = QObject::tr("Could not write output trailer: %1").arg(avErrorText(rc));
            ok = false;
        }
    }

    cleanup(!ok);
    if (!ok)
        return fail(error.isEmpty() ? QObject::tr("Lossless export failed") : error);

    QFile::remove(outputPath);
    if (!QFile::rename(tmpPath, outputPath))
        return fail(QObject::tr("Could not move lossless export into place"));

    if (onProgress)
        onProgress(1.0);
    return true;
}

} // namespace drift
