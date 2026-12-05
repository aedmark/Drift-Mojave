#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cstring>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
}

#include "engine/decode/probe/GopIndex.h"

namespace {

bool encodeSyntheticVideo(const QString &outPath, AVCodecID codecId, const char *preferredName,
                          int width, int height, int fps, int frameCount, int gopSize, int maxBFrames)
{
    const AVCodec *codec = preferredName ? avcodec_find_encoder_by_name(preferredName) : nullptr;
    if (!codec)
        codec = avcodec_find_encoder(codecId);
    if (!codec)
        return false;

    AVFormatContext *fmt = nullptr;
    if (avformat_alloc_output_context2(&fmt, nullptr, nullptr, outPath.toUtf8().constData()) < 0 || !fmt)
        return false;

    AVStream *stream = avformat_new_stream(fmt, nullptr);
    if (!stream) {
        avformat_free_context(fmt);
        return false;
    }

    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        avformat_free_context(fmt);
        return false;
    }

    ctx->codec_id = codec->id;
    ctx->width = width;
    ctx->height = height;
    ctx->time_base = AVRational{1, fps};
    ctx->framerate = AVRational{fps, 1};
    ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    ctx->gop_size = gopSize;
    ctx->max_b_frames = maxBFrames;
    ctx->bit_rate = 400000;
    if (fmt->oformat->flags & AVFMT_GLOBALHEADER)
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    if (codec->id == AV_CODEC_ID_H264)
        av_opt_set(ctx->priv_data, "preset", "ultrafast", 0);

    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        avformat_free_context(fmt);
        return false;
    }

    if (avcodec_parameters_from_context(stream->codecpar, ctx) < 0) {
        avcodec_free_context(&ctx);
        avformat_free_context(fmt);
        return false;
    }
    stream->time_base = ctx->time_base;
    stream->avg_frame_rate = ctx->framerate;
    stream->r_frame_rate = ctx->framerate;

    if (!(fmt->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&fmt->pb, outPath.toUtf8().constData(), AVIO_FLAG_WRITE) < 0) {
            avcodec_free_context(&ctx);
            avformat_free_context(fmt);
            return false;
        }
    }

    if (avformat_write_header(fmt, nullptr) < 0) {
        if (!(fmt->oformat->flags & AVFMT_NOFILE))
            avio_closep(&fmt->pb);
        avcodec_free_context(&ctx);
        avformat_free_context(fmt);
        return false;
    }

    AVFrame *frame = av_frame_alloc();
    frame->format = ctx->pix_fmt;
    frame->width = width;
    frame->height = height;
    if (av_frame_get_buffer(frame, 0) < 0) {
        av_frame_free(&frame);
        avcodec_free_context(&ctx);
        avformat_free_context(fmt);
        return false;
    }

    AVPacket *pkt = av_packet_alloc();
    auto drain = [&]() -> bool {
        while (true) {
            const int rc = avcodec_receive_packet(ctx, pkt);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF)
                return true;
            if (rc < 0)
                return false;
            av_packet_rescale_ts(pkt, ctx->time_base, stream->time_base);
            pkt->stream_index = stream->index;
            if (av_interleaved_write_frame(fmt, pkt) < 0) {
                av_packet_unref(pkt);
                return false;
            }
            av_packet_unref(pkt);
        }
    };

    bool ok = true;
    for (int i = 0; i < frameCount; ++i) {
        if (av_frame_make_writable(frame) < 0) {
            ok = false;
            break;
        }
        // Varying spatial pattern per frame encourages realistic I/P/B choices.
        for (int y = 0; y < height; ++y) {
            uint8_t *row = frame->data[0] + y * frame->linesize[0];
            for (int x = 0; x < width; ++x)
                row[x] = uint8_t((x * 7 + y * 5 + i * 29) & 0xFF);
        }
        for (int y = 0; y < height / 2; ++y) {
            std::memset(frame->data[1] + y * frame->linesize[1], 128 + ((i * 5) & 31), size_t(width / 2));
            std::memset(frame->data[2] + y * frame->linesize[2], 128 - ((i * 3) & 31), size_t(width / 2));
        }
        frame->pts = i;
        if (avcodec_send_frame(ctx, frame) < 0 || !drain()) {
            ok = false;
            break;
        }
    }

    if (ok) {
        avcodec_send_frame(ctx, nullptr);
        ok = drain();
    }
    av_write_trailer(fmt);

    av_packet_free(&pkt);
    av_frame_free(&frame);
    if (!(fmt->oformat->flags & AVFMT_NOFILE))
        avio_closep(&fmt->pb);
    avcodec_free_context(&ctx);
    avformat_free_context(fmt);
    return ok;
}

struct DecodedType {
    drift::TimeUs ptsUs = 0;
    drift::GopFrameType type = drift::GopFrameType::Unknown;
};

QVector<DecodedType> decodeGroundTruthTypes(const QString &path)
{
    QVector<DecodedType> out;
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, path.toUtf8().constData(), nullptr, nullptr) < 0)
        return out;
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        return out;
    }
    const int videoIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (videoIdx < 0) {
        avformat_close_input(&fmt);
        return out;
    }
    AVStream *st = fmt->streams[videoIdx];
    const AVCodec *dec = avcodec_find_decoder(st->codecpar->codec_id);
    AVCodecContext *ctx = avcodec_alloc_context3(dec);
    avcodec_parameters_to_context(ctx, st->codecpar);
    if (avcodec_open2(ctx, dec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        avformat_close_input(&fmt);
        return out;
    }

    const int64_t startTs = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();

    auto mapPict = [](AVPictureType t) {
        switch (t) {
        case AV_PICTURE_TYPE_I:
            return drift::GopFrameType::I;
        case AV_PICTURE_TYPE_P:
            return drift::GopFrameType::P;
        case AV_PICTURE_TYPE_B:
            return drift::GopFrameType::B;
        default:
            return drift::GopFrameType::Unknown;
        }
    };

    auto drainFrames = [&]() {
        while (avcodec_receive_frame(ctx, frm) >= 0) {
            const int64_t raw = frm->pts != AV_NOPTS_VALUE ? frm->pts : frm->best_effort_timestamp;
            const drift::TimeUs ptsUs = av_rescale_q(raw - startTs, st->time_base, {1, drift::kUsPerSecond});
            out.append({ptsUs, mapPict(frm->pict_type)});
            av_frame_unref(frm);
        }
    };

    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == videoIdx) {
            if (avcodec_send_packet(ctx, pkt) >= 0)
                drainFrames();
        }
        av_packet_unref(pkt);
    }
    avcodec_send_packet(ctx, nullptr);
    drainFrames();

    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);

    std::sort(out.begin(), out.end(), [](const DecodedType &a, const DecodedType &b) {
        return a.ptsUs < b.ptsUs;
    });
    return out;
}

} // namespace

class TestGopIndex : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void packetClassifierUnitChecks();
    void h264LongGopMatchesDecodedFrames();
    void mpeg2LongGopMatchesDecodedFrames();
    void intraOnlyCodecSetsSingleFrameGops();
    void queriesAndCutSafety();
    void diskCacheRoundTripAndInvalidation();
};

void TestGopIndex::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void TestGopIndex::packetClassifierUnitChecks()
{
    using drift::GopFrameType;
    using drift::classifyVideoPacket;

    // 1. H.264 Annex-B IDR slice: NAL type 5, first_mb_in_slice=0 (1), slice_type=2 (I -> ue=2 -> 011) => 10110000 = 0xB0
    {
        const uint8_t pkt[] = {0x00, 0x00, 0x00, 0x01, 0x65, 0xB0, 0x00};
        GopFrameType type = GopFrameType::Unknown;
        bool isIdr = false;
        bool disp = false;
        classifyVideoPacket(AV_CODEC_ID_H264, pkt, int(sizeof(pkt)), AV_PKT_FLAG_KEY, 0, false,
                            0, AV_NOPTS_VALUE, &type, &isIdr, &disp);
        QCOMPARE(type, GopFrameType::I);
        QVERIFY(isIdr);
        QVERIFY(!disp);
    }

    // 2. H.264 AVCC P-slice (nalLengthSize=4): NAL type 1 (nal_ref_idc=2 -> 0x41), first_mb=0 (1), slice_type=0 (P -> 1) => 11000000 = 0xC0
    {
        const uint8_t pkt[] = {0x00, 0x00, 0x00, 0x03, 0x41, 0xC0, 0x00};
        GopFrameType type = GopFrameType::Unknown;
        bool isIdr = false;
        bool disp = false;
        classifyVideoPacket(AV_CODEC_ID_H264, pkt, int(sizeof(pkt)), 0, 4, false,
                            40000, 0, &type, &isIdr, &disp);
        QCOMPARE(type, GopFrameType::P);
        QVERIFY(!isIdr);
        QVERIFY(!disp);
    }

    // 3. H.264 AVCC non-ref B-slice (nal_ref_idc=0 -> 0x01), first_mb=0 (1), slice_type=1 (B -> ue=1 -> 010) => 10100000 = 0xA0
    {
        const uint8_t pkt[] = {0x00, 0x00, 0x00, 0x03, 0x01, 0xA0, 0x00};
        GopFrameType type = GopFrameType::Unknown;
        bool isIdr = false;
        bool disp = false;
        classifyVideoPacket(AV_CODEC_ID_H264, pkt, int(sizeof(pkt)), 0, 4, false,
                            20000, 40000, &type, &isIdr, &disp);
        QCOMPARE(type, GopFrameType::B);
        QVERIFY(!isIdr);
        QVERIFY(disp);
    }

    // 4. HEVC CRA_NUT (type 21 -> byte0 = 21<<1 = 42 = 0x2A) is I-frame but open-GOP (isIdr == false)
    {
        const uint8_t pkt[] = {0x00, 0x00, 0x01, 0x2A, 0x01, 0x00};
        GopFrameType type = GopFrameType::Unknown;
        bool isIdr = true;
        bool disp = false;
        classifyVideoPacket(AV_CODEC_ID_HEVC, pkt, int(sizeof(pkt)), AV_PKT_FLAG_KEY, 0, false,
                            0, AV_NOPTS_VALUE, &type, &isIdr, &disp);
        QCOMPARE(type, GopFrameType::I);
        QVERIFY(!isIdr);
    }

    // 5. HEVC IDR_W_RADL (type 19 -> byte0 = 19<<1 = 38 = 0x26) is closed IDR
    {
        const uint8_t pkt[] = {0x00, 0x00, 0x01, 0x26, 0x01, 0x00};
        GopFrameType type = GopFrameType::Unknown;
        bool isIdr = false;
        bool disp = false;
        classifyVideoPacket(AV_CODEC_ID_HEVC, pkt, int(sizeof(pkt)), AV_PKT_FLAG_KEY, 0, false,
                            0, AV_NOPTS_VALUE, &type, &isIdr, &disp);
        QCOMPARE(type, GopFrameType::I);
        QVERIFY(isIdr);
    }

    // 6. MPEG-2 picture start code (00 00 01 00), codingType=3 (B) in bits 5..3 of byte 5 (3 << 3 = 0x18)
    {
        const uint8_t pkt[] = {0x00, 0x00, 0x01, 0x00, 0x00, 0x18, 0x00};
        GopFrameType type = GopFrameType::Unknown;
        bool isIdr = false;
        bool disp = false;
        classifyVideoPacket(AV_CODEC_ID_MPEG2VIDEO, pkt, int(sizeof(pkt)), 0, 0, false,
                            20000, 40000, &type, &isIdr, &disp);
        QCOMPARE(type, GopFrameType::B);
        QVERIFY(!isIdr);
        QVERIFY(disp);
    }
}

void TestGopIndex::h264LongGopMatchesDecodedFrames()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("long_gop_h264.mp4"));
    if (!encodeSyntheticVideo(path, AV_CODEC_ID_H264, "libx264", 64, 64, 24, 36, 12, 2))
        QSKIP("H.264 encoder unavailable in this FFmpeg build");

    const QVector<DecodedType> truth = decodeGroundTruthTypes(path);
    QCOMPARE(truth.size(), 36);

    const drift::GopIndex idx = drift::buildGopIndex(path);
    QVERIFY2(idx.ok, qPrintable(idx.errorString));
    QCOMPARE(idx.frames.size(), truth.size());
    QVERIFY(!idx.isIntraOnly);
    QVERIFY(idx.gops.size() >= 3);
    QVERIFY(idx.hasBFrames);

    for (int i = 0; i < truth.size(); ++i) {
        QCOMPARE(idx.frames.at(i).type, truth.at(i).type);
        QCOMPARE(idx.frames.at(i).ptsUs, truth.at(i).ptsUs);
    }
    QVERIFY(idx.gops.constFirst().closedGop);
}

void TestGopIndex::mpeg2LongGopMatchesDecodedFrames()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("long_gop_mpeg2.mpg"));
    if (!encodeSyntheticVideo(path, AV_CODEC_ID_MPEG2VIDEO, "mpeg2video", 64, 64, 25, 36, 12, 2))
        QSKIP("MPEG-2 encoder unavailable in this FFmpeg build");

    const QVector<DecodedType> truth = decodeGroundTruthTypes(path);
    QCOMPARE(truth.size(), 36);

    const drift::GopIndex idx = drift::buildGopIndex(path);
    QVERIFY2(idx.ok, qPrintable(idx.errorString));
    QCOMPARE(idx.frames.size(), truth.size());
    QVERIFY(!idx.isIntraOnly);
    QVERIFY(idx.gops.size() >= 3);
    QVERIFY(idx.hasBFrames);

    int truthKeyframes = 0;
    for (int i = 0; i < truth.size(); ++i) {
        QCOMPARE(idx.frames.at(i).type, truth.at(i).type);
        if (truth.at(i).type == drift::GopFrameType::I)
            ++truthKeyframes;
    }
    QCOMPARE(idx.gops.size(), truthKeyframes);
}

void TestGopIndex::intraOnlyCodecSetsSingleFrameGops()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("intra_ffv1.mkv"));
    if (!encodeSyntheticVideo(path, AV_CODEC_ID_FFV1, "ffv1", 64, 64, 24, 12, 1, 0))
        QSKIP("FFV1 encoder unavailable in this FFmpeg build");

    const drift::GopIndex idx = drift::buildGopIndex(path);
    QVERIFY2(idx.ok, qPrintable(idx.errorString));
    QVERIFY(idx.isIntraOnly);
    QCOMPARE(idx.frames.size(), 12);
    QCOMPARE(idx.gops.size(), 12);
    QCOMPARE(idx.maxGopFrames, 1);
    for (const drift::GopFrame &f : idx.frames) {
        QCOMPARE(f.type, drift::GopFrameType::I);
        QVERIFY(f.isIdr);
        QVERIFY(f.isKey);
    }
}

void TestGopIndex::queriesAndCutSafety()
{
    drift::GopIndex idx;
    idx.ok = true;
    idx.avgFps = 25.0;
    for (int i = 0; i < 20; ++i) {
        drift::GopFrame f;
        f.ptsUs = i * 40000;
        f.dtsUs = f.ptsUs;
        f.durationUs = 40000;
        const bool isKey = (i % 10 == 0);
        f.type = isKey ? drift::GopFrameType::I : drift::GopFrameType::P;
        f.isKey = isKey;
        f.isIdr = isKey;
        idx.frames.append(f);
    }
    idx.gops.append({0, 10, 0, 400000, true, false});
    idx.gops.append({10, 10, 400000, 800000, true, false});

    QCOMPARE(idx.nearestKeyframeUs(0, drift::GopSearchDir::Next), std::optional<drift::TimeUs>(400000));
    QCOMPARE(idx.nearestKeyframeUs(400000, drift::GopSearchDir::Previous), std::optional<drift::TimeUs>(0));
    QCOMPARE(idx.nearestKeyframeUs(120000, drift::GopSearchDir::Nearest), std::optional<drift::TimeUs>(0));
    QCOMPARE(idx.nearestKeyframeUs(360000, drift::GopSearchDir::Nearest), std::optional<drift::TimeUs>(400000));
    QCOMPARE(idx.gopIndexAtUs(440000), std::optional<int>(1));
    QCOMPARE(idx.frameIndexAtUs(120000), std::optional<int>(3));
    QVERIFY(idx.isKeyframeCutSafe(400000, 20000, true));
    QVERIFY(!idx.isKeyframeCutSafe(200000, 20000, true));
}

void TestGopIndex::diskCacheRoundTripAndInvalidation()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("cached.mpg"));
    if (!encodeSyntheticVideo(path, AV_CODEC_ID_MPEG2VIDEO, "mpeg2video", 64, 64, 25, 24, 12, 2))
        QSKIP("MPEG-2 encoder unavailable in this FFmpeg build");

    const QFileInfo fiBefore(path);
    const QString cacheFile = drift::gopCachePath(path, fiBefore.size(), fiBefore.lastModified().toMSecsSinceEpoch());
    QFile::remove(cacheFile);

    const drift::GopIndex built = drift::loadOrBuildGopIndex(path);
    QVERIFY(built.ok);
    QVERIFY(QFileInfo::exists(cacheFile));

    drift::GopIndex cached;
    QVERIFY(drift::loadCachedGopIndex(path, &cached));
    QCOMPARE(cached.frames.size(), built.frames.size());
    QCOMPARE(cached.gops.size(), built.gops.size());
    QCOMPARE(cached.codecName, built.codecName);
    for (int i = 0; i < built.frames.size(); ++i) {
        QCOMPARE(cached.frames.at(i).ptsUs, built.frames.at(i).ptsUs);
        QCOMPARE(cached.frames.at(i).type, built.frames.at(i).type);
        QCOMPARE(cached.frames.at(i).isIdr, built.frames.at(i).isIdr);
    }

    // Mutate file size -> old cache entry must not load.
    QFile f(path);
    QVERIFY(f.open(QIODevice::Append));
    f.write("extra-bytes");
    f.close();

    drift::GopIndex stale;
    QVERIFY(!drift::loadCachedGopIndex(path, &stale));
}

QTEST_MAIN(TestGopIndex)
#include "tst_gop_index.moc"
