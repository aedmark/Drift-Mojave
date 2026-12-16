#include <QtTest>

#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

#include "core/project/Project.h"
#include "engine/decode/probe/GopIndex.h"
#include "engine/decode/probe/MediaProbe.h"
#include "engine/encode/export/Exporter.h"
#include "engine/encode/export/SmartRender.h"

namespace {

bool makeClip(const QString &ffmpeg, const QString &path, const QString &vCodec, int width,
              int height, int fps, double durationSec, int gopFrames, int freqHz = 440)
{
    QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"),
        QStringLiteral("testsrc=size=%1x%2:rate=%3:duration=%4")
            .arg(width).arg(height).arg(fps).arg(durationSec, 0, 'f', 2),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"),
        QStringLiteral("sine=frequency=%1:sample_rate=48000:duration=%2")
            .arg(freqHz).arg(durationSec, 0, 'f', 2),
        QStringLiteral("-c:v"), vCodec,
        QStringLiteral("-g"), QString::number(gopFrames),
        QStringLiteral("-keyint_min"), QString::number(gopFrames),
    };
    if (vCodec == QLatin1String("libx264")) {
        args << QStringLiteral("-profile:v") << QStringLiteral("high")
             << QStringLiteral("-bf") << QStringLiteral("2")
             << QStringLiteral("-sc_threshold") << QStringLiteral("0");
    } else if (vCodec == QLatin1String("libx265")) {
        args << QStringLiteral("-x265-params")
             << QStringLiteral("open-gop=0:scenecut=0:bframes=2");
    }
    args << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
         << QStringLiteral("-c:a") << QStringLiteral("aac")
         << QStringLiteral("-b:a") << QStringLiteral("128k")
         << path;

    QProcess proc;
    proc.start(ffmpeg, args);
    if (!proc.waitForFinished(45000))
        return false;
    return proc.exitCode() == 0;
}

bool verifyDecodesCleanly(const QString &path, int *decodedVideoFrames, int *decodedAudioFrames,
                          QString *errOut = nullptr)
{
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, path.toUtf8().constData(), nullptr, nullptr) < 0) {
        if (errOut)
            *errOut = QStringLiteral("avformat_open_input failed");
        return false;
    }
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        if (errOut)
            *errOut = QStringLiteral("avformat_find_stream_info failed");
        return false;
    }

    const int vIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const int aIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (vIdx < 0) {
        avformat_close_input(&fmt);
        if (errOut)
            *errOut = QStringLiteral("missing video stream");
        return false;
    }

    auto openDec = [&](int idx) -> AVCodecContext * {
        if (idx < 0)
            return nullptr;
        const AVCodecParameters *par = fmt->streams[idx]->codecpar;
        const AVCodec *dec = avcodec_find_decoder(par->codec_id);
        if (!dec)
            return nullptr;
        AVCodecContext *c = avcodec_alloc_context3(dec);
        if (!c)
            return nullptr;
        avcodec_parameters_to_context(c, par);
        if (avcodec_open2(c, dec, nullptr) < 0) {
            avcodec_free_context(&c);
            return nullptr;
        }
        return c;
    };

    AVCodecContext *vctx = openDec(vIdx);
    AVCodecContext *actx = openDec(aIdx);
    if (!vctx) {
        if (actx)
            avcodec_free_context(&actx);
        avformat_close_input(&fmt);
        if (errOut)
            *errOut = QStringLiteral("failed to open video decoder");
        return false;
    }

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    int vFrames = 0;
    int aFrames = 0;
    int64_t lastVDts = AV_NOPTS_VALUE;
    int64_t lastPts = AV_NOPTS_VALUE;
    bool ok = true;

    const bool isMkv = path.endsWith(QLatin1String(".mkv"), Qt::CaseInsensitive);
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == vIdx) {
            if (!isMkv && pkt->dts != AV_NOPTS_VALUE) {
                if (lastVDts != AV_NOPTS_VALUE && pkt->dts <= lastVDts) {
                    ok = false;
                    if (errOut)
                        *errOut = QStringLiteral("Non-monotonic video DTS %1 <= %2")
                                      .arg(pkt->dts).arg(lastVDts);
                    av_packet_unref(pkt);
                    break;
                }
                lastVDts = pkt->dts;
            }
            const int sr = avcodec_send_packet(vctx, pkt);
            if (sr < 0) {
                char ebuf[AV_ERROR_MAX_STRING_SIZE] = {};
                av_strerror(sr, ebuf, sizeof(ebuf));
                ok = false;
                if (errOut)
                    *errOut = QStringLiteral("avcodec_send_packet(video) failed: %1")
                                  .arg(QString::fromUtf8(ebuf));
                av_packet_unref(pkt);
                break;
            }
            while (true) {
                const int r = avcodec_receive_frame(vctx, frm);
                if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
                    break;
                if (r < 0) {
                    ok = false;
                    if (errOut)
                        *errOut = QStringLiteral("avcodec_receive_frame(video) error");
                    break;
                }
                if (frm->pts != AV_NOPTS_VALUE && lastPts != AV_NOPTS_VALUE && frm->pts < lastPts) {
                    ok = false;
                    if (errOut)
                        *errOut = QStringLiteral("Non-monotonic decoded PTS %1 < %2")
                                      .arg(frm->pts).arg(lastPts);
                    av_frame_unref(frm);
                    break;
                }
                if (frm->pts != AV_NOPTS_VALUE)
                    lastPts = frm->pts;
                ++vFrames;
                av_frame_unref(frm);
            }
            if (!ok) {
                av_packet_unref(pkt);
                break;
            }
        } else if (actx && pkt->stream_index == aIdx) {
            if (avcodec_send_packet(actx, pkt) < 0) {
                ok = false;
                if (errOut)
                    *errOut = QStringLiteral("avcodec_send_packet(audio) failed");
                av_packet_unref(pkt);
                break;
            }
            while (avcodec_receive_frame(actx, frm) >= 0) {
                ++aFrames;
                av_frame_unref(frm);
            }
        }
        av_packet_unref(pkt);
    }

    if (ok) {
        avcodec_send_packet(vctx, nullptr);
        while (true) {
            const int r = avcodec_receive_frame(vctx, frm);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
                break;
            if (r < 0) {
                ok = false;
                break;
            }
            ++vFrames;
            av_frame_unref(frm);
        }
        if (actx) {
            avcodec_send_packet(actx, nullptr);
            while (avcodec_receive_frame(actx, frm) >= 0) {
                ++aFrames;
                av_frame_unref(frm);
            }
        }
    }

    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&vctx);
    if (actx)
        avcodec_free_context(&actx);
    avformat_close_input(&fmt);

    if (decodedVideoFrames)
        *decodedVideoFrames = vFrames;
    if (decodedAudioFrames)
        *decodedAudioFrames = aFrames;
    return ok;
}

drift::MediaAsset registerVideoAsset(drift::Project &project, const QString &path, const QString &id)
{
    const MediaInfo mi = MediaProbe::probe(path);
    drift::MediaAsset a;
    a.id = id;
    a.path = path;
    a.kind = drift::MediaKind::Video;
    a.width = 128;
    a.height = 72;
    a.fps = 24.0;
    a.durationUs = mi.durationUs;
    for (const StreamInfo &s : mi.streams) {
        if (s.type == StreamInfo::Type::Video && !s.attachedPicture) {
            a.codecName = s.codecName;
            if (s.width > 0)
                a.width = s.width;
            if (s.height > 0)
                a.height = s.height;
            if (s.fps > 0.0)
                a.fps = s.fps;
        }
    }
    project.addAsset(a);
    return a;
}

} // namespace

class SmartRenderTest : public QObject
{
    Q_OBJECT

private slots:
    void h264MidGopSmartRenderDecodesCleanly();
    void h264SmartRenderWithModifiedMiddleClip();
    void hevcMidGopSmartRenderDecodesCleanly();
    void hardwareCodecAndDisabledGuards();
};

void SmartRenderTest::h264MidGopSmartRenderDecodesCleanly()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg executable not found");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("src_h264.mp4"));
    if (!makeClip(ffmpeg, src, QStringLiteral("libx264"), 128, 72, 24, 4.0, 24))
        QSKIP("ffmpeg libx264/aac clip generation unavailable");

    drift::Project proj;
    proj.setResolution(128, 72);
    proj.setFps(24);
    const drift::MediaAsset a = registerVideoAsset(proj, src, QStringLiteral("a1"));

    drift::Track vt;
    vt.id = QStringLiteral("v1");
    vt.type = drift::TrackType::Video;

    drift::Clip c;
    c.id = QStringLiteral("c1");
    c.assetId = a.id;
    c.type = drift::ClipType::Video;
    c.path = a.path;
    c.timelineStart = 0;
    c.timelineDuration = drift::secondsToUs(3.0);
    c.srcIn = drift::secondsToUs(0.5);
    c.srcOut = drift::secondsToUs(3.5);
    vt.clips.append(c);
    proj.tracks().append(vt);

    ExportSettings settings;
    settings.videoCodecId = QStringLiteral("h264");
    settings.crf = 23;
    settings.videoPreset = QStringLiteral("ultrafast");
    settings.smartRender = true;

    const drift::SmartRenderPlan plan = drift::analyzeSmartRender(proj, settings);
    QVERIFY2(plan.eligible, qPrintable(plan.reasons.join(QLatin1String("; "))));
    QVERIFY(plan.isLongGop);
    QCOMPARE(plan.codecFamily, QStringLiteral("h264"));
    QCOMPARE(plan.copiedGopCount, 2);
    QCOMPARE(plan.reencodedBoundaryGopCount, 2);
    QVERIFY(plan.copiedPercent > 60.0 && plan.copiedPercent < 75.0);

    // Export to MKV and verify Matroska in-band SPS/PPS splicing.
    const QString outMkv = dir.filePath(QStringLiteral("out_smart.mkv"));
    const auto mkvRes = Exporter::run(proj, settings, outMkv);
    QVERIFY2(mkvRes.has_value(), mkvRes ? "" : qPrintable(mkvRes.error()));
    QString err;
    int vMkv = 0;
    QVERIFY2(verifyDecodesCleanly(outMkv, &vMkv, nullptr, &err), qPrintable(err));
    QCOMPARE(vMkv, 72);

    // Export to MP4 and verify every frame decodes cleanly.
    const QString outMp4 = dir.filePath(QStringLiteral("out_smart.mp4"));
    const auto mp4Res = Exporter::run(proj, settings, outMp4);
    QVERIFY2(mp4Res.has_value(), mp4Res ? "" : qPrintable(mp4Res.error()));
    int vFrames = 0;
    int aFrames = 0;
    QVERIFY2(verifyDecodesCleanly(outMp4, &vFrames, &aFrames, &err), qPrintable(err));
    QCOMPARE(vFrames, 72);
    QVERIFY(aFrames > 0);
}

void SmartRenderTest::h264SmartRenderWithModifiedMiddleClip()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg executable not found");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("src_multi.mp4"));
    if (!makeClip(ffmpeg, src, QStringLiteral("libx264"), 128, 72, 24, 3.0, 24, 523))
        QSKIP("ffmpeg libx264/aac clip generation unavailable");

    drift::Project proj;
    proj.setResolution(128, 72);
    proj.setFps(24);
    const drift::MediaAsset a = registerVideoAsset(proj, src, QStringLiteral("a1"));

    drift::Track vt;
    vt.id = QStringLiteral("v1");
    vt.type = drift::TrackType::Video;

    drift::Clip c1;
    c1.id = QStringLiteral("c1");
    c1.assetId = a.id;
    c1.type = drift::ClipType::Video;
    c1.path = a.path;
    c1.timelineStart = 0;
    c1.timelineDuration = drift::secondsToUs(2.0);
    c1.srcIn = 0;
    c1.srcOut = drift::secondsToUs(2.0);

    drift::Clip c2;
    c2.id = QStringLiteral("c2");
    c2.assetId = a.id;
    c2.type = drift::ClipType::Video;
    c2.path = a.path;
    c2.timelineStart = drift::secondsToUs(2.0);
    c2.timelineDuration = drift::secondsToUs(1.0);
    c2.srcIn = 0;
    c2.srcOut = drift::secondsToUs(1.0);
    drift::Effect fx;
    fx.name = QStringLiteral("color.grade");
    fx.enabled = true;
    c2.effects.append(fx);

    drift::Clip c3;
    c3.id = QStringLiteral("c3");
    c3.assetId = a.id;
    c3.type = drift::ClipType::Video;
    c3.path = a.path;
    c3.timelineStart = drift::secondsToUs(3.0);
    c3.timelineDuration = drift::secondsToUs(2.0);
    c3.srcIn = drift::secondsToUs(0.5);
    c3.srcOut = drift::secondsToUs(2.5);

    vt.clips << c1 << c2 << c3;
    proj.tracks().append(vt);

    ExportSettings settings;
    settings.videoCodecId = QStringLiteral("h264");
    settings.crf = 23;
    settings.videoPreset = QStringLiteral("ultrafast");
    settings.smartRender = true;

    const drift::SmartRenderPlan plan = drift::analyzeSmartRender(proj, settings);
    QVERIFY2(plan.eligible, qPrintable(plan.reasons.join(QLatin1String("; "))));
    QCOMPARE(plan.copiedSegmentCount, 2);
    QCOMPARE(plan.copiedGopCount, 3); // 2 GOPs from c1 + 1 GOP from c3

    const QString outMp4 = dir.filePath(QStringLiteral("out_mixed.mp4"));
    const auto res = Exporter::run(proj, settings, outMp4);
    QVERIFY2(res.has_value(), res ? "" : qPrintable(res.error()));
    QString err;
    int vFrames = 0;
    QVERIFY2(verifyDecodesCleanly(outMp4, &vFrames, nullptr, &err), qPrintable(err));
    QCOMPARE(vFrames, 120);
}

void SmartRenderTest::hevcMidGopSmartRenderDecodesCleanly()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg executable not found");
    if (!avcodec_find_encoder_by_name("libx265") || !avcodec_find_decoder(AV_CODEC_ID_HEVC))
        QSKIP("libx265 encoder or HEVC decoder not available");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("src_hevc.mp4"));
    if (!makeClip(ffmpeg, src, QStringLiteral("libx265"), 128, 72, 24, 4.0, 24))
        QSKIP("ffmpeg libx265 clip generation failed");

    drift::Project proj;
    proj.setResolution(128, 72);
    proj.setFps(24);
    const drift::MediaAsset a = registerVideoAsset(proj, src, QStringLiteral("a1"));

    drift::Track vt;
    vt.id = QStringLiteral("v1");
    vt.type = drift::TrackType::Video;

    drift::Clip c;
    c.id = QStringLiteral("c1");
    c.assetId = a.id;
    c.type = drift::ClipType::Video;
    c.path = a.path;
    c.timelineStart = 0;
    c.timelineDuration = drift::secondsToUs(3.0);
    c.srcIn = drift::secondsToUs(0.5);
    c.srcOut = drift::secondsToUs(3.5);
    vt.clips.append(c);
    proj.tracks().append(vt);

    ExportSettings settings;
    settings.videoCodecId = QStringLiteral("h265");
    settings.crf = 28;
    settings.videoPreset = QStringLiteral("ultrafast");
    settings.smartRender = true;

    const drift::SmartRenderPlan plan = drift::analyzeSmartRender(proj, settings);
    QVERIFY2(plan.eligible, qPrintable(plan.reasons.join(QLatin1String("; "))));
    QVERIFY(plan.isLongGop);
    QCOMPARE(plan.codecFamily, QStringLiteral("hevc"));
    QCOMPARE(plan.copiedGopCount, 2);

    const QString outMp4 = dir.filePath(QStringLiteral("out_hevc.mp4"));
    const auto res = Exporter::run(proj, settings, outMp4);
    QVERIFY2(res.has_value(), res ? "" : qPrintable(res.error()));
    QString err;
    int vFrames = 0;
    QVERIFY2(verifyDecodesCleanly(outMp4, &vFrames, nullptr, &err), qPrintable(err));
    QCOMPARE(vFrames, 72);
}

void SmartRenderTest::hardwareCodecAndDisabledGuards()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg executable not found");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("src_hw.mp4"));
    if (!makeClip(ffmpeg, src, QStringLiteral("libx264"), 128, 72, 24, 2.0, 24))
        QSKIP("ffmpeg libx264/aac clip generation unavailable");

    drift::Project proj;
    proj.setResolution(128, 72);
    proj.setFps(24);
    const drift::MediaAsset a = registerVideoAsset(proj, src, QStringLiteral("a1"));

    drift::Track vt;
    vt.id = QStringLiteral("v1");
    vt.type = drift::TrackType::Video;
    drift::Clip c;
    c.id = QStringLiteral("c1");
    c.assetId = a.id;
    c.type = drift::ClipType::Video;
    c.path = a.path;
    c.timelineStart = 0;
    c.timelineDuration = drift::secondsToUs(2.0);
    c.srcIn = 0;
    c.srcOut = drift::secondsToUs(2.0);
    vt.clips.append(c);
    proj.tracks().append(vt);

    ExportSettings nvencSettings;
    nvencSettings.videoCodecId = QStringLiteral("h264_nvenc");
    nvencSettings.smartRender = true;
    const drift::SmartRenderPlan hwPlan = drift::analyzeSmartRender(proj, nvencSettings);
    QVERIFY(hwPlan.eligible);
    QVERIFY(hwPlan.usesSoftwareBoundaryEncoder);
    QCOMPARE(hwPlan.codecFamily, QStringLiteral("h264"));

    ExportSettings disabledSettings;
    disabledSettings.videoCodecId = QStringLiteral("h264");
    disabledSettings.smartRender = false;
    const drift::SmartRenderPlan disabledPlan = drift::analyzeSmartRender(proj, disabledSettings);
    QVERIFY(!disabledPlan.eligible);
}

QTEST_MAIN(SmartRenderTest)
#include "tst_smart_render.moc"
