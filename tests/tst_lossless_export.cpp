#include <QtTest>

#include <QDir>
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
#include "engine/encode/export/LosslessExporter.h"

namespace {

bool makeH264AacClip(const QString &ffmpeg, const QString &path, int width, int height,
                     int fps, double durationSec, int gopFrames, int freqHz = 440)
{
    QProcess proc;
    proc.start(ffmpeg,
               {QStringLiteral("-y"),
                QStringLiteral("-f"), QStringLiteral("lavfi"),
                QStringLiteral("-i"),
                QStringLiteral("testsrc=size=%1x%2:rate=%3:duration=%4")
                    .arg(width).arg(height).arg(fps).arg(durationSec, 0, 'f', 2),
                QStringLiteral("-f"), QStringLiteral("lavfi"),
                QStringLiteral("-i"),
                QStringLiteral("sine=frequency=%1:sample_rate=48000:duration=%2")
                    .arg(freqHz).arg(durationSec, 0, 'f', 2),
                QStringLiteral("-c:v"), QStringLiteral("libx264"),
                QStringLiteral("-profile:v"), QStringLiteral("main"),
                QStringLiteral("-bf"), QStringLiteral("2"),
                QStringLiteral("-g"), QString::number(gopFrames),
                QStringLiteral("-keyint_min"), QString::number(gopFrames),
                QStringLiteral("-sc_threshold"), QStringLiteral("0"),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                QStringLiteral("-c:a"), QStringLiteral("aac"),
                QStringLiteral("-b:a"), QStringLiteral("128k"),
                path});
    if (!proc.waitForFinished(30000))
        return false;
    return proc.exitCode() == 0;
}

bool verifyDecodesCleanly(const QString &path, int *decodedVideoFrames, int *decodedAudioFrames,
                          int *chapterCount)
{
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, path.toUtf8().constData(), nullptr, nullptr) < 0)
        return false;
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        return false;
    }
    if (chapterCount)
        *chapterCount = int(fmt->nb_chapters);

    const int vIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const int aIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (vIdx < 0) {
        avformat_close_input(&fmt);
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
        return false;
    }

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    int vFrames = 0;
    int aFrames = 0;
    int64_t lastVDts = AV_NOPTS_VALUE;
    int64_t lastADts = AV_NOPTS_VALUE;
    bool ok = true;

    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == vIdx) {
            if (pkt->dts != AV_NOPTS_VALUE) {
                if (lastVDts != AV_NOPTS_VALUE && pkt->dts <= lastVDts)
                    ok = false;
                lastVDts = pkt->dts;
            }
            if (avcodec_send_packet(vctx, pkt) < 0) {
                ok = false;
                av_packet_unref(pkt);
                break;
            }
            while (avcodec_receive_frame(vctx, frm) >= 0) {
                ++vFrames;
                av_frame_unref(frm);
            }
        } else if (actx && pkt->stream_index == aIdx) {
            if (pkt->dts != AV_NOPTS_VALUE) {
                if (lastADts != AV_NOPTS_VALUE && pkt->dts <= lastADts)
                    ok = false;
                lastADts = pkt->dts;
            }
            if (avcodec_send_packet(actx, pkt) < 0) {
                ok = false;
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
        while (avcodec_receive_frame(vctx, frm) >= 0) {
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
    return ok && vFrames > 0;
}

void addSingleVideoTrackClip(drift::Project &project, const QString &assetId,
                             const QString &path, drift::TimeUs tlStart,
                             drift::TimeUs srcIn, drift::TimeUs srcOut,
                             int width = 128, int height = 72, double fps = 24.0)
{
    if (!project.assets().contains(assetId)) {
        drift::MediaAsset asset;
        asset.id = assetId;
        asset.name = QFileInfo(path).fileName();
        asset.path = path;
        asset.kind = drift::MediaKind::Video;
        asset.width = width;
        asset.height = height;
        asset.fps = fps;
        asset.hasAudio = true;
        asset.hasAudioKnown = true;
        project.assets().insert(assetId, asset);
        project.assetOrder().append(assetId);
    }
    drift::Clip clip;
    clip.id = QStringLiteral("clip-%1-%2").arg(assetId).arg(tlStart);
    clip.name = QFileInfo(path).fileName();
    clip.assetId = assetId;
    clip.path = path;
    clip.type = drift::ClipType::Video;
    clip.timelineStart = tlStart;
    clip.srcIn = srcIn;
    clip.srcOut = srcOut;
    clip.timelineDuration = srcOut - srcIn;
    project.tracks()[0].clips.append(clip);
}

} // namespace

class TestLosslessExport : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void multiSegmentH264StreamCopyWithBFrames();
    void keyframeCutModesPreviousNextStrict();
    void audioEditedFallsBackToMixedAudioWithLosslessVideo();
    void incompatibilityRejection();
};

void TestLosslessExport::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void TestLosslessExport::multiSegmentH264StreamCopyWithBFrames()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg unavailable");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("source_3s.mp4"));
    if (!makeH264AacClip(ffmpeg, src, 128, 72, 24, 3.0, 12))
        QSKIP("libx264/aac unavailable in ffmpeg");

    drift::Project project;
    project.resetToDefaultTimeline();
    project.setResolution(128, 72);
    project.setFps(24);
    // Keep [0.0..1.0s] and [2.0..3.0s], removing middle 1.0s; also leave a timeline gap to test concat.
    addSingleVideoTrackClip(project, QStringLiteral("v1"), src, 0, 0, 1'000'000);
    addSingleVideoTrackClip(project, QStringLiteral("v1"), src, 1'500'000, 2'000'000, 3'000'000);

    project.regions().append({QStringLiteral("r1"), 0, 1'000'000, QStringLiteral("Part 1"), QString()});
    project.regions().append({QStringLiteral("r2"), 1'500'000, 2'500'000, QStringLiteral("Part 2"), QString()});

    ExportSettings settings = Exporter::defaultSettings();
    settings.streamCopy = true;
    settings.keyframeCutMode = QStringLiteral("previous");
    settings.embedChapters = true;

    const drift::LosslessCutPlan plan = drift::LosslessExporter::analyze(project, settings);
    QVERIFY2(plan.eligible, qPrintable(plan.reasons.join(QStringLiteral("; "))));
    QVERIFY(plan.streamCopyAudio);
    QVERIFY(plan.hasAudio);
    QCOMPARE(plan.segments.size(), 2);
    QCOMPARE(plan.container, QStringLiteral("mp4"));
    QVERIFY(plan.closesTimelineGaps);

    const QString outMp4 = dir.filePath(QStringLiteral("cut_concat.mp4"));
    const auto mp4Res = Exporter::run(project, settings, outMp4);
    QVERIFY2(mp4Res.has_value(), mp4Res ? "" : qPrintable(mp4Res.error()));
    QVERIFY(QFileInfo::exists(outMp4));

    int vFrames = 0;
    int aFrames = 0;
    int chapters = 0;
    QVERIFY(verifyDecodesCleanly(outMp4, &vFrames, &aFrames, &chapters));
    QVERIFY2(vFrames >= 46 && vFrames <= 50, qPrintable(QString::number(vFrames)));
    QVERIFY(aFrames > 0);
    QCOMPARE(chapters, 2);

    const MediaInfo probed = MediaProbe::probe(outMp4);
    QVERIFY(probed.ok);
    QVERIFY(std::abs(probed.durationUs - 2'000'000) < 120'000);

    // Also test MKV muxer path.
    const QString outMkv = dir.filePath(QStringLiteral("cut_concat.mkv"));
    const auto mkvRes = Exporter::run(project, settings, outMkv);
    QVERIFY2(mkvRes.has_value(), mkvRes ? "" : qPrintable(mkvRes.error()));
    int mkvFrames = 0;
    int mkvChapters = 0;
    QVERIFY(verifyDecodesCleanly(outMkv, &mkvFrames, nullptr, &mkvChapters));
    QCOMPARE(mkvFrames, vFrames);
    QCOMPARE(mkvChapters, 2);
}

void TestLosslessExport::keyframeCutModesPreviousNextStrict()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg unavailable");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("gop_1s.mp4"));
    // 24 fps, gop=24 -> keyframes at 0.0s, 1.0s, 2.0s.
    if (!makeH264AacClip(ffmpeg, src, 128, 72, 24, 3.0, 24))
        QSKIP("libx264/aac unavailable in ffmpeg");

    drift::Project project;
    project.resetToDefaultTimeline();
    project.setResolution(128, 72);
    project.setFps(24);
    // Mid-GOP In-point at 0.50s (between 0.0s and 1.0s keyframes).
    addSingleVideoTrackClip(project, QStringLiteral("v1"), src, 0, 500'000, 2'500'000);

    ExportSettings strictSettings = Exporter::defaultSettings();
    strictSettings.streamCopy = true;
    strictSettings.keyframeCutMode = QStringLiteral("strict");
    const drift::LosslessCutPlan strictPlan = drift::LosslessExporter::analyze(project, strictSettings);
    QVERIFY(!strictPlan.eligible);
    QVERIFY(!strictPlan.reasons.isEmpty());

    ExportSettings prevSettings = strictSettings;
    prevSettings.keyframeCutMode = QStringLiteral("previous");
    const drift::LosslessCutPlan prevPlan = drift::LosslessExporter::analyze(project, prevSettings);
    QVERIFY(prevPlan.eligible);
    QCOMPARE(prevPlan.snappedCutCount, 1);
    QVERIFY(prevPlan.segments.constFirst().actualSrcInUs <= 50'000); // snapped back to ~0.0s

    ExportSettings nextSettings = strictSettings;
    nextSettings.keyframeCutMode = QStringLiteral("next");
    const drift::LosslessCutPlan nextPlan = drift::LosslessExporter::analyze(project, nextSettings);
    QVERIFY(nextPlan.eligible);
    QCOMPARE(nextPlan.snappedCutCount, 1);
    QVERIFY(std::abs(nextPlan.segments.constFirst().actualSrcInUs - 1'000'000) < 50'000); // snapped forward to ~1.0s
}

void TestLosslessExport::audioEditedFallsBackToMixedAudioWithLosslessVideo()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg unavailable");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("hybrid_src.mp4"));
    if (!makeH264AacClip(ffmpeg, src, 128, 72, 24, 2.0, 12))
        QSKIP("libx264/aac unavailable in ffmpeg");

    drift::Project project;
    project.resetToDefaultTimeline();
    project.setResolution(128, 72);
    project.setFps(24);
    addSingleVideoTrackClip(project, QStringLiteral("v1"), src, 0, 0, 2'000'000);
    // Modify audio via volume change on track -> video stays stream-copied, audio mixes & re-encodes.
    project.tracks()[0].volume = 0.5;

    ExportSettings settings = Exporter::defaultSettings();
    settings.streamCopy = true;
    const drift::LosslessCutPlan plan = drift::LosslessExporter::analyze(project, settings);
    QVERIFY2(plan.eligible, qPrintable(plan.reasons.join(QStringLiteral("; "))));
    QVERIFY(!plan.streamCopyAudio);
    QVERIFY(plan.hasAudio);

    const QString outMp4 = dir.filePath(QStringLiteral("hybrid_out.mp4"));
    const auto res = Exporter::run(project, settings, outMp4);
    QVERIFY2(res.has_value(), res ? "" : qPrintable(res.error()));
    int vFrames = 0;
    int aFrames = 0;
    QVERIFY(verifyDecodesCleanly(outMp4, &vFrames, &aFrames, nullptr));
    QVERIFY(vFrames >= 46);
    QVERIFY(aFrames > 0);
}

void TestLosslessExport::incompatibilityRejection()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg unavailable");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString srcA = dir.filePath(QStringLiteral("a_128.mp4"));
    const QString srcB = dir.filePath(QStringLiteral("b_160.mp4"));
    if (!makeH264AacClip(ffmpeg, srcA, 128, 72, 24, 1.0, 12)
        || !makeH264AacClip(ffmpeg, srcB, 160, 90, 24, 1.0, 12))
        QSKIP("libx264/aac unavailable in ffmpeg");

    ExportSettings settings = Exporter::defaultSettings();
    settings.streamCopy = true;

    // 1. Speed != 1.0 rejected
    {
        drift::Project p;
        p.resetToDefaultTimeline();
        p.setResolution(128, 72);
        p.setFps(24);
        addSingleVideoTrackClip(p, QStringLiteral("a"), srcA, 0, 0, 1'000'000);
        p.tracks()[0].clips[0].speed = 1.5;
        const auto plan = drift::LosslessExporter::analyze(p, settings);
        QVERIFY(!plan.eligible);
        QVERIFY(!plan.reasons.isEmpty());
    }

    // 2. Effect rejected
    {
        drift::Project p;
        p.resetToDefaultTimeline();
        p.setResolution(128, 72);
        p.setFps(24);
        addSingleVideoTrackClip(p, QStringLiteral("a"), srcA, 0, 0, 1'000'000);
        drift::Effect fx;
        fx.name = QStringLiteral("Color Grade");
        fx.catalogId = QStringLiteral("color.grade");
        p.tracks()[0].clips[0].effects.append(fx);
        const auto plan = drift::LosslessExporter::analyze(p, settings);
        QVERIFY(!plan.eligible);
    }

    // 3. Mismatched resolution rejected
    {
        drift::Project p;
        p.resetToDefaultTimeline();
        p.setResolution(128, 72);
        p.setFps(24);
        addSingleVideoTrackClip(p, QStringLiteral("a"), srcA, 0, 0, 1'000'000, 128, 72);
        addSingleVideoTrackClip(p, QStringLiteral("b"), srcB, 1'000'000, 0, 1'000'000, 160, 90);
        const auto plan = drift::LosslessExporter::analyze(p, settings);
        QVERIFY(!plan.eligible);
    }
}

QTEST_MAIN(TestLosslessExport)
#include "tst_lossless_export.moc"
