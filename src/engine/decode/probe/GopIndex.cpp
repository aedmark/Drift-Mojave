#include "engine/decode/probe/GopIndex.h"

#include "engine/decode/probe/MediaProbe.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/codec_desc.h>
#include <libavcodec/codec_id.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace drift {

namespace {

constexpr quint32 kCacheMagic = 0x474F5049u; // "GOPI"
constexpr quint32 kCacheVersion = 1u;
constexpr TimeUs kStepEpsilonUs = 500;

QString avErrorText(int rc)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(rc, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

int extractNalLengthSize(const AVCodecParameters *par)
{
    if (!par || !par->extradata || par->extradata_size <= 0)
        return 0;
    const uint8_t *extra = par->extradata;
    const int size = par->extradata_size;
    if (par->codec_id == AV_CODEC_ID_H264 && size >= 5 && extra[0] == 1)
        return (extra[4] & 0x03) + 1;
    if (par->codec_id == AV_CODEC_ID_HEVC && size >= 22 && extra[0] == 1)
        return (extra[21] & 0x03) + 1;
    return 0;
}

class BitReader {
public:
    BitReader(const uint8_t *data, int byteLen)
        : m_data(data)
        , m_byteLen(byteLen)
    {
    }

    bool readBit(uint32_t *out)
    {
        if (m_bitPos >= m_byteLen * 8)
            return false;
        const int byteIdx = m_bitPos >> 3;
        const int bitShift = 7 - (m_bitPos & 7);
        *out = (m_data[byteIdx] >> bitShift) & 1u;
        ++m_bitPos;
        return true;
    }

    bool readUe(uint32_t *out)
    {
        int leadingZeros = 0;
        while (true) {
            uint32_t bit = 0;
            if (!readBit(&bit))
                return false;
            if (bit == 1u)
                break;
            ++leadingZeros;
            if (leadingZeros > 24)
                return false;
        }
        uint32_t suffix = 0;
        for (int i = 0; i < leadingZeros; ++i) {
            uint32_t bit = 0;
            if (!readBit(&bit))
                return false;
            suffix = (suffix << 1) | bit;
        }
        *out = ((1u << leadingZeros) - 1u) + suffix;
        return true;
    }

private:
    const uint8_t *m_data = nullptr;
    int m_byteLen = 0;
    int m_bitPos = 0;
};

// Strips H.264/HEVC emulation prevention bytes (00 00 03 -> 00 00) from up to maxOut bytes.
int extractRbsp(const uint8_t *src, int srcLen, uint8_t *dst, int maxOut)
{
    int out = 0;
    int zeros = 0;
    for (int i = 0; i < srcLen && out < maxOut; ++i) {
        const uint8_t b = src[i];
        if (zeros >= 2 && b == 0x03) {
            zeros = 0;
            continue;
        }
        dst[out++] = b;
        zeros = (b == 0x00) ? (zeros + 1) : 0;
    }
    return out;
}

bool parseH264SliceType(const uint8_t *nal, int nalSize, GopFrameType *typeOut)
{
    if (!nal || nalSize < 2)
        return false;
    uint8_t rbsp[16];
    const int rbspLen = extractRbsp(nal + 1, std::min(nalSize - 1, 24), rbsp, int(sizeof(rbsp)));
    if (rbspLen <= 0)
        return false;
    BitReader br(rbsp, rbspLen);
    uint32_t firstMb = 0;
    uint32_t sliceType = 0;
    if (!br.readUe(&firstMb) || !br.readUe(&sliceType))
        return false;
    if (sliceType > 9)
        return false;
    switch (sliceType % 5) {
    case 0:
    case 3:
        *typeOut = GopFrameType::P;
        return true;
    case 1:
        *typeOut = GopFrameType::B;
        return true;
    case 2:
    case 4:
        *typeOut = GopFrameType::I;
        return true;
    default:
        return false;
    }
}

template <typename Fn>
void walkNalUnits(const uint8_t *data, int size, int nalLengthSize, Fn &&visitor)
{
    if (!data || size <= 0)
        return;

    if (nalLengthSize >= 1 && nalLengthSize <= 4) {
        int pos = 0;
        while (pos + nalLengthSize <= size) {
            uint64_t len = 0;
            for (int i = 0; i < nalLengthSize; ++i)
                len = (len << 8) | data[pos + i];
            pos += nalLengthSize;
            if (len == 0 || len > static_cast<uint64_t>(size - pos))
                break;
            if (!visitor(data + pos, static_cast<int>(len)))
                break;
            pos += static_cast<int>(len);
        }
        return;
    }

    auto findStartCode = [&](int from, int *scLenOut) -> int {
        for (int i = from; i + 3 <= size; ++i) {
            if (data[i] == 0 && data[i + 1] == 0) {
                if (data[i + 2] == 1) {
                    *scLenOut = 3;
                    return i;
                }
                if (i + 4 <= size && data[i + 2] == 0 && data[i + 3] == 1) {
                    *scLenOut = 4;
                    return i;
                }
            }
        }
        return -1;
    };

    int scLen = 0;
    int scPos = findStartCode(0, &scLen);
    while (scPos >= 0) {
        const int nalStart = scPos + scLen;
        int nextScLen = 0;
        const int nextScPos = findStartCode(nalStart, &nextScLen);
        const int nalEnd = (nextScPos >= 0) ? nextScPos : size;
        if (nalEnd > nalStart) {
            if (!visitor(data + nalStart, nalEnd - nalStart))
                break;
        }
        scPos = nextScPos;
        scLen = nextScLen;
    }
}

QString canonicalCacheIdentity(const QString &path)
{
    const QFileInfo fi(path);
    const QString canon = fi.canonicalFilePath();
    return canon.isEmpty() ? path : canon;
}

} // namespace

void classifyVideoPacket(int codecId, const uint8_t *data, int size, int pktFlags,
                         int nalLengthSize, bool intraOnly, TimeUs ptsUs, TimeUs maxSeenPtsUs,
                         GopFrameType *typeOut, bool *isIdrOut, bool *isDisposableOut)
{
    const bool isKeyPkt = (pktFlags & AV_PKT_FLAG_KEY) != 0;
    bool isDispPkt = (pktFlags & AV_PKT_FLAG_DISPOSABLE) != 0;
    bool isIdr = false;
    GopFrameType type = GopFrameType::Unknown;

    if (intraOnly) {
        if (typeOut)
            *typeOut = GopFrameType::I;
        if (isIdrOut)
            *isIdrOut = true;
        if (isDisposableOut)
            *isDisposableOut = false;
        return;
    }

    if (codecId == AV_CODEC_ID_H264 && data && size > 0) {
        bool parsedVcl = false;
        walkNalUnits(data, size, nalLengthSize, [&](const uint8_t *nal, int nalSize) -> bool {
            if (nalSize <= 0)
                return true;
            const uint8_t hdr = nal[0];
            const int nalType = hdr & 0x1F;
            if (nalType >= 1 && nalType <= 5) {
                parsedVcl = true;
                if (nalType == 5)
                    isIdr = true;
                if ((hdr & 0x60) == 0 && nalType != 5)
                    isDispPkt = true;
                GopFrameType parsed = GopFrameType::Unknown;
                if (parseH264SliceType(nal, nalSize, &parsed))
                    type = parsed;
                else if (nalType == 5 || isKeyPkt)
                    type = GopFrameType::I;
                return false;
            }
            return true;
        });
        if (!parsedVcl && isKeyPkt)
            type = GopFrameType::I;
    } else if (codecId == AV_CODEC_ID_HEVC && data && size > 0) {
        bool parsedVcl = false;
        walkNalUnits(data, size, nalLengthSize, [&](const uint8_t *nal, int nalSize) -> bool {
            if (nalSize < 2)
                return true;
            const int nalType = (nal[0] >> 1) & 0x3F;
            if (nalType <= 31) {
                parsedVcl = true;
                if (nalType >= 16 && nalType <= 21) {
                    type = GopFrameType::I;
                    // 19 = IDR_W_RADL, 20 = IDR_N_LP (closed-GOP IDR). BLA (16-18) / CRA (21) are open-GOP.
                    isIdr = (nalType == 19 || nalType == 20);
                } else {
                    if ((nalType & 1) == 0)
                        isDispPkt = true;
                    type = (isDispPkt || (maxSeenPtsUs != AV_NOPTS_VALUE && ptsUs < maxSeenPtsUs))
                               ? GopFrameType::B
                               : GopFrameType::P;
                }
                return false;
            }
            return true;
        });
        if (!parsedVcl && isKeyPkt) {
            type = GopFrameType::I;
            isIdr = true;
        }
    } else if (codecId == AV_CODEC_ID_MPEG2VIDEO && data && size >= 6) {
        const int scanLimit = std::min(size - 6, 1024);
        for (int i = 0; i <= scanLimit; ++i) {
            if (data[i] == 0x00 && data[i + 1] == 0x00 && data[i + 2] == 0x01 && data[i + 3] == 0x00) {
                const int codingType = (data[i + 5] >> 3) & 0x07;
                if (codingType == 1) {
                    type = GopFrameType::I;
                    isIdr = isKeyPkt || codingType == 1;
                } else if (codingType == 2) {
                    type = GopFrameType::P;
                } else if (codingType == 3) {
                    type = GopFrameType::B;
                    isDispPkt = true;
                }
                break;
            }
        }
    }

    if (type == GopFrameType::Unknown) {
        if (isKeyPkt) {
            type = GopFrameType::I;
            isIdr = true;
        } else if (isDispPkt || (maxSeenPtsUs != AV_NOPTS_VALUE && ptsUs < maxSeenPtsUs)) {
            type = GopFrameType::B;
        } else {
            type = GopFrameType::P;
        }
    }

    if (type == GopFrameType::I && isKeyPkt && codecId != AV_CODEC_ID_H264 && codecId != AV_CODEC_ID_HEVC)
        isIdr = true;

    if (typeOut)
        *typeOut = type;
    if (isIdrOut)
        *isIdrOut = isIdr;
    if (isDisposableOut)
        *isDisposableOut = isDispPkt;
}

std::optional<TimeUs> GopIndex::nearestKeyframeUs(TimeUs sourceUs, GopSearchDir dir,
                                                  bool requireIdr) const
{
    if (gops.isEmpty())
        return std::nullopt;

    auto matches = [requireIdr](const GopSpan &g) {
        return !requireIdr || g.closedGop;
    };

    if (dir == GopSearchDir::Previous) {
        const TimeUs cutoff = sourceUs - kStepEpsilonUs;
        auto it = std::lower_bound(gops.cbegin(), gops.cend(), cutoff,
                                   [](const GopSpan &g, TimeUs val) { return g.startPtsUs < val; });
        while (it != gops.cbegin()) {
            --it;
            if (it->startPtsUs < cutoff && matches(*it))
                return it->startPtsUs;
        }
        return std::nullopt;
    }

    if (dir == GopSearchDir::Next) {
        const TimeUs cutoff = sourceUs + kStepEpsilonUs;
        auto it = std::upper_bound(gops.cbegin(), gops.cend(), cutoff,
                                   [](TimeUs val, const GopSpan &g) { return val < g.startPtsUs; });
        while (it != gops.cend()) {
            if (it->startPtsUs > cutoff && matches(*it))
                return it->startPtsUs;
            ++it;
        }
        return std::nullopt;
    }

    // Nearest
    auto it = std::lower_bound(gops.cbegin(), gops.cend(), sourceUs,
                               [](const GopSpan &g, TimeUs val) { return g.startPtsUs < val; });
    std::optional<TimeUs> after;
    for (auto fit = it; fit != gops.cend(); ++fit) {
        if (matches(*fit)) {
            after = fit->startPtsUs;
            break;
        }
    }
    std::optional<TimeUs> before;
    for (auto rit = it; rit != gops.cbegin();) {
        --rit;
        if (matches(*rit)) {
            before = rit->startPtsUs;
            break;
        }
    }
    if (before && after)
        return (sourceUs - *before <= *after - sourceUs) ? before : after;
    return before ? before : after;
}

std::optional<int> GopIndex::gopIndexAtUs(TimeUs sourceUs) const
{
    if (gops.isEmpty())
        return std::nullopt;
    auto it = std::upper_bound(gops.cbegin(), gops.cend(), sourceUs,
                               [](TimeUs val, const GopSpan &g) { return val < g.startPtsUs; });
    if (it == gops.cbegin())
        return 0;
    --it;
    return int(std::distance(gops.cbegin(), it));
}

std::optional<int> GopIndex::frameIndexAtUs(TimeUs sourceUs) const
{
    if (frames.isEmpty())
        return std::nullopt;
    auto it = std::upper_bound(frames.cbegin(), frames.cend(), sourceUs,
                               [](TimeUs val, const GopFrame &f) { return val < f.ptsUs; });
    if (it == frames.cbegin())
        return 0;
    --it;
    return int(std::distance(frames.cbegin(), it));
}

bool GopIndex::isKeyframeCutSafe(TimeUs sourceUs, TimeUs toleranceUs, bool requireClosedGop) const
{
    if (!ok || gops.isEmpty())
        return false;
    const auto nearest = nearestKeyframeUs(sourceUs, GopSearchDir::Nearest, requireClosedGop);
    if (!nearest)
        return false;
    return std::abs(*nearest - sourceUs) <= std::max<TimeUs>(0, toleranceUs);
}

qint64 GopIndex::estimatedMemoryBytes() const
{
    return qint64(sizeof(GopIndex))
         + qint64(frames.size()) * qint64(sizeof(GopFrame))
         + qint64(gops.size()) * qint64(sizeof(GopSpan));
}

GopIndex buildGopIndex(const QString &path, const std::atomic<bool> *cancel)
{
    GopIndex index;
    index.path = path;
    if (path.isEmpty()) {
        index.errorString = QStringLiteral("Empty media path");
        return index;
    }

    const QFileInfo fi(path);
    if (fi.exists()) {
        index.fileSize = fi.size();
        index.mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    }

    AVFormatContext *fmt = nullptr;
    int rc = openMediaInput(&fmt, path);
    if (rc < 0) {
        index.errorString = avErrorText(rc);
        return index;
    }

    // Generate missing display PTS in demuxers like MPEG-PS where B-frame packets lack explicit PTS.
    fmt->flags |= AVFMT_FLAG_GENPTS;
    rc = avformat_find_stream_info(fmt, nullptr);
    if (rc < 0) {
        index.errorString = avErrorText(rc);
        avformat_close_input(&fmt);
        return index;
    }

    int videoIdx = -1;
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream *st = fmt->streams[i];
        if (st && st->codecpar && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            videoIdx = int(i);
            break;
        }
    }
    if (videoIdx < 0) {
        index.errorString = QStringLiteral("No video stream");
        avformat_close_input(&fmt);
        return index;
    }

    const AVStream *stream = fmt->streams[videoIdx];
    const AVCodecParameters *par = stream->codecpar;
    const AVCodecDescriptor *desc = avcodec_descriptor_get(par->codec_id);
    index.videoStreamIndex = videoIdx;
    index.codecName = desc ? QString::fromUtf8(desc->name) : QStringLiteral("unknown");
    if (stream->avg_frame_rate.den > 0 && stream->avg_frame_rate.num > 0)
        index.avgFps = av_q2d(stream->avg_frame_rate);
    else if (stream->r_frame_rate.den > 0 && stream->r_frame_rate.num > 0)
        index.avgFps = av_q2d(stream->r_frame_rate);

    index.isIntraOnly = MediaProbe::isEditFriendlyCodec(index.codecName)
                        || (desc && (desc->props & AV_CODEC_PROP_INTRA_ONLY) != 0);

    const int nalLengthSize = extractNalLengthSize(par);
    const int64_t startTs = (stream->start_time != AV_NOPTS_VALUE) ? stream->start_time : 0;
    const TimeUs fallbackFrameDurUs =
        (index.avgFps > 0.1) ? llround(double(kUsPerSecond) / index.avgFps) : frameDurationUs(30);

    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        index.errorString = QStringLiteral("Failed to allocate AVPacket");
        avformat_close_input(&fmt);
        return index;
    }

    TimeUs maxSeenPtsUs = AV_NOPTS_VALUE;
    TimeUs lastPtsUs = 0;

    while (av_read_frame(fmt, pkt) >= 0) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            av_packet_unref(pkt);
            av_packet_free(&pkt);
            avformat_close_input(&fmt);
            index.errorString = QStringLiteral("Cancelled");
            return index;
        }
        if (pkt->stream_index != videoIdx) {
            av_packet_unref(pkt);
            continue;
        }

        int64_t rawPts = pkt->pts;
        if (rawPts == AV_NOPTS_VALUE)
            rawPts = pkt->dts;
        const TimeUs ptsUs = (rawPts != AV_NOPTS_VALUE)
                                 ? av_rescale_q(rawPts - startTs, stream->time_base, {1, kUsPerSecond})
                                 : (index.frames.isEmpty() ? 0 : lastPtsUs + fallbackFrameDurUs);
        const TimeUs dtsUs = (pkt->dts != AV_NOPTS_VALUE)
                                 ? av_rescale_q(pkt->dts - startTs, stream->time_base, {1, kUsPerSecond})
                                 : ptsUs;
        const TimeUs durUs = (pkt->duration > 0)
                                 ? av_rescale_q(pkt->duration, stream->time_base, {1, kUsPerSecond})
                                 : 0;

        GopFrameType frameType = GopFrameType::Unknown;
        bool isIdr = false;
        bool isDisp = false;
        classifyVideoPacket(int(par->codec_id), pkt->data, pkt->size, pkt->flags,
                            nalLengthSize, index.isIntraOnly, ptsUs, maxSeenPtsUs,
                            &frameType, &isIdr, &isDisp);

        if (maxSeenPtsUs == AV_NOPTS_VALUE || ptsUs > maxSeenPtsUs)
            maxSeenPtsUs = ptsUs;
        lastPtsUs = ptsUs;

        GopFrame frame;
        frame.ptsUs = ptsUs;
        frame.dtsUs = dtsUs;
        frame.durationUs = durUs;
        frame.filePos = pkt->pos;
        frame.sizeBytes = pkt->size > 0 ? uint32_t(pkt->size) : 0u;
        frame.type = frameType;
        frame.isKey = ((pkt->flags & AV_PKT_FLAG_KEY) != 0) || isIdr || index.isIntraOnly;
        frame.isIdr = isIdr;
        frame.isDisposable = isDisp;
        if (frame.type == GopFrameType::B)
            index.hasBFrames = true;

        index.frames.append(frame);
        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);
    avformat_close_input(&fmt);

    if (index.frames.isEmpty()) {
        index.errorString = QStringLiteral("No video frames found");
        return index;
    }

    std::sort(index.frames.begin(), index.frames.end(), [](const GopFrame &a, const GopFrame &b) {
        if (a.ptsUs != b.ptsUs)
            return a.ptsUs < b.ptsUs;
        return a.dtsUs < b.dtsUs;
    });

    // Derive missing frame durations and estimate median frame duration for VFR detection.
    QVector<TimeUs> deltas;
    deltas.reserve(std::max(0, int(index.frames.size()) - 1));
    for (int i = 0; i + 1 < index.frames.size(); ++i) {
        const TimeUs d = index.frames[i + 1].ptsUs - index.frames[i].ptsUs;
        if (d > 0)
            deltas.append(d);
    }
    TimeUs medianDurUs = fallbackFrameDurUs;
    if (!deltas.isEmpty()) {
        QVector<TimeUs> sorted = deltas;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        medianDurUs = std::max<TimeUs>(1, sorted[sorted.size() / 2]);
        int irregular = 0;
        for (TimeUs d : deltas) {
            if (std::abs(double(d) - double(medianDurUs)) > double(medianDurUs) * 0.25)
                ++irregular;
        }
        index.isVfr = !index.isIntraOnly && deltas.size() >= 10 && irregular * 20 > deltas.size();
    }

    for (int i = 0; i < index.frames.size(); ++i) {
        if (index.frames[i].durationUs <= 0) {
            if (i + 1 < index.frames.size() && index.frames[i + 1].ptsUs > index.frames[i].ptsUs)
                index.frames[i].durationUs = index.frames[i + 1].ptsUs - index.frames[i].ptsUs;
            else
                index.frames[i].durationUs = medianDurUs;
        }
    }

    const TimeUs firstPts = index.frames.constFirst().ptsUs;
    const TimeUs lastEnd = index.frames.constLast().ptsUs + index.frames.constLast().durationUs;
    index.durationUs = std::max<TimeUs>(0, lastEnd - firstPts);
    if (index.avgFps <= 0.1 && medianDurUs > 0)
        index.avgFps = double(kUsPerSecond) / double(medianDurUs);

    // Build GOP spans.
    int gopStart = 0;
    bool gopHasB = (index.frames[0].type == GopFrameType::B);
    auto finishGop = [&](int endExclusive) {
        if (endExclusive <= gopStart)
            return;
        GopSpan span;
        span.startFrameIndex = gopStart;
        span.frameCount = endExclusive - gopStart;
        span.startPtsUs = index.frames[gopStart].ptsUs;
        span.endPtsUs = index.frames[endExclusive - 1].ptsUs + index.frames[endExclusive - 1].durationUs;
        span.closedGop = index.frames[gopStart].isIdr || index.isIntraOnly;
        span.hasBFrames = gopHasB;
        index.gops.append(span);
    };

    for (int i = 1; i < index.frames.size(); ++i) {
        const GopFrame &f = index.frames[i];
        if (f.isKey || f.isIdr) {
            finishGop(i);
            gopStart = i;
            gopHasB = (f.type == GopFrameType::B);
        } else if (f.type == GopFrameType::B) {
            gopHasB = true;
        }
    }
    finishGop(int(index.frames.size()));

    if (!index.gops.isEmpty()) {
        int minF = index.gops.constFirst().frameCount;
        int maxF = minF;
        double sumSec = 0.0;
        for (const GopSpan &g : std::as_const(index.gops)) {
            minF = std::min(minF, g.frameCount);
            maxF = std::max(maxF, g.frameCount);
            sumSec += usToSeconds(std::max<TimeUs>(0, g.endPtsUs - g.startPtsUs));
        }
        index.minGopFrames = minF;
        index.maxGopFrames = maxF;
        index.avgGopSeconds = sumSec / double(index.gops.size());
    }

    index.ok = true;
    return index;
}

QString gopCachePath(const QString &path, qint64 fileSize, qint64 mtimeMs)
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        return {};
    const QString canon = canonicalCacheIdentity(path);
    const QByteArray key = QStringLiteral("%1|%2|%3|v%4")
                               .arg(canon)
                               .arg(fileSize)
                               .arg(mtimeMs)
                               .arg(kCacheVersion)
                               .toUtf8();
    const QByteArray digest = QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex();
    const QString dir = base + QStringLiteral("/gop_cache");
    QDir().mkpath(dir);
    return dir + QLatin1Char('/') + QString::fromLatin1(digest) + QStringLiteral(".gopbin");
}

bool loadCachedGopIndex(const QString &path, GopIndex *out)
{
    if (!out || path.isEmpty())
        return false;
    const QFileInfo fi(path);
    if (!fi.exists())
        return false;
    const qint64 fileSize = fi.size();
    const qint64 mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    const QString cacheFile = gopCachePath(path, fileSize, mtimeMs);
    if (cacheFile.isEmpty())
        return false;

    QFile file(cacheFile);
    if (!file.open(QIODevice::ReadOnly))
        return false;

    QDataStream in(&file);
    in.setVersion(QDataStream::Qt_6_0);

    quint32 magic = 0;
    quint32 version = 0;
    qint64 cachedSize = -1;
    qint64 cachedMtime = -1;
    in >> magic >> version >> cachedSize >> cachedMtime;
    if (in.status() != QDataStream::Ok || magic != kCacheMagic || version != kCacheVersion
        || cachedSize != fileSize || cachedMtime != mtimeMs) {
        return false;
    }

    GopIndex loaded;
    loaded.path = path;
    loaded.fileSize = cachedSize;
    loaded.mtimeMs = cachedMtime;

    qint32 videoStreamIndex = -1;
    qint64 durationUs = 0;
    qint32 minGopFrames = 0;
    qint32 maxGopFrames = 0;
    qint32 frameCount = 0;
    qint32 gopCount = 0;
    in >> loaded.codecName >> videoStreamIndex >> loaded.avgFps >> durationUs
       >> loaded.isIntraOnly >> loaded.isVfr >> loaded.hasBFrames
       >> minGopFrames >> maxGopFrames >> loaded.avgGopSeconds
       >> frameCount >> gopCount;
    loaded.videoStreamIndex = videoStreamIndex;
    loaded.durationUs = durationUs;
    loaded.minGopFrames = minGopFrames;
    loaded.maxGopFrames = maxGopFrames;
    if (in.status() != QDataStream::Ok || frameCount <= 0 || frameCount > 10'000'000
        || gopCount < 0 || gopCount > frameCount) {
        return false;
    }

    loaded.frames.resize(frameCount);
    for (int i = 0; i < frameCount; ++i) {
        GopFrame &f = loaded.frames[i];
        qint64 ptsUs = 0;
        qint64 dtsUs = 0;
        qint64 frameDurUs = 0;
        qint64 filePos = -1;
        quint32 sizeBytes = 0;
        quint8 typeByte = 0;
        in >> ptsUs >> dtsUs >> frameDurUs >> filePos >> sizeBytes
           >> typeByte >> f.isKey >> f.isIdr >> f.isDisposable;
        f.ptsUs = ptsUs;
        f.dtsUs = dtsUs;
        f.durationUs = frameDurUs;
        f.filePos = filePos;
        f.sizeBytes = sizeBytes;
        f.type = static_cast<GopFrameType>(typeByte);
    }

    loaded.gops.resize(gopCount);
    for (int i = 0; i < gopCount; ++i) {
        GopSpan &g = loaded.gops[i];
        qint32 startFrame = 0;
        qint32 count = 0;
        qint64 startPtsUs = 0;
        qint64 endPtsUs = 0;
        in >> startFrame >> count >> startPtsUs >> endPtsUs
           >> g.closedGop >> g.hasBFrames;
        g.startFrameIndex = startFrame;
        g.frameCount = count;
        g.startPtsUs = startPtsUs;
        g.endPtsUs = endPtsUs;
    }

    if (in.status() != QDataStream::Ok)
        return false;

    loaded.ok = true;
    *out = std::move(loaded);
    return true;
}

bool storeCachedGopIndex(const GopIndex &index)
{
    if (!index.ok || index.path.isEmpty() || index.frames.isEmpty())
        return false;
    const QString cacheFile = gopCachePath(index.path, index.fileSize, index.mtimeMs);
    if (cacheFile.isEmpty())
        return false;

    QSaveFile outFile(cacheFile);
    if (!outFile.open(QIODevice::WriteOnly))
        return false;

    QDataStream out(&outFile);
    out.setVersion(QDataStream::Qt_6_0);

    out << kCacheMagic << kCacheVersion << index.fileSize << index.mtimeMs;
    out << index.codecName << qint32(index.videoStreamIndex) << index.avgFps << qint64(index.durationUs)
        << index.isIntraOnly << index.isVfr << index.hasBFrames
        << qint32(index.minGopFrames) << qint32(index.maxGopFrames) << index.avgGopSeconds
        << qint32(index.frames.size()) << qint32(index.gops.size());

    for (const GopFrame &f : index.frames) {
        out << qint64(f.ptsUs) << qint64(f.dtsUs) << qint64(f.durationUs)
            << qint64(f.filePos) << quint32(f.sizeBytes)
            << quint8(f.type) << f.isKey << f.isIdr << f.isDisposable;
    }
    for (const GopSpan &g : index.gops) {
        out << qint32(g.startFrameIndex) << qint32(g.frameCount)
            << qint64(g.startPtsUs) << qint64(g.endPtsUs)
            << g.closedGop << g.hasBFrames;
    }

    return outFile.commit();
}

GopIndex loadOrBuildGopIndex(const QString &path, const std::atomic<bool> *cancel)
{
    GopIndex index;
    if (loadCachedGopIndex(path, &index))
        return index;
    index = buildGopIndex(path, cancel);
    if (index.ok)
        storeCachedGopIndex(index);
    return index;
}

} // namespace drift
