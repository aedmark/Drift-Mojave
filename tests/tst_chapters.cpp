#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QXmlStreamReader>

extern "C" {
#include <libavformat/avformat.h>
}

#include "core/edit/CutOps.h"
#include "core/interchange/TimelineExporter.h"
#include "core/project/Project.h"
#include "engine/decode/probe/MediaProbe.h"
#include "engine/encode/export/Exporter.h"
#include "engine/encode/export/LosslessExporter.h"

namespace {

bool makeChapteredMedia(const QString &ffmpeg, const QString &metaPath, const QString &outPath,
                        const QString &videoCodec = QStringLiteral("libx264"))
{
    const QByteArray meta =
        ";FFMETADATA1\n"
        "[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=1000\ntitle=Intro\n"
        "[CHAPTER]\nTIMEBASE=1/1000\nSTART=1000\nEND=2000\ntitle=Main Topic\n"
        "[CHAPTER]\nTIMEBASE=1/1000\nSTART=2000\nEND=3000\ntitle=Outro\n";
    QFile f(metaPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(meta);
    f.close();

    QProcess proc;
    proc.start(ffmpeg,
               {QStringLiteral("-y"),
                QStringLiteral("-f"), QStringLiteral("lavfi"),
                QStringLiteral("-i"), QStringLiteral("testsrc=size=128x72:rate=24:duration=3.0"),
                QStringLiteral("-f"), QStringLiteral("lavfi"),
                QStringLiteral("-i"), QStringLiteral("sine=frequency=440:sample_rate=48000:duration=3.0"),
                QStringLiteral("-f"), QStringLiteral("ffmetadata"),
                QStringLiteral("-i"), metaPath,
                QStringLiteral("-map"), QStringLiteral("0:v:0"),
                QStringLiteral("-map"), QStringLiteral("1:a:0"),
                QStringLiteral("-map_chapters"), QStringLiteral("2"),
                QStringLiteral("-c:v"), videoCodec,
                QStringLiteral("-g"), QStringLiteral("24"),
                QStringLiteral("-keyint_min"), QStringLiteral("24"),
                QStringLiteral("-sc_threshold"), QStringLiteral("0"),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                QStringLiteral("-c:a"), QStringLiteral("aac"),
                QStringLiteral("-b:a"), QStringLiteral("128k"),
                outPath});
    if (!proc.waitForFinished(30000))
        return false;
    return proc.exitCode() == 0;
}

} // namespace

class ChaptersTest : public QObject
{
    Q_OBJECT

private slots:
    void probeReadsContainerChaptersMp4AndMkv();
    void projectSerializationPreservesAssetChapters();
    void virtualChapterLosslessSliceWithoutCuttingClip();
    void metadataExportersCoverAllFormatsAndScopes();
    void extractSelectionAndRangePrunesAssetsAndRezeros();
};

void ChaptersTest::probeReadsContainerChaptersMp4AndMkv()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg executable not found");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString meta = dir.filePath(QStringLiteral("chapters.txt"));
    const QString mp4 = dir.filePath(QStringLiteral("chapters.mp4"));
    const QString mkv = dir.filePath(QStringLiteral("chapters.mkv"));
    if (!makeChapteredMedia(ffmpeg, meta, mp4) || !makeChapteredMedia(ffmpeg, meta, mkv))
        QSKIP("ffmpeg chaptered fixture creation failed");

    for (const QString &path : {mp4, mkv}) {
        const MediaInfo info = MediaProbe::probe(path);
        QVERIFY(info.ok);
        QCOMPARE(info.chapters.size(), 3);
        QCOMPARE(info.chapters.at(0).title, QStringLiteral("Intro"));
        QCOMPARE(info.chapters.at(1).title, QStringLiteral("Main Topic"));
        QCOMPARE(info.chapters.at(2).title, QStringLiteral("Outro"));
        QVERIFY(qAbs(info.chapters.at(0).startUs - 0) <= 5000);
        QVERIFY(qAbs(info.chapters.at(1).startUs - 1'000'000) <= 5000);
        QVERIFY(qAbs(info.chapters.at(2).startUs - 2'000'000) <= 5000);
        QVERIFY(qAbs(info.chapters.at(2).endUs - 3'000'000) <= 50000);
    }
}

void ChaptersTest::projectSerializationPreservesAssetChapters()
{
    drift::Project project;
    project.setName(QStringLiteral("ChapterProj"));
    drift::MediaAsset asset;
    asset.id = QStringLiteral("asset-ch");
    asset.name = QStringLiteral("lecture.mkv");
    asset.path = QStringLiteral("/tmp/lecture.mkv");
    asset.kind = drift::MediaKind::Video;
    asset.durationUs = 3'000'000;
    asset.chapters = {
        {0, 1'000'000, QStringLiteral("Part 1")},
        {1'000'000, 3'000'000, QStringLiteral("Part 2")},
    };
    project.addAsset(asset);

    const QJsonObject obj = project.toJson();
    const auto reloadedRes = drift::Project::fromJson(obj);
    QVERIFY2(reloadedRes.has_value(), reloadedRes ? "" : qPrintable(reloadedRes.error()));
    const drift::Project &reloaded = *reloadedRes;
    const drift::MediaAsset *loadedAsset = reloaded.asset(QStringLiteral("asset-ch"));
    QVERIFY(loadedAsset != nullptr);
    QCOMPARE(loadedAsset->chapters.size(), 2);
    QCOMPARE(loadedAsset->chapters.at(0).title, QStringLiteral("Part 1"));
    QCOMPARE(loadedAsset->chapters.at(1).startUs, drift::TimeUs(1'000'000));
    QCOMPARE(loadedAsset->chapters.at(1).endUs, drift::TimeUs(3'000'000));
}

void ChaptersTest::virtualChapterLosslessSliceWithoutCuttingClip()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg executable not found");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString meta = dir.filePath(QStringLiteral("chapters.txt"));
    const QString src = dir.filePath(QStringLiteral("source.mp4"));
    if (!makeChapteredMedia(ffmpeg, meta, src))
        QSKIP("ffmpeg chaptered fixture creation failed");

    const MediaInfo info = MediaProbe::probe(src);
    QVERIFY(info.ok);
    QCOMPARE(info.chapters.size(), 3);

    drift::Project project;
    project.resetToDefaultTimeline();
    project.setResolution(128, 72);
    project.setFps(24);

    drift::MediaAsset asset;
    asset.id = QStringLiteral("a1");
    asset.path = src;
    asset.kind = drift::MediaKind::Video;
    asset.width = 128;
    asset.height = 72;
    asset.fps = 24.0;
    asset.durationUs = info.durationUs;
    for (const ChapterInfo &ci : info.chapters)
        asset.chapters.append({ci.startUs, ci.endUs, ci.title});
    project.addAsset(asset);

    drift::Clip clip;
    clip.id = QStringLiteral("c1");
    clip.assetId = asset.id;
    clip.type = drift::ClipType::Video;
    clip.path = src;
    clip.timelineStart = 0;
    clip.srcIn = 0;
    clip.srcOut = info.durationUs;
    clip.timelineDuration = info.durationUs;
    project.tracks()[0].clips.append(clip);

    // Export only middle chapter [1.0s, 2.0s) losslessly without cutting clip c1.
    ExportSettings settings = Exporter::defaultSettings();
    settings.streamCopy = true;
    settings.keyframeCutMode = QStringLiteral("previous");
    settings.startUs = info.chapters.at(1).startUs;
    settings.endUs = info.chapters.at(1).endUs;

    const drift::LosslessCutPlan plan = drift::LosslessExporter::analyze(project, settings);
    QVERIFY(plan.eligible);
    const QString outSlice = dir.filePath(QStringLiteral("main_topic.mp4"));
    QString err;
    QVERIFY2(drift::LosslessExporter::run(project, settings, outSlice, &err), qPrintable(err));

    const MediaInfo outInfo = MediaProbe::probe(outSlice);
    QVERIFY(outInfo.ok);
    QVERIFY2(outInfo.durationUs >= 900'000 && outInfo.durationUs <= 1'150'000,
             qPrintable(QStringLiteral("Unexpected slice duration: %1 us").arg(outInfo.durationUs)));
    // Original clip on the timeline remained intact (1 uncut clip).
    QCOMPARE(project.tracks().at(0).clips.size(), 1);
}

void ChaptersTest::metadataExportersCoverAllFormatsAndScopes()
{
    drift::Project project;
    project.resetToDefaultTimeline();
    project.setName(QStringLiteral("Lecture #1; Part = A"));
    project.setResolution(1920, 1080);
    project.setFps(30);

    drift::Clip c1;
    c1.id = QStringLiteral("seg1");
    c1.type = drift::ClipType::Video;
    c1.name = QStringLiteral("Opening, Clip");
    c1.path = QStringLiteral("/media/open.mp4");
    c1.timelineStart = 0;
    c1.timelineDuration = 12'000'000;
    c1.srcIn = 0;
    c1.srcOut = 12'000'000;
    project.tracks()[0].clips.append(c1);

    drift::Bookmark b1;
    b1.timeUs = 0;
    b1.label = QStringLiteral("Intro, \"Cold\" Open");
    drift::Bookmark b2;
    b2.timeUs = 5'000'000;
    b2.label = QStringLiteral("Topic = #1; Deep Dive");
    drift::Bookmark b3;
    b3.timeUs = 3'665'000'000LL; // 1h 01m 05s
    b3.label = QStringLiteral("Q&A Wrap");
    project.bookmarks() = {b1, b2, b3};

    drift::Region r1;
    r1.id = QStringLiteral("r1");
    r1.startUs = 1'000'000;
    r1.endUs = 4'000'000;
    r1.label = QStringLiteral("Highlight");
    project.regions() = {r1};

    // CSV: RFC-4180 escaping + scope filtering
    const QString csvAuto = QString::fromUtf8(
        drift::interchange::exportToCsv(project, drift::interchange::MetadataScope::Auto));
    QVERIFY(csvAuto.startsWith(QStringLiteral("Index,Type,Track,Title,StartTime,EndTime,Duration")));
    QVERIFY(csvAuto.contains(QStringLiteral("\"Intro, \"\"Cold\"\" Open\"")));
    QVERIFY(csvAuto.contains(QStringLiteral(",region,,Highlight,00:00:01.000,00:00:04.000")));

    const auto clipEntries = drift::interchange::collectMetadataEntries(
        project, drift::interchange::MetadataScope::Clips, false);
    QCOMPARE(clipEntries.size(), 1);
    QCOMPARE(clipEntries.at(0).title, QStringLiteral("Opening, Clip"));

    const auto allEntries = drift::interchange::collectMetadataEntries(
        project, drift::interchange::MetadataScope::All, false);
    QCOMPARE(allEntries.size(), 5); // 3 bookmarks + 1 region + 1 clip

    // JSON
    const QByteArray jsonBytes =
        drift::interchange::exportToMetadataJson(project, drift::interchange::MetadataScope::Bookmarks);
    const QJsonDocument jsonDoc = QJsonDocument::fromJson(jsonBytes);
    QVERIFY(jsonDoc.isObject());
    QCOMPARE(jsonDoc.object().value(QStringLiteral("format")).toString(), QStringLiteral("drift-metadata-v1"));
    QCOMPARE(jsonDoc.object().value(QStringLiteral("count")).toInt(), 3);
    QCOMPARE(jsonDoc.object().value(QStringLiteral("entries")).toArray().size(), 3);

    // FFMETADATA + escaping
    const QString ffmeta = QString::fromUtf8(
        drift::interchange::exportToFfmetadata(project, drift::interchange::MetadataScope::Bookmarks));
    QVERIFY(ffmeta.startsWith(QStringLiteral(";FFMETADATA1\n")));
    QVERIFY(ffmeta.contains(QStringLiteral("title=Lecture \\#1\\; Part \\= A")));
    QVERIFY(ffmeta.contains(QStringLiteral("[CHAPTER]\nTIMEBASE=1/1000\nSTART=5000\n")));
    QVERIFY(ffmeta.contains(QStringLiteral("title=Topic \\= \\#1\\; Deep Dive")));

    // Matroska XML (well-formed XML + nanosecond timestamps)
    const QByteArray mkvXml =
        drift::interchange::exportToMatroskaXml(project, drift::interchange::MetadataScope::Bookmarks);
    QXmlStreamReader xml(mkvXml);
    int chapterAtoms = 0;
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("ChapterAtom"))
            ++chapterAtoms;
    }
    QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
    QCOMPARE(chapterAtoms, 3);
    QVERIFY(QString::fromUtf8(mkvXml).contains(QStringLiteral("<ChapterTimeStart>00:00:05.000000000</ChapterTimeStart>")));
    QVERIFY(QString::fromUtf8(mkvXml).contains(QStringLiteral("<ChapterTimeStart>01:01:05.000000000</ChapterTimeStart>")));

    // OGM Chapters
    const QString ogm = QString::fromUtf8(
        drift::interchange::exportToOgmChapters(project, drift::interchange::MetadataScope::Bookmarks));
    QVERIFY(ogm.contains(QStringLiteral("CHAPTER01=00:00:00.000\nCHAPTER01NAME=Intro, \"Cold\" Open")));
    QVERIFY(ogm.contains(QStringLiteral("CHAPTER03=01:01:05.000\nCHAPTER03NAME=Q&A Wrap")));

    // YouTube / Plain Timestamped TXT (> 1h forces H:MM:SS)
    const QString yt = QString::fromUtf8(
        drift::interchange::exportToYoutubeChaptersTxt(project, drift::interchange::MetadataScope::Bookmarks));
    QVERIFY(yt.contains(QStringLiteral("0:00:00 Intro, \"Cold\" Open")));
    QVERIFY(yt.contains(QStringLiteral("1:01:05 Q&A Wrap")));

    // Short project (< 1h) uses MM:SS
    project.bookmarks().removeLast();
    const QString ytShort = QString::fromUtf8(
        drift::interchange::exportToYoutubeChaptersTxt(project, drift::interchange::MetadataScope::Bookmarks));
    QVERIFY(ytShort.contains(QStringLiteral("00:00 Intro, \"Cold\" Open")));
    QVERIFY(ytShort.contains(QStringLiteral("00:05 Topic = #1; Deep Dive")));

    // Suffix-inferred disk writes + ffmpeg FFMETADATA round-trip check
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString csvPath = dir.filePath(QStringLiteral("chapters.csv"));
    const QString jsonPath = dir.filePath(QStringLiteral("chapters.json"));
    const QString ffPath = dir.filePath(QStringLiteral("chapters.ffmeta"));
    const QString xmlPath = dir.filePath(QStringLiteral("chapters.xml"));
    const QString ogmPath = dir.filePath(QStringLiteral("chapters.ogm"));
    const QString txtPath = dir.filePath(QStringLiteral("chapters.txt"));
    for (const QString &p : {csvPath, jsonPath, ffPath, xmlPath, ogmPath, txtPath})
        QVERIFY2(drift::interchange::exportProjectMetadata(project, p), qPrintable(p));

    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!ffmpeg.isEmpty()) {
        const QString mkvOut = dir.filePath(QStringLiteral("roundtrip.mkv"));
        QProcess mux;
        mux.start(ffmpeg,
                  {QStringLiteral("-y"),
                   QStringLiteral("-f"), QStringLiteral("lavfi"),
                   QStringLiteral("-i"), QStringLiteral("color=c=black:s=64x64:r=1:d=8"),
                   QStringLiteral("-f"), QStringLiteral("ffmetadata"),
                   QStringLiteral("-i"), ffPath,
                   QStringLiteral("-map_chapters"), QStringLiteral("1"),
                   QStringLiteral("-c:v"), QStringLiteral("mpeg4"),
                   mkvOut});
        if (mux.waitForFinished(20000) && mux.exitCode() == 0) {
            const MediaInfo probed = MediaProbe::probe(mkvOut);
            QVERIFY(probed.ok);
            QCOMPARE(probed.chapters.size(), 2);
            QCOMPARE(probed.chapters.at(0).title, QStringLiteral("Intro, \"Cold\" Open"));
            QCOMPARE(probed.chapters.at(1).title, QStringLiteral("Topic = #1; Deep Dive"));
        }
    }
}

void ChaptersTest::extractSelectionAndRangePrunesAssetsAndRezeros()
{
    drift::Project src;
    src.resetToDefaultTimeline();
    src.setName(QStringLiteral("MasterEdit"));
    src.setResolution(1920, 1080);
    src.setFps(30);

    drift::MediaAsset usedA;
    usedA.id = QStringLiteral("used-a");
    usedA.path = QStringLiteral("/media/a.mp4");
    usedA.kind = drift::MediaKind::Video;
    usedA.durationUs = 10'000'000;
    src.addAsset(usedA);

    drift::MediaAsset unusedB;
    unusedB.id = QStringLiteral("unused-b");
    unusedB.path = QStringLiteral("/media/b.mp4");
    unusedB.kind = drift::MediaKind::Video;
    unusedB.durationUs = 10'000'000;
    src.addAsset(unusedB);

    // Build nested sequence used ONLY by a clip we extract in selection test
    drift::Track subTr;
    subTr.type = drift::TrackType::Video;
    drift::Clip subClip;
    subClip.id = QStringLiteral("sub-c1");
    subClip.assetId = usedA.id;
    subClip.type = drift::ClipType::Video;
    subClip.timelineStart = 0;
    subClip.timelineDuration = 2'000'000;
    subClip.srcIn = 0;
    subClip.srcOut = 2'000'000;
    subTr.clips.append(subClip);
    const QString nestedSeqId = src.addSequence({subTr});
    drift::MediaAsset compAsset;
    compAsset.id = QStringLiteral("comp-asset");
    compAsset.kind = drift::MediaKind::Composite;
    compAsset.sequenceId = nestedSeqId;
    compAsset.durationUs = 2'000'000;
    src.addAsset(compAsset);

    // Main timeline clips at [2s, 5s) and [6s, 9s) using usedA, plus clip on [0s, 2s) using unusedB
    drift::Clip dropUnused;
    dropUnused.id = QStringLiteral("c-unused");
    dropUnused.assetId = unusedB.id;
    dropUnused.type = drift::ClipType::Video;
    dropUnused.timelineStart = 0;
    dropUnused.timelineDuration = 2'000'000;
    dropUnused.srcIn = 0;
    dropUnused.srcOut = 2'000'000;

    drift::Clip seg1;
    seg1.id = QStringLiteral("c-seg1");
    seg1.assetId = usedA.id;
    seg1.type = drift::ClipType::Video;
    seg1.name = QStringLiteral("Shot 1");
    seg1.timelineStart = 2'000'000;
    seg1.timelineDuration = 3'000'000;
    seg1.srcIn = 1'000'000;
    seg1.srcOut = 4'000'000;

    drift::Clip seg2;
    seg2.id = QStringLiteral("c-seg2");
    seg2.assetId = usedA.id;
    seg2.type = drift::ClipType::Video;
    seg2.name = QStringLiteral("Shot 2");
    seg2.timelineStart = 4'500'000;
    seg2.timelineDuration = 3'000'000;
    seg2.srcIn = 4'000'000;
    seg2.srcOut = 7'000'000;

    src.tracks()[0].clips = {dropUnused, seg1, seg2};
    drift::Transition tr;
    tr.id = QStringLiteral("tr1");
    tr.fromClipId = seg1.id;
    tr.toClipId = seg2.id;
    tr.durationUs = 500'000;
    src.tracks()[0].transitions.append(tr);

    drift::Bookmark bmInside{3'000'000, QStringLiteral("Highlight")};
    drift::Bookmark bmOutside{500'000, QStringLiteral("Earlier")};
    src.bookmarks() = {bmOutside, bmInside};

    // 1. Selection extraction shifts earliest clip to 00:00, keeps relative offset + transition, prunes unusedB
    drift::TrackList selTracks;
    QList<drift::Bookmark> selBm;
    QList<drift::Region> selReg;
    drift::TimeUs originUs = 0;
    QString err;
    QVERIFY2(drift::extractSelectionToTracks(src, {seg1.id, seg2.id}, selTracks, &originUs, &selBm, &selReg, &err),
             qPrintable(err));
    QCOMPARE(originUs, drift::TimeUs(2'000'000));
    QCOMPARE(selTracks.size(), 1);
    QCOMPARE(selTracks.at(0).clips.size(), 2);
    QCOMPARE(selTracks.at(0).clips.at(0).timelineStart, drift::TimeUs(0));
    QCOMPARE(selTracks.at(0).clips.at(1).timelineStart, drift::TimeUs(2'500'000));
    QCOMPARE(selTracks.at(0).transitions.size(), 1);
    QCOMPARE(selTracks.at(0).transitions.at(0).fromClipId, selTracks.at(0).clips.at(0).id);
    QCOMPARE(selTracks.at(0).transitions.at(0).toClipId, selTracks.at(0).clips.at(1).id);
    QCOMPARE(selBm.size(), 1);
    QCOMPARE(selBm.at(0).timeUs, drift::TimeUs(1'000'000));

    const drift::Project standalone =
        drift::buildExtractedProject(src, selTracks, QStringLiteral("Shots"), selBm, selReg);
    QCOMPARE(standalone.name(), QStringLiteral("Shots"));
    QVERIFY(standalone.asset(usedA.id) != nullptr);
    QVERIFY(standalone.asset(unusedB.id) == nullptr);
    QVERIFY(standalone.asset(compAsset.id) == nullptr);

    // 2. Range extraction [3.0s, 6.0s) slices cleanly across seg1 and seg2 and re-zeros to 0..3s
    drift::TrackList rangeTracks;
    QVERIFY2(drift::extractRangeToTracks(src, 3'000'000, 6'000'000, rangeTracks, &selBm, &selReg, &err),
             qPrintable(err));
    QCOMPARE(rangeTracks.size(), 1);
    QCOMPARE(rangeTracks.at(0).clips.size(), 2);
    QCOMPARE(rangeTracks.at(0).clips.at(0).timelineStart, drift::TimeUs(0));
    QCOMPARE(rangeTracks.at(0).clips.at(0).timelineDuration, drift::TimeUs(2'000'000));
    QCOMPARE(rangeTracks.at(0).clips.at(0).srcIn, drift::TimeUs(2'000'000));
    QCOMPARE(rangeTracks.at(0).clips.at(1).timelineStart, drift::TimeUs(1'500'000));
    QCOMPARE(rangeTracks.at(0).clips.at(1).timelineDuration, drift::TimeUs(1'500'000));
}

QTEST_MAIN(ChaptersTest)
#include "tst_chapters.moc"
