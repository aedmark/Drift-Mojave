#include <QtTest>

#include "CoreTest.h"
#include "core/animation/VelocityEnvelope.h"
#include "core/edit/TimelineOps.h"
#include "core/interchange/InterchangeFormats.h"
#include "core/interchange/OtioReader.h"
#include "core/interchange/TimelineExporter.h"
#include "core/project/Project.h"
#include "core/project/ProjectJson.h"
#include "core/project/SaveFileJson.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamReader>

void CoreTest::clipLockedAndBusOutputBusRoundTrip()
{
    drift::Project p;

    drift::Clip c;
    c.id = QStringLiteral("locked-clip");
    c.type = drift::ClipType::Video;
    c.path = QStringLiteral("/tmp/sample.mp4");
    c.timelineStart = 0;
    c.timelineDuration = drift::secondsToUs(2.0);
    c.srcIn = 0;
    c.srcOut = drift::secondsToUs(2.0);
    c.locked = true;
    p.tracks()[0].clips.append(c);

    drift::AudioBus stemBus;
    stemBus.id = QStringLiteral("bus-sfx");
    stemBus.name = QStringLiteral("SFX");
    stemBus.outputBusId = QStringLiteral("bus-master-sub");

    drift::AudioBus subBus;
    subBus.id = QStringLiteral("bus-master-sub");
    subBus.name = QStringLiteral("SubMix");
    p.audioBuses().append(stemBus);
    p.audioBuses().append(subBus);

    const QJsonObject json = p.toJson();
    const auto loadedRes = drift::Project::fromJson(json);
    QVERIFY2(loadedRes.has_value(), loadedRes ? "" : qPrintable(loadedRes.error()));
    const drift::Project &loaded = *loadedRes;
    QCOMPARE(loaded.tracks().at(0).clips.at(0).locked, true);
    QCOMPARE(loaded.audioBuses().size(), 2);
    QCOMPARE(loaded.audioBuses().at(0).outputBusId, QStringLiteral("bus-master-sub"));
    QCOMPARE(loaded.audioBuses().at(1).outputBusId, QString());
}

void CoreTest::fcpxmlAndOtioExportGainOpacitySpeedAndTitles()
{
    drift::Project p;
    p.setName(QStringLiteral("Parity Export"));
    p.setResolution(1920, 1080);
    p.setFpsRational(24, 1);

    drift::Clip video;
    video.id = QStringLiteral("v1");
    video.name = QStringLiteral("Fast Rev");
    video.type = drift::ClipType::Video;
    video.path = QStringLiteral("/tmp/media/fast.mp4");
    video.timelineStart = 0;
    video.timelineDuration = drift::secondsToUs(2.0);
    video.srcIn = drift::secondsToUs(1.0);
    video.srcOut = drift::secondsToUs(5.0);
    video.speed = 2.0;
    video.reverse = true;
    video.opacity.setKeyframe(0, 0.5);
    video.volume.setKeyframe(0, 0.5);
    video.scaleX.setKeyframe(0, 1.25);
    video.scaleY.setKeyframe(0, 1.25);
    video.rotation.setKeyframe(0, 15.0);

    drift::Clip title;
    title.id = QStringLiteral("t1");
    title.name = QStringLiteral("Opening Title");
    title.type = drift::ClipType::Text;
    title.textContent = QStringLiteral("Hello Mojave");
    title.timelineStart = drift::secondsToUs(2.0);
    title.timelineDuration = drift::secondsToUs(3.0);

    p.tracks()[0].clips = {video, title};
    p.tracks()[0].volume = 0.8;
    p.tracks()[0].pan = -0.25;

    // 1. analyzeExport should not flag text, constant speed/reverse, or single-key static values for fcpxml/otio.
    for (const QString &fmt : {QStringLiteral("fcpxml"), QStringLiteral("otio")}) {
        const auto report = drift::interchange::analyzeExport(p, fmt);
        for (const auto &issue : report.issues) {
            QVERIFY2(issue.category != QLatin1String("text"), qPrintable(fmt));
            QVERIFY2(issue.category != QLatin1String("speed"), qPrintable(fmt));
            QVERIFY2(issue.category != QLatin1String("keyframes"), qPrintable(fmt));
        }
    }

    // 2. FCPXML emits title resource, title text, timeMap, transform, blend, and volume.
    const QByteArray fcpxml = drift::interchange::exportToFcpxml(p);
    QVERIFY(fcpxml.contains("<effect id=\"r_title\""));
    QVERIFY(fcpxml.contains("<title "));
    QVERIFY(fcpxml.contains("Hello Mojave"));
    QVERIFY(fcpxml.contains("<timeMap>"));
    QVERIFY(fcpxml.contains("<adjust-transform "));
    QVERIFY(fcpxml.contains("<adjust-blend amount=\"0.5000\""));
    QVERIFY(fcpxml.contains("<adjust-volume amount=\"-6.02dB\""));
    QXmlStreamReader xr(fcpxml);
    while (!xr.atEnd())
        xr.readNext();
    QVERIFY2(!xr.hasError(), qPrintable(xr.errorString()));

    // 3. OTIO emits LinearTimeWarp.1, GeneratorReference.1, clip/track metadata, and round-trips speed+reverse.
    const QByteArray otio = drift::interchange::exportToOtio(p);
    const QJsonObject root = QJsonDocument::fromJson(otio).object();
    const QJsonObject track0 = root.value(QStringLiteral("tracks")).toObject()
                                   .value(QStringLiteral("children")).toArray().at(0).toObject();
    const QJsonObject trackMeta = track0.value(QStringLiteral("metadata")).toObject()
                                      .value(QStringLiteral("drift")).toObject();
    QCOMPARE(trackMeta.value(QStringLiteral("volume")).toDouble(), 0.8);
    QCOMPARE(trackMeta.value(QStringLiteral("pan")).toDouble(), -0.25);

    const QJsonArray children = track0.value(QStringLiteral("children")).toArray();
    QCOMPARE(children.size(), 2);
    const QJsonObject c0 = children.at(0).toObject();
    const QJsonObject c0Meta = c0.value(QStringLiteral("metadata")).toObject()
                                   .value(QStringLiteral("drift")).toObject();
    QCOMPARE(c0Meta.value(QStringLiteral("opacity")).toDouble(), 0.5);
    QCOMPARE(c0Meta.value(QStringLiteral("gain")).toDouble(), 0.5);
    const QJsonObject c1Ref = children.at(1).toObject().value(QStringLiteral("media_reference")).toObject();
    QCOMPARE(c1Ref.value(QStringLiteral("OTIO_SCHEMA")).toString(), QStringLiteral("GeneratorReference.1"));
    QCOMPARE(c1Ref.value(QStringLiteral("parameters")).toObject().value(QStringLiteral("text")).toString(),
             QStringLiteral("Hello Mojave"));

    const auto parsedOtio = drift::otio::readProjectData(otio, QString());
    QVERIFY2(parsedOtio.has_value(), parsedOtio ? "" : qPrintable(parsedOtio.error()));
    QCOMPARE(parsedOtio->tracks().at(0).clips.at(0).speed, 2.0);
    QCOMPARE(parsedOtio->tracks().at(0).clips.at(0).reverse, true);
}

void CoreTest::loadsLegacyMojaveV35SaveWithSessionAndEffects()
{
    const QJsonObject legacyKfEase{
        {QStringLiteral("enabled"), true},
        {QStringLiteral("interpolation"), QStringLiteral("ease")},
        {QStringLiteral("keyframes"), QJsonArray{QJsonObject{{QStringLiteral("timeUs"), 0}, {QStringLiteral("value"), 1.0}}}},
    };
    const QJsonObject legacyKfHold{
        {QStringLiteral("enabled"), true},
        {QStringLiteral("interpolation"), QStringLiteral("hold")},
        {QStringLiteral("keyframes"), QJsonArray{QJsonObject{{QStringLiteral("timeUs"), 0}, {QStringLiteral("value"), 0.8}}}},
    };
    const QJsonObject fx{
        {QStringLiteral("catalogId"), QStringLiteral("adjust.brightness")},
        {QStringLiteral("name"), QStringLiteral("Brightness")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("parameters"), QJsonObject{{QStringLiteral("brightness"), 0.15}}},
        {QStringLiteral("paramKeyframes"), QJsonObject{{QStringLiteral("brightness"), legacyKfEase}}},
    };

    const QJsonObject clip{
        {QStringLiteral("id"), QStringLiteral("c-1")},
        {QStringLiteral("assetId"), QStringLiteral("a-1")},
        {QStringLiteral("type"), QStringLiteral("video")},
        {QStringLiteral("name"), QStringLiteral("Clip 1")},
        {QStringLiteral("timelineStartUs"), 0},
        {QStringLiteral("timelineDurationUs"), 2000000},
        {QStringLiteral("srcInUs"), 0},
        {QStringLiteral("srcOutUs"), 2000000},
        {QStringLiteral("opacity"), legacyKfEase},
        {QStringLiteral("lockPitchToStretch"), true},
        {QStringLiteral("audioChannelMode"), QStringLiteral("combineMono")},
        {QStringLiteral("takes"), QJsonArray{QJsonObject{
            {QStringLiteral("id"), QStringLiteral("take-1")},
            {QStringLiteral("name"), QStringLiteral("Take 1")},
            {QStringLiteral("assetId"), QStringLiteral("a-1")},
            {QStringLiteral("srcInUs"), 0},
            {QStringLiteral("srcOutUs"), 2000000},
        }}},
        {QStringLiteral("activeTakeIndex"), 0},
        {QStringLiteral("velocityEnvelope"), QJsonObject{
            {QStringLiteral("enabled"), true},
            {QStringLiteral("points"), QJsonArray{
                QJsonObject{{QStringLiteral("pos"), 0.0}, {QStringLiteral("velocity"), 1.0}, {QStringLiteral("curveType"), QStringLiteral("smooth")}},
                QJsonObject{{QStringLiteral("pos"), 1.0}, {QStringLiteral("velocity"), 1.5}, {QStringLiteral("curveType"), QStringLiteral("smooth")}},
            }},
        }},
        {QStringLiteral("remix"), QJsonObject{
            {QStringLiteral("enabled"), true},
            {QStringLiteral("bpm"), 124.0},
            {QStringLiteral("targetDurationUs"), 2000000},
            {QStringLiteral("originalDurationUs"), 4000000},
            {QStringLiteral("plan"), QJsonArray{QJsonObject{
                {QStringLiteral("srcStartUs"), 0},
                {QStringLiteral("srcEndUs"), 2000000},
                {QStringLiteral("crossfadeUs"), 20000},
            }}},
        }},
    };

    const QJsonObject track{
        {QStringLiteral("id"), QStringLiteral("t-1")},
        {QStringLiteral("type"), QStringLiteral("video")},
        {QStringLiteral("clipDisplay"), 1},
        {QStringLiteral("volumeEnvelope"), legacyKfHold},
        {QStringLiteral("motion"), QJsonObject{
            {QStringLiteral("enabled"), true},
            {QStringLiteral("posX"), 12.0},
            {QStringLiteral("posXTrack"), legacyKfEase},
        }},
        {QStringLiteral("effects"), QJsonArray{fx}},
        {QStringLiteral("audioEffects"), QJsonArray{fx}},
        {QStringLiteral("audioSends"), QJsonArray{QJsonObject{
            {QStringLiteral("busId"), QStringLiteral("bus-1")},
            {QStringLiteral("level"), 0.75},
            {QStringLiteral("preFader"), true},
            {QStringLiteral("enabled"), true},
        }}},
        {QStringLiteral("clips"), QJsonArray{clip}},
        {QStringLiteral("transitions"), QJsonArray{}},
    };

    const QJsonObject root{
        {QStringLiteral("version"), 35},
        {QStringLiteral("projectName"), QStringLiteral("Mojave Legacy")},
        {QStringLiteral("id"), QStringLiteral("proj-v35")},
        {QStringLiteral("notes"), QStringLiteral("Saved in v2.1 pre-Glaze")},
        {QStringLiteral("fps"), 30},
        {QStringLiteral("fpsNum"), 30000},
        {QStringLiteral("fpsDen"), 1001},
        {QStringLiteral("dropFrame"), true},
        {QStringLiteral("width"), 1920},
        {QStringLiteral("height"), 1080},
        {QStringLiteral("sampleRate"), 48000},
        {QStringLiteral("playheadUs"), 500000},
        {QStringLiteral("snapEnabled"), true},
        {QStringLiteral("rippleEnabled"), true},
        {QStringLiteral("rippleMode"), QStringLiteral("allTracksMarkersRegions")},
        {QStringLiteral("mediaGridMode"), false},
        {QStringLiteral("regions"), QJsonArray{QJsonObject{
            {QStringLiteral("id"), QStringLiteral("r-1")},
            {QStringLiteral("startUs"), 0},
            {QStringLiteral("endUs"), 1000000},
            {QStringLiteral("label"), QStringLiteral("Intro")},
        }}},
        {QStringLiteral("audioBuses"), QJsonArray{QJsonObject{
            {QStringLiteral("id"), QStringLiteral("bus-1")},
            {QStringLiteral("name"), QStringLiteral("SFX")},
            {QStringLiteral("volume"), 0.9},
            {QStringLiteral("pan"), 0.0},
            {QStringLiteral("muted"), false},
            {QStringLiteral("solo"), false},
            {QStringLiteral("outputBusId"), QString()},
            {QStringLiteral("audioEffects"), QJsonArray{fx}},
        }}},
        {QStringLiteral("masterVideoEffects"), QJsonArray{fx}},
        {QStringLiteral("masterAudioEffects"), QJsonArray{fx}},
        {QStringLiteral("assets"), QJsonArray{QJsonObject{
            {QStringLiteral("id"), QStringLiteral("a-1")},
            {QStringLiteral("name"), QStringLiteral("clip.mov")},
            {QStringLiteral("kind"), QStringLiteral("video")},
            {QStringLiteral("durationUs"), 4000000},
            {QStringLiteral("path"), QStringLiteral("/tmp/clip.mov")},
            {QStringLiteral("editFriendly"), true},
            {QStringLiteral("chapters"), QJsonArray{QJsonObject{
                {QStringLiteral("title"), QStringLiteral("Ch1")},
                {QStringLiteral("startUs"), 0},
                {QStringLiteral("endUs"), 2000000},
            }}},
            {QStringLiteral("effects"), QJsonArray{fx}},
        }}},
        {QStringLiteral("tracks"), QJsonArray{track}},
        {QStringLiteral("bookmarks"), QJsonArray{}},
    };

    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    const auto loaded = drift::readProjectFile(bytes);
    QVERIFY2(loaded.has_value(), loaded ? "" : qPrintable(loaded.error()));
    QVERIFY(loaded->session.has_value());
    QCOMPARE(loaded->session->rippleMode.value_or(QString()), QStringLiteral("allTracksMarkersRegions"));
    QCOMPARE(loaded->session->mediaViewMode.value_or(QString()), QStringLiteral("list"));

    const drift::Project &p = loaded->project;
    QCOMPARE(p.notes(), QStringLiteral("Saved in v2.1 pre-Glaze"));
    QVERIFY(p.dropFrame());
    QCOMPARE(p.regions().size(), 1);
    QCOMPARE(p.audioBuses().size(), 1);
    QCOMPARE(p.audioBuses().at(0).audioEffects.size(), 1);
    QCOMPARE(p.masterVideoEffects().size(), 1);
    QCOMPARE(p.masterAudioEffects().size(), 1);
    const drift::Track &t = p.tracks().at(0);
    QCOMPARE(t.clipDisplay, drift::Track::ClipDisplay::Both);
    QVERIFY(!t.volumeEnvelope.isEmpty());
    QCOMPARE(t.motion.enabled, true);
    QCOMPARE(t.motion.posX, 12.0);
    QVERIFY(!t.motion.posXTrack.isEmpty());
    QCOMPARE(t.effects.size(), 1);
    QCOMPARE(t.audioEffects.size(), 1);
    QCOMPARE(t.audioSends.size(), 1);
    const drift::Clip &c = t.clips.at(0);
    QVERIFY(c.lockPitchToStretch);
    QVERIFY(!c.preservePitch);
    QCOMPARE(c.audioChannelMode, drift::AudioChannelMode::CombineMono);
    QCOMPARE(c.takes.size(), 1);
    QVERIFY(c.velocityEnvelope.enabled());
    QVERIFY(c.remix.enabled);
    QCOMPARE(p.asset(QStringLiteral("a-1"))->chapters.size(), 1);
    QCOMPARE(p.asset(QStringLiteral("a-1"))->effects.size(), 1);
}

void CoreTest::projectRationalFpsAndSmpteTimecode()
{
    drift::Project p;
    p.setFpsFromDouble(23.976023976023978);
    QCOMPARE(p.fpsNum(), 24000);
    QCOMPARE(p.fpsDen(), 1001);
    QCOMPARE(p.fps(), 24);
    QVERIFY(qAbs(p.fpsExact() - 24000.0 / 1001.0) < 1e-6);
    QVERIFY(!p.supportsDropFrame());
    QCOMPARE(drift::frameDurationUs(24000, 1001), drift::TimeUs(41708));

    // 1000.0 s at 23.976 fps = 23976 frames -> 00:16:39:00 (not 00:16:40:00)
    QCOMPARE(drift::Project::formatTimecode(1000 * drift::kUsPerSecond, 24000, 1001, false),
             QStringLiteral("00:16:39:00"));

    p.setFpsFromDouble(29.97);
    QCOMPARE(p.fpsNum(), 30000);
    QCOMPARE(p.fpsDen(), 1001);
    QVERIFY(p.supportsDropFrame());
    p.setDropFrame(true);
    QVERIFY(p.dropFrame());

    // Round-trip via JSON
    const QJsonObject json = p.toJson();
    const auto loadedRes = drift::Project::fromJson(json);
    QVERIFY2(loadedRes.has_value(), loadedRes ? "" : qPrintable(loadedRes.error()));
    const drift::Project &loaded = *loadedRes;
    QCOMPARE(loaded.fpsNum(), 30000);
    QCOMPARE(loaded.fpsDen(), 1001);
    QVERIFY(loaded.dropFrame());

    // Legacy JSON without fpsNum/fpsDen loads as integer fps/1
    QJsonObject legacy = json;
    legacy.remove(QStringLiteral("fpsNum"));
    legacy.remove(QStringLiteral("fpsDen"));
    legacy.remove(QStringLiteral("dropFrame"));
    legacy[QStringLiteral("fps")] = 24;
    const auto legacyProjRes = drift::Project::fromJson(legacy);
    QVERIFY2(legacyProjRes.has_value(), legacyProjRes ? "" : qPrintable(legacyProjRes.error()));
    const drift::Project &legacyProj = *legacyProjRes;
    QCOMPARE(legacyProj.fpsNum(), 24);
    QCOMPARE(legacyProj.fpsDen(), 1);
    QVERIFY(!legacyProj.dropFrame());

    // SMPTE 29.97 Drop-Frame timecode cadence (drops frames 00, 01 at each non-10th minute)
    auto frameUs2997 = [](qint64 f) {
        return static_cast<drift::TimeUs>(std::llround(static_cast<double>(f) * 1'000'000.0 * 1001.0 / 30000.0));
    };
    QCOMPARE(drift::Project::formatTimecode(frameUs2997(1799), 30000, 1001, true),
             QStringLiteral("00:00:59;29"));
    QCOMPARE(drift::Project::formatTimecode(frameUs2997(1800), 30000, 1001, true),
             QStringLiteral("00:01:00;02"));
    QCOMPARE(drift::Project::formatTimecode(frameUs2997(17981), 30000, 1001, true),
             QStringLiteral("00:09:59;29"));
    QCOMPARE(drift::Project::formatTimecode(frameUs2997(17982), 30000, 1001, true),
             QStringLiteral("00:10:00;00"));

    // SMPTE 59.94 Drop-Frame timecode (drops 4 frames at each non-10th minute)
    auto frameUs5994 = [](qint64 f) {
        return static_cast<drift::TimeUs>(std::llround(static_cast<double>(f) * 1'000'000.0 * 1001.0 / 60000.0));
    };
    QCOMPARE(drift::Project::formatTimecode(frameUs5994(3600), 60000, 1001, true),
             QStringLiteral("00:01:00;04"));
}

void CoreTest::rippleTracksShiftsTrackEnvelopes()
{
    auto rippleClip = [](const char *id, double start, double dur, const char *link = "") {
        drift::Clip c;
        c.id = QString::fromLatin1(id);
        c.timelineStart = drift::secondsToUs(start);
        c.timelineDuration = drift::secondsToUs(dur);
        c.srcOut = c.timelineDuration;
        c.linkId = QString::fromLatin1(link);
        return c;
    };
    drift::Project project;
    drift::Track audio{.id = QStringLiteral("a0"), .type = drift::TrackType::Audio, .clips = {}, .transitions = {}, .name = {}, .generatedBy = {}, .parentTrackId = {}, .spanEndTrackId = {}};
    audio.clips = {rippleClip("first", 0, 2), rippleClip("second", 4, 2)};
    audio.volumeEnvelope.setKeyframe(drift::secondsToUs(1.0), 0.8);
    audio.volumeEnvelope.setKeyframe(drift::secondsToUs(3.0), 0.4);
    audio.volumeEnvelope.setKeyframe(drift::secondsToUs(5.0), 1.0);
    audio.panEnvelope.setKeyframe(drift::secondsToUs(1.5), -0.5);
    audio.panEnvelope.setKeyframe(drift::secondsToUs(4.5), 0.5);

    drift::Track untouched{.id = QStringLiteral("a1"), .type = drift::TrackType::Audio, .clips = {}, .transitions = {}, .name = {}, .generatedBy = {}, .parentTrackId = {}, .spanEndTrackId = {}};
    untouched.volumeEnvelope.setKeyframe(drift::secondsToUs(5.0), 0.25);

    project.tracks() = {audio, untouched};

    // Positive ripple at 2s by +2s shifts keys >= 2s forward; keys < 2s and other tracks stay put.
    drift::rippleTracks(project, {0}, drift::secondsToUs(2.0), drift::secondsToUs(2.0));
    QCOMPARE(project.tracks()[0].volumeEnvelope.keyframes().keys(),
             (QList<drift::TimeUs>{drift::secondsToUs(1.0), drift::secondsToUs(5.0), drift::secondsToUs(7.0)}));
    QCOMPARE(project.tracks()[0].panEnvelope.keyframes().keys(),
             (QList<drift::TimeUs>{drift::secondsToUs(1.5), drift::secondsToUs(6.5)}));
    QCOMPARE(project.tracks()[1].volumeEnvelope.keyframes().keys(),
             (QList<drift::TimeUs>{drift::secondsToUs(5.0)}));

    // Negative ripple closing [2s, 6s) drops keys inside [2s, 6s) and shifts keys >= 6s left by 4s.
    drift::rippleTracks(project, {0}, drift::secondsToUs(2.0), -drift::secondsToUs(4.0));
    QCOMPARE(project.tracks()[0].volumeEnvelope.keyframes().keys(),
             (QList<drift::TimeUs>{drift::secondsToUs(1.0), drift::secondsToUs(3.0)}));
    QCOMPARE(project.tracks()[0].panEnvelope.keyframes().keys(),
             (QList<drift::TimeUs>{drift::secondsToUs(1.5), drift::secondsToUs(2.5)}));
    QCOMPARE(project.tracks()[1].volumeEnvelope.keyframes().keys(),
             (QList<drift::TimeUs>{drift::secondsToUs(5.0)}));
}

void CoreTest::velocityEnvelopeCurveTypesAndHandles()
{
    drift::VelocityPoint p0{0.0, 0.0, drift::VelocityCurveType::Linear};
    drift::VelocityPoint p1{1.0, 2.0, drift::VelocityCurveType::Linear};

    // Test Linear interpolation
    drift::VelocityEnvelope envLinear;
    envLinear.setPoints({p0, p1});
    QVERIFY(qAbs(envLinear.velocityAt(0.5) - 1.0) < 0.01);

    // Test Hold interpolation
    drift::VelocityEnvelope envHold;
    p0.curveType = drift::VelocityCurveType::Hold;
    envHold.setPoints({p0, p1});
    QVERIFY(qAbs(envHold.velocityAt(0.25) - 0.0) < 0.01);
    QVERIFY(qAbs(envHold.velocityAt(0.75) - 0.0) < 0.01);

    // Test Fast vs Slow
    drift::VelocityEnvelope envFast, envSlow;
    p0.curveType = drift::VelocityCurveType::Fast;
    envFast.setPoints({p0, p1});
    p0.curveType = drift::VelocityCurveType::Slow;
    envSlow.setPoints({p0, p1});
    // Fast fade rises quicker than slow fade
    QVERIFY(envFast.velocityAt(0.5) > envSlow.velocityAt(0.5));

    // Test Sharp fade
    drift::VelocityEnvelope envSharp;
    p0.curveType = drift::VelocityCurveType::Sharp;
    envSharp.setPoints({p0, p1});
    QVERIFY(envSharp.velocityAt(0.1) < envLinear.velocityAt(0.1));
    QVERIFY(envSharp.velocityAt(0.9) > envLinear.velocityAt(0.9));

    // Test Spline Handles
    drift::VelocityEnvelope envHandles;
    drift::VelocityPoint h0{0.0, 1.0, drift::VelocityCurveType::Smooth, 0.0, 0.0, 0.3, 2.0};
    drift::VelocityPoint h1{1.0, 1.0, drift::VelocityCurveType::Smooth, -0.3, 2.0, 0.0, 0.0};
    envHandles.setPoints({h0, h1});
    // Overshoot peak near mid
    QVERIFY(envHandles.velocityAt(0.5) > 1.5);
}

void CoreTest::velocityEnvelopeProjectJsonRoundTrip()
{
    drift::Project project;
    drift::Clip clip;
    clip.id = QStringLiteral("clip-vel");
    clip.type = drift::ClipType::Video;
    clip.timelineStart = 0;
    clip.timelineDuration = drift::secondsToUs(5.0);
    clip.srcIn = 0;
    clip.srcOut = drift::secondsToUs(5.0);

    drift::VelocityEnvelope env;
    drift::VelocityPoint p0{0.0, 1.0, drift::VelocityCurveType::Smooth, 0.0, 0.0, 0.2, 0.5};
    drift::VelocityPoint p1{0.4, 0.0, drift::VelocityCurveType::Hold, 0.0, 0.0, 0.0, 0.0};
    drift::VelocityPoint p2{0.7, -1.0, drift::VelocityCurveType::Linear, 0.0, 0.0, 0.0, 0.0};
    drift::VelocityPoint p3{1.0, 3.0, drift::VelocityCurveType::Fast, -0.1, -0.5, 0.0, 0.0};
    env.setPoints({p0, p1, p2, p3});
    clip.velocityEnvelope = env;

    project.tracks()[0].clips.append(clip);

    const QJsonObject json = project.toJson();
    const auto loadedRes = drift::Project::fromJson(json);
    QVERIFY2(loadedRes.has_value(), loadedRes ? "" : qPrintable(loadedRes.error()));
    const drift::Project &loaded = *loadedRes;

    const drift::Clip &loadedClip = loaded.tracks()[0].clips[0];
    QVERIFY(loadedClip.hasVelocityEnvelope());
    QCOMPARE(loadedClip.velocityEnvelope.points().size(), 4);

    const drift::VelocityPoint &lp1 = loadedClip.velocityEnvelope.points().at(1);
    QCOMPARE(lp1.pos, 0.4);
    QCOMPARE(lp1.velocity, 0.0);
    QCOMPARE(lp1.curveType, drift::VelocityCurveType::Hold);

    const drift::VelocityPoint &lp2 = loadedClip.velocityEnvelope.points().at(2);
    QCOMPARE(lp2.pos, 0.7);
    QCOMPARE(lp2.velocity, -1.0);
    QCOMPARE(lp2.curveType, drift::VelocityCurveType::Linear);

    const drift::VelocityPoint &lp3 = loadedClip.velocityEnvelope.points().at(3);
    QCOMPARE(lp3.pos, 1.0);
    QCOMPARE(lp3.velocity, 3.0);
    QCOMPARE(lp3.curveType, drift::VelocityCurveType::Fast);
}

void CoreTest::velocityEnvelopeSplitSubRange()
{
    drift::VelocityEnvelope env;
    drift::VelocityPoint p0{0.0, 1.0, drift::VelocityCurveType::Linear};
    drift::VelocityPoint p1{0.5, 3.0, drift::VelocityCurveType::Linear};
    drift::VelocityPoint p2{1.0, 0.0, drift::VelocityCurveType::Linear};
    env.setPoints({p0, p1, p2});

    drift::VelocityEnvelope head = env.subRange(0.0, 0.5);
    drift::VelocityEnvelope tail = env.subRange(0.5, 1.0);

    QVERIFY(head.enabled());
    QVERIFY(tail.enabled());

    // Head starts at 1.0, ends at 3.0
    QVERIFY(qAbs(head.velocityAt(0.0) - 1.0) < 0.05);
    QVERIFY(qAbs(head.velocityAt(1.0) - 3.0) < 0.05);

    // Tail starts at 3.0, ends at 0.0
    QVERIFY(qAbs(tail.velocityAt(0.0) - 3.0) < 0.05);
    QVERIFY(qAbs(tail.velocityAt(1.0) - 0.0) < 0.05);
}

void CoreTest::velocityEnvelopeTimeMapping()
{
    drift::Clip clip;
    clip.timelineStart = drift::secondsToUs(1.0);
    clip.timelineDuration = drift::secondsToUs(10.0);
    clip.srcIn = drift::secondsToUs(5.0);
    clip.srcOut = drift::secondsToUs(15.0);

    // 1. Default envelope (100% velocity = 1.0)
    clip.velocityEnvelope = drift::VelocityEnvelope::createDefault();
    QVERIFY(clip.hasVelocityEnvelope());

    // Timeline offset 0 -> srcIn (5.0s)
    QCOMPARE(clip.timelineToSourceUs(clip.timelineStart), drift::secondsToUs(5.0));
    // Timeline offset 5s -> srcIn + 5s = 10.0s
    QCOMPARE(clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(5.0)), drift::secondsToUs(10.0));
    // Timeline offset 10s -> srcIn + 10s = 15.0s (srcOut)
    QCOMPARE(clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(10.0)), drift::secondsToUs(15.0));

    // 2. Freeze-frame (0% velocity)
    // 0..2s: 100% velocity (advance from 5s to 7s)
    // 2..6s: 0% velocity (freeze at 7s)
    // 6..10s: 100% velocity (advance from 7s to 11s)
    drift::VelocityPoint p0{0.0, 1.0, drift::VelocityCurveType::Hold};
    drift::VelocityPoint p1{0.2, 0.0, drift::VelocityCurveType::Hold};
    drift::VelocityPoint p2{0.6, 1.0, drift::VelocityCurveType::Hold};
    drift::VelocityPoint p3{1.0, 1.0, drift::VelocityCurveType::Hold};

    drift::VelocityEnvelope freezeEnv;
    freezeEnv.setPoints({p0, p1, p2, p3});
    clip.velocityEnvelope = freezeEnv;

    // At 1.0s into clip: velocity was 1.0, source reaches 5.0 + 1.0 = 6.0s
    const drift::TimeUs s1 = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(1.0));
    QVERIFY(qAbs(s1 - drift::secondsToUs(6.0)) < drift::secondsToUs(0.05));

    // During freeze (2.0s .. 6.0s into clip, i.e. timeline 3.0s .. 7.0s):
    const drift::TimeUs sFreezeA = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(2.5));
    const drift::TimeUs sFreezeB = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(5.5));
    QVERIFY(qAbs(sFreezeA - drift::secondsToUs(7.0)) < drift::secondsToUs(0.05));
    QVERIFY(qAbs(sFreezeB - drift::secondsToUs(7.0)) < drift::secondsToUs(0.05));
    QVERIFY(qAbs(sFreezeA - sFreezeB) < drift::secondsToUs(0.01)); // Frozen!

    // After freeze (8.0s into clip): reaches 7.0 + 2.0 = 9.0s
    const drift::TimeUs s3 = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(8.0));
    QVERIFY(qAbs(s3 - drift::secondsToUs(9.0)) < drift::secondsToUs(0.05));

    // 3. Reverse playback (-100% velocity)
    // Envelope is constant -1.0
    drift::VelocityPoint r0{0.0, -1.0, drift::VelocityCurveType::Linear};
    drift::VelocityPoint r1{1.0, -1.0, drift::VelocityCurveType::Linear};
    drift::VelocityEnvelope revEnv;
    revEnv.setPoints({r0, r1});
    clip.velocityEnvelope = revEnv;

    // Starts at srcOut (15.0s) and ends at srcIn (5.0s)
    const drift::TimeUs rStart = clip.timelineToSourceUs(clip.timelineStart);
    const drift::TimeUs rMid = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(5.0));
    const drift::TimeUs rEnd = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(10.0));
    QVERIFY(qAbs(rStart - drift::secondsToUs(15.0)) < drift::secondsToUs(0.05));
    QVERIFY(qAbs(rMid - drift::secondsToUs(10.0)) < drift::secondsToUs(0.05));
    QVERIFY(qAbs(rEnd - drift::secondsToUs(5.0)) < drift::secondsToUs(0.05));

    // 4. Fast forward (1000% velocity = 10.0)
    drift::VelocityPoint f0{0.0, 10.0, drift::VelocityCurveType::Linear};
    drift::VelocityPoint f1{1.0, 10.0, drift::VelocityCurveType::Linear};
    drift::VelocityEnvelope fastEnv;
    fastEnv.setPoints({f0, f1});
    clip.velocityEnvelope = fastEnv;

    // At 0.5s into clip, 10x advancement = +5.0s: reaches 5.0 + 5.0 = 10.0s
    const drift::TimeUs fMid = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(0.5));
    QVERIFY(qAbs(fMid - drift::secondsToUs(10.0)) < drift::secondsToUs(0.05));
    // At 1.0s into clip, reaches 5.0 + 10.0 = 15.0s (clamped at srcOut)
    const drift::TimeUs fEnd = clip.timelineToSourceUs(clip.timelineStart + drift::secondsToUs(1.0));
    QVERIFY(qAbs(fEnd - drift::secondsToUs(15.0)) < drift::secondsToUs(0.05));
}
