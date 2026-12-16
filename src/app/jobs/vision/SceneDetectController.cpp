#include "app/jobs/vision/SceneDetectController.h"

#include "app/editor/AppController.h"
#include "app/mcp/McpDetail.h"
#include "core/edit/TimelineOps.h"

#include <QPointer>
#include <QSettings>
#include <QUuid>
#include <QtConcurrent>

#include <algorithm>

using drift::mcpdetail::sceneRowsFromAnalysis;

SceneDetectController::SceneDetectController(AppController *app, QObject *parent)
    : QObject(parent)
    , m_app(app)
{
}

double SceneDetectController::threshold() const
{
    return QSettings()
        .value(QStringLiteral("scenes/threshold"), drift::SceneDetectOptions{}.threshold)
        .toDouble();
}

void SceneDetectController::setThreshold(double threshold)
{
    QSettings().setValue(QStringLiteral("scenes/threshold"), qBound(4.0, threshold, 100.0));
}

void SceneDetectController::cancel()
{
    m_sceneDetectCancel.storeRelaxed(1);
}


void SceneDetectController::clear()
{
    if (m_scenes.isEmpty() && m_sceneClipId.isEmpty())
        return;
    m_scenes.clear();
    m_sceneClipId.clear();
    m_sceneClipPath.clear();
    emit listChanged();
}

void SceneDetectController::seekTo(int sceneIndex)
{
    if (sceneIndex < 0 || sceneIndex >= m_scenes.size())
        return;

    // Resolved by id, not index: the analysis outlives any number of timeline edits.
    for (const drift::Track &track : m_app->m_project.tracks()) {
        for (const drift::Clip &clip : track.clips) {
            if (clip.id != m_sceneClipId)
                continue;

            const QVariantMap scene = m_scenes.at(sceneIndex).toMap();
            const drift::TimeUs sourceUs =
                drift::secondsToUs(scene.value(QStringLiteral("sourceStart")).toDouble());
            // Scenes are in source time. Speed and reverse mean the clip's own mapping is the
            // only thing that knows where that lands on the timeline.
            const drift::TimeUs span = clip.sourceSpanUs();
            if (span <= 0)
                return;
            const double through = double(sourceUs - clip.srcIn) / double(span);
            const drift::TimeUs at =
                clip.timelineStart
                + drift::TimeUs(qBound(0.0, through, 1.0) * double(clip.timelineDuration));
            m_app->setPlayheadUs(clip.reverse ? clip.timelineStart + clip.timelineDuration
                                             - (at - clip.timelineStart)
                                       : at);
            return;
        }
    }
}


void SceneDetectController::applySceneAnalysis(const drift::SceneAnalysis &analysis,
                                               const QString &clipId, const QString &clipPath,
                                               int rotationCorrection)
{
    QVariantList rows = sceneRowsFromAnalysis(analysis);
    for (QVariant &v : rows) {
        QVariantMap map = v.toMap();
        map.insert(QStringLiteral("selected"), true);
        v = map;
    }
    m_scenes = rows;
    m_sceneClipId = clipId;
    m_sceneClipPath = clipPath;
    m_sceneClipRotationCorrection = rotationCorrection;
    emit listChanged();
}

drift::SceneDetectRequest SceneDetectController::sceneRequestFor(const drift::Clip &clip,
                                                                 bool withObjects,
                                                                 double minSceneSeconds) const
{
    drift::SceneDetectRequest request;
    request.path = clip.path;
    request.rotationCorrection = clip.rotationCorrection;
    request.sourceIn = clip.srcIn;
    request.sourceOut = clip.srcOut;
    request.options.threshold = threshold();
    request.options.detectObjects = withObjects && m_app->objectDetectionAvailable();
    if (minSceneSeconds > 0.0)
        request.options.minSceneSeconds = minSceneSeconds;
    return request;
}

void SceneDetectController::detectSource(
    const QString &path, int rotationCorrection, drift::TimeUs sourceIn, drift::TimeUs sourceOut,
    double minSceneSeconds, double threshold, const QSharedPointer<QAtomicInt> &cancel,
    const std::function<void(double, const QString &)> &progress,
    const std::function<void(bool, const drift::SceneAnalysis &, const QString &)> &done)
{
    drift::SceneDetectRequest request;
    request.path = path;
    request.rotationCorrection = rotationCorrection;
    request.sourceIn = sourceIn;
    request.sourceOut = sourceOut;
    request.options.threshold = threshold > 0.0 ? threshold : this->threshold();
    if (minSceneSeconds > 0.0)
        request.options.minSceneSeconds = minSceneSeconds;

    drift::SceneAnalysis cached;
    if (drift::loadCachedAnalysis(request, &cached)) {
        done(true, cached, QString());
        return;
    }

    m_app->setPlaying(false);
    QPointer<SceneDetectController> self(this);
    (void)QtConcurrent::run([self, request, cancel, progress, done]() {
        const auto detected = drift::detectScenes(
            request,
            [&](double fraction, const QString &status) {
                if (cancel->loadRelaxed() != 0)
                    return false;
                QMetaObject::invokeMethod(
                    self.data(),
                    [self, progress, fraction, status]() {
                        if (self)
                            progress(fraction, status);
                    },
                    Qt::QueuedConnection);
                return true;
            });
        const drift::SceneAnalysis analysis = detected ? *detected : drift::SceneAnalysis{};
        const QString error = detected ? QString() : detected.error();
        const bool cancelled = cancel->loadRelaxed() != 0;
        if (!analysis.isEmpty() && !cancelled)
            drift::storeCachedAnalysis(request, analysis);
        QMetaObject::invokeMethod(
            self.data(),
            [self, done, analysis, cancelled, error]() {
                if (!self)
                    return;
                const bool ok = !analysis.isEmpty() && !cancelled;
                done(ok, analysis, cancelled ? QString() : error);
            },
            Qt::QueuedConnection);
    });
}

void SceneDetectController::detect(int trackIndex, int clipIndex, bool withObjects,
                                   double minSceneSeconds)
{
    if (m_sceneDetecting) {
        m_app->setLastMessage(tr("Already looking for scenes"), QStringLiteral("warning"));
        return;
    }
    if (trackIndex < 0 || trackIndex >= m_app->m_project.tracks().size())
        return;
    const drift::Track &track = m_app->m_project.tracks().at(trackIndex);
    if (clipIndex < 0 || clipIndex >= track.clips.size())
        return;

    const drift::Clip clip = track.clips.at(clipIndex);
    if (clip.type != drift::ClipType::Video) {
        m_app->setLastMessage(tr("Select a video clip to find scenes in"), QStringLiteral("warning"));
        return;
    }
    if (clip.path.isEmpty() || clip.srcOut <= clip.srcIn) {
        m_app->setLastMessage(tr("Clip has no video to scan"), QStringLiteral("warning"));
        return;
    }

    const drift::SceneDetectRequest request =
        sceneRequestFor(clip, withObjects, minSceneSeconds);

    // A cached analysis is the common case once a clip has been scanned, and it costs a file
    // read rather than a decode pass — so it is worth checking before disturbing playback.
    drift::SceneAnalysis cached;
    if (drift::loadCachedAnalysis(request, &cached)
        && (!withObjects || cached.objectsScanned)) {
        applySceneAnalysis(cached, clip.id, clip.path, clip.rotationCorrection);
        m_app->setLastMessage(tr("Found %n scene(s)", nullptr, int(cached.scenes.size())));
        emit finished(true, QString());
        return;
    }

    // Same reason as the export, segmentation and face jobs: playback would drive the decode
    // pool from a second thread while this job walks it frame by frame.
    m_app->setPlaying(false);

    m_sceneDetectCancel.storeRelaxed(0);
    m_sceneDetectProgress = 0.0;
    emit progressChanged();
    m_sceneDetectStatus = tr("Getting ready…");
    emit statusChanged();
    m_sceneDetecting = true;
    emit detectingChanged();
    m_app->setLastMessage(tr("Looking for scenes…"));

    // Resolved by id at the end rather than by index: the timeline can be edited while the
    // job runs, and a stale index would attach the analysis to the wrong clip.
    const QString clipId = clip.id;
    const QString clipPath = clip.path;
    const int rotationCorrection = clip.rotationCorrection;
    const quint64 generation = ++m_sceneGeneration;

    (void)QtConcurrent::run([this, request, clipId, clipPath, rotationCorrection, generation]() {
        auto setProgress = [this, generation](double fraction, const QString &status) {
            QMetaObject::invokeMethod(
                this,
                [this, fraction, status, generation]() {
                    if (generation != m_sceneGeneration)
                        return;
                    m_sceneDetectProgress = fraction;
                    emit progressChanged();
                    if (!status.isEmpty() && status != m_sceneDetectStatus) {
                        m_sceneDetectStatus = status;
                        emit statusChanged();
                    }
                },
                Qt::QueuedConnection);
        };

        auto finish = [this, clipId, clipPath, rotationCorrection, generation](
                          bool ok, const QString &message, const drift::SceneAnalysis &analysis) {
            QMetaObject::invokeMethod(
                this,
                [this, ok, message, analysis, clipId, clipPath, rotationCorrection, generation]() {
                    if (generation != m_sceneGeneration)
                        return; // superseded by a newer scan; this result is for nobody
                    m_sceneDetecting = false;
                    emit detectingChanged();
                    m_sceneDetectProgress = ok ? 1.0 : 0.0;
                    emit progressChanged();
                    m_sceneDetectStatus = ok ? tr("Done") : message;
                    emit statusChanged();
                    if (!ok) {
                        if (!message.isEmpty())
                            m_app->setLastMessage(message, QStringLiteral("error"));
                        emit finished(false, message);
                        return;
                    }
                    applySceneAnalysis(analysis, clipId, clipPath, rotationCorrection);
                    m_app->setLastMessage(tr("Found %n scene(s)", nullptr, int(analysis.scenes.size())));
                    emit finished(true, QString());
                },
                Qt::QueuedConnection);
        };

        const auto detected = drift::detectScenes(
            request,
            [&](double fraction, const QString &status) {
                if (m_sceneDetectCancel.loadRelaxed() != 0)
                    return false;
                setProgress(fraction, status);
                return true;
            });
        const drift::SceneAnalysis analysis = detected ? *detected : drift::SceneAnalysis{};
        const QString error = detected ? QString() : detected.error();

        if (analysis.isEmpty()) {
            const bool cancelled = m_sceneDetectCancel.loadRelaxed() != 0;
            finish(false, cancelled ? tr("Scene detection cancelled") : error, {});
            return;
        }

        drift::storeCachedAnalysis(request, analysis);
        finish(true, QString(), analysis);
    });
}

namespace {
QList<drift::TimeUs> sceneTimelinePositions(const drift::Clip &clip, const QVariantList &scenes)
{
    QList<drift::TimeUs> positions;
    const drift::TimeUs span = clip.sourceSpanUs();
    if (span <= 0 || clip.timelineDuration <= 0)
        return positions;
    for (const QVariant &entry : scenes) {
        const QVariantMap scene = entry.toMap();
        const drift::TimeUs sourceUs =
            drift::secondsToUs(scene.value(QStringLiteral("sourceStart")).toDouble());
        const double through = double(sourceUs - clip.srcIn) / double(span);
        if (through < -0.001 || through > 1.001)
            continue;
        const drift::TimeUs at =
            clip.timelineStart
            + drift::TimeUs(qBound(0.0, through, 1.0) * double(clip.timelineDuration));
        const drift::TimeUs mapped = clip.reverse
            ? clip.timelineStart + clip.timelineDuration - (at - clip.timelineStart)
            : at;
        positions.append(mapped);
    }
    std::sort(positions.begin(), positions.end());
    QList<drift::TimeUs> unique;
    for (drift::TimeUs pos : positions) {
        if (unique.isEmpty() || std::abs(pos - unique.last()) >= 10'000)
            unique.append(pos);
    }
    return unique;
}
} // namespace

int SceneDetectController::markDetectedScenes()
{
    if (!m_app || m_sceneClipId.isEmpty() || m_scenes.isEmpty())
        return 0;

    const drift::Clip *target = nullptr;
    for (const drift::Track &track : m_app->m_project.tracks()) {
        for (const drift::Clip &clip : track.clips) {
            if (clip.id == m_sceneClipId) {
                target = &clip;
                break;
            }
        }
        if (target)
            break;
    }
    if (!target)
        return 0;

    const QList<drift::TimeUs> positions = sceneTimelinePositions(*target, m_scenes);
    if (positions.isEmpty())
        return 0;

    const drift::Project before = m_app->m_project;
    int added = 0;
    for (int i = 0; i < positions.size(); ++i) {
        const drift::TimeUs pos = positions.at(i);
        bool exists = false;
        for (const drift::Bookmark &bm : m_app->m_project.bookmarks()) {
            if (std::abs(bm.timeUs - pos) < 10'000) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            m_app->m_project.bookmarks().append(
                drift::Bookmark{pos, tr("Scene %1").arg(i + 1)});
            ++added;
        }
    }
    if (added == 0)
        return 0;

    std::sort(m_app->m_project.bookmarks().begin(), m_app->m_project.bookmarks().end(),
              [](const drift::Bookmark &a, const drift::Bookmark &b) {
                  return a.timeUs < b.timeUs;
              });
    m_app->pushProjectEdit(before, tr("Mark detected scenes"));
    m_app->finishEdit(tr("Added %1 scene marker(s)").arg(added));
    return added;
}

int SceneDetectController::splitClipAtDetectedScenes()
{
    if (!m_app || m_sceneClipId.isEmpty() || m_scenes.size() <= 1)
        return 0;

    int trackIndex = -1;
    int clipIndex = -1;
    const auto &tracks = m_app->m_project.tracks();
    for (int ti = 0; ti < tracks.size(); ++ti) {
        const auto &clips = tracks.at(ti).clips;
        for (int ci = 0; ci < clips.size(); ++ci) {
            if (clips.at(ci).id == m_sceneClipId) {
                trackIndex = ti;
                clipIndex = ci;
                break;
            }
        }
        if (trackIndex >= 0)
            break;
    }
    if (trackIndex < 0)
        return 0;

    const drift::Clip orig = tracks.at(trackIndex).clips.at(clipIndex);
    const QList<drift::TimeUs> allPos = sceneTimelinePositions(orig, m_scenes);
    QList<drift::TimeUs> cuts;
    const drift::TimeUs minEdge = 50'000;
    for (drift::TimeUs pos : allPos) {
        if (pos > orig.timelineStart + minEdge
            && pos < orig.timelineStart + orig.timelineDuration - minEdge) {
            cuts.append(pos);
        }
    }
    if (cuts.isEmpty())
        return 0;

    const drift::Project before = m_app->m_project;
    const double fps = m_app->m_project.fpsExact();
    int curIdx = clipIndex;
    int splits = 0;
    for (drift::TimeUs cutUs : cuts) {
        drift::Clip &cur = m_app->m_project.tracks()[trackIndex].clips[curIdx];
        const drift::TimeUs offset = cutUs - cur.timelineStart;
        if (offset <= minEdge || offset >= cur.timelineDuration - minEdge)
            continue;
        drift::Clip head, tail;
        head = cur;
        if (!drift::splitClipAtOffset(head, tail, offset, fps))
            continue;
        tail.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        cur = head;
        m_app->m_project.tracks()[trackIndex].clips.insert(curIdx + 1, tail);
        ++curIdx;
        ++splits;
    }
    if (splits == 0)
        return 0;

    m_app->pushProjectEdit(before, tr("Split at detected scenes"));
    m_app->finishEdit(tr("Split clip at %1 scene boundary/boundaries").arg(splits));
    return splits;
}

#include "moc_SceneDetectController.cpp"

double SceneDetectController::sourceToTimeline(const drift::Clip &clip, double sourceSeconds)
{
    const drift::TimeUs span = clip.sourceSpanUs();
    if (span <= 0)
        return drift::usToSeconds(clip.timelineStart);

    const double through =
        qBound(0.0, double(drift::secondsToUs(sourceSeconds) - clip.srcIn) / double(span), 1.0);
    const double offset = (clip.reverse ? 1.0 - through : through)
                          * drift::usToSeconds(clip.timelineDuration);
    return drift::usToSeconds(clip.timelineStart) + offset;
}

double SceneDetectController::timelineToSource(const drift::Clip &clip, double timelineSeconds)
{
    const drift::TimeUs span = clip.sourceSpanUs();
    if (span <= 0 || clip.timelineDuration <= 0)
        return drift::usToSeconds(clip.srcIn);

    const double tlDur = drift::usToSeconds(clip.timelineDuration);
    const double through = qBound(0.0, (timelineSeconds - drift::usToSeconds(clip.timelineStart)) / tlDur, 1.0);
    const double srcFraction = clip.reverse ? (1.0 - through) : through;
    return drift::usToSeconds(clip.srcIn) + srcFraction * drift::usToSeconds(span);
}

namespace {

const drift::Clip *findAnalyzedClip(const drift::Project &project, const QString &clipId)
{
    if (clipId.isEmpty())
        return nullptr;
    for (const drift::Track &tr : project.tracks()) {
        for (const drift::Clip &c : tr.clips) {
            if (c.id == clipId)
                return &c;
        }
    }
    return nullptr;
}

void updateSceneRowTimings(QVariantMap &row, double startSec, double endSec)
{
    row.insert(QStringLiteral("sourceStart"), startSec);
    row.insert(QStringLiteral("sourceEnd"), endSec);
    row.insert(QStringLiteral("duration"), qMax(0.0, endSec - startSec));
    const QVariant thumbVar = row.value(QStringLiteral("thumbnailSeconds"));
    const double thumb = qBound(startSec, thumbVar.isValid() ? thumbVar.toDouble() : startSec, endSec);
    row.insert(QStringLiteral("thumbnailSeconds"), thumb);
}

bool setSceneBoundaryImpl(QVariantList &scenes, const drift::Clip *clip, int sceneIndex,
                          bool adjustEnd, double newSrcSec)
{
    if (sceneIndex < 0 || sceneIndex >= scenes.size())
        return false;

    constexpr double kMinShotSec = 0.05;
    QVariantMap cur = scenes.at(sceneIndex).toMap();
    const double clipMin = clip ? drift::usToSeconds(clip->srcIn) : 0.0;
    const double clipMax = clip ? drift::usToSeconds(clip->srcOut) : std::max(cur.value(QStringLiteral("sourceEnd")).toDouble(), newSrcSec + 1.0);

    if (adjustEnd) {
        const double curStart = cur.value(QStringLiteral("sourceStart")).toDouble();
        if (sceneIndex + 1 < scenes.size()) {
            QVariantMap next = scenes.at(sceneIndex + 1).toMap();
            const double nextEnd = next.value(QStringLiteral("sourceEnd")).toDouble();
            const double clamped = qBound(curStart + kMinShotSec, newSrcSec, nextEnd - kMinShotSec);
            updateSceneRowTimings(cur, curStart, clamped);
            updateSceneRowTimings(next, clamped, nextEnd);
            scenes[sceneIndex] = cur;
            scenes[sceneIndex + 1] = next;
        } else {
            const double clamped = qBound(curStart + kMinShotSec, newSrcSec, qMax(curStart + kMinShotSec, clipMax));
            updateSceneRowTimings(cur, curStart, clamped);
            scenes[sceneIndex] = cur;
        }
        return true;
    }

    const double curEnd = cur.value(QStringLiteral("sourceEnd")).toDouble();
    if (sceneIndex > 0) {
        QVariantMap prev = scenes.at(sceneIndex - 1).toMap();
        const double prevStart = prev.value(QStringLiteral("sourceStart")).toDouble();
        const double clamped = qBound(prevStart + kMinShotSec, newSrcSec, curEnd - kMinShotSec);
        updateSceneRowTimings(prev, prevStart, clamped);
        updateSceneRowTimings(cur, clamped, curEnd);
        scenes[sceneIndex - 1] = prev;
        scenes[sceneIndex] = cur;
    } else {
        const double clamped = qBound(qMin(clipMin, curEnd - kMinShotSec), newSrcSec, curEnd - kMinShotSec);
        updateSceneRowTimings(cur, clamped, curEnd);
        scenes[sceneIndex] = cur;
    }
    return true;
}

} // namespace

bool SceneDetectController::nudgeSceneBoundary(int sceneIndex, bool adjustEnd, double deltaSeconds)
{
    if (sceneIndex < 0 || sceneIndex >= m_scenes.size() || qFuzzyIsNull(deltaSeconds))
        return false;
    const QVariantMap cur = m_scenes.at(sceneIndex).toMap();
    const double currentVal = cur.value(adjustEnd ? QStringLiteral("sourceEnd") : QStringLiteral("sourceStart")).toDouble();
    const drift::Clip *clip = findAnalyzedClip(m_app->m_project, m_sceneClipId);
    if (!setSceneBoundaryImpl(m_scenes, clip, sceneIndex, adjustEnd, currentVal + deltaSeconds))
        return false;
    emit listChanged();
    return true;
}

bool SceneDetectController::setSceneBoundaryToPlayhead(int sceneIndex, bool adjustEnd)
{
    if (sceneIndex < 0 || sceneIndex >= m_scenes.size())
        return false;
    const drift::Clip *clip = findAnalyzedClip(m_app->m_project, m_sceneClipId);
    if (!clip)
        return false;
    const double srcSec = timelineToSource(*clip, m_app->playheadSeconds());
    if (!setSceneBoundaryImpl(m_scenes, clip, sceneIndex, adjustEnd, srcSec))
        return false;
    emit listChanged();
    return true;
}

bool SceneDetectController::mergeSceneWithNext(int sceneIndex)
{
    if (sceneIndex < 0 || sceneIndex + 1 >= m_scenes.size())
        return false;
    QVariantMap cur = m_scenes.at(sceneIndex).toMap();
    const QVariantMap next = m_scenes.at(sceneIndex + 1).toMap();
    const double startSec = cur.value(QStringLiteral("sourceStart")).toDouble();
    const double endSec = next.value(QStringLiteral("sourceEnd")).toDouble();
    updateSceneRowTimings(cur, startSec, qMax(startSec, endSec));

    QStringList mergedLabels = cur.value(QStringLiteral("labels")).toStringList();
    for (const QString &lbl : next.value(QStringLiteral("labels")).toStringList()) {
        if (!mergedLabels.contains(lbl, Qt::CaseInsensitive))
            mergedLabels.append(lbl);
    }
    cur.insert(QStringLiteral("labels"), mergedLabels);
    cur.insert(QStringLiteral("selected"),
               cur.value(QStringLiteral("selected"), true).toBool()
                   || next.value(QStringLiteral("selected"), true).toBool());

    m_scenes[sceneIndex] = cur;
    m_scenes.removeAt(sceneIndex + 1);
    for (int i = 0; i < m_scenes.size(); ++i) {
        QVariantMap row = m_scenes.at(i).toMap();
        row.insert(QStringLiteral("index"), i);
        m_scenes[i] = row;
    }
    emit listChanged();
    return true;
}

bool SceneDetectController::toggleSceneSelected(int sceneIndex)
{
    if (sceneIndex < 0 || sceneIndex >= m_scenes.size())
        return false;
    QVariantMap row = m_scenes.at(sceneIndex).toMap();
    row.insert(QStringLiteral("selected"), !row.value(QStringLiteral("selected"), true).toBool());
    m_scenes[sceneIndex] = row;
    emit listChanged();
    return true;
}

void SceneDetectController::selectAllScenes(bool selected)
{
    if (m_scenes.isEmpty())
        return;
    for (int i = 0; i < m_scenes.size(); ++i) {
        QVariantMap row = m_scenes.at(i).toMap();
        row.insert(QStringLiteral("selected"), selected);
        m_scenes[i] = row;
    }
    emit listChanged();
}

int SceneDetectController::selectedSceneCount() const
{
    int count = 0;
    for (const QVariant &v : m_scenes) {
        if (v.toMap().value(QStringLiteral("selected"), true).toBool())
            ++count;
    }
    return count;
}

QList<drift::Region> SceneDetectController::timelineSlices(const QVariantList &sceneIndices) const
{
    QList<drift::Region> out;
    if (m_scenes.isEmpty())
        return out;
    const drift::Clip *clip = findAnalyzedClip(m_app->m_project, m_sceneClipId);
    if (!clip)
        return out;

    QSet<int> filterIdx;
    for (const QVariant &v : sceneIndices) {
        bool ok = false;
        const int idx = v.toInt(&ok);
        if (ok)
            filterIdx.insert(idx);
    }

    for (int i = 0; i < m_scenes.size(); ++i) {
        const QVariantMap row = m_scenes.at(i).toMap();
        if (!filterIdx.isEmpty()) {
            if (!filterIdx.contains(i))
                continue;
        } else if (!row.value(QStringLiteral("selected"), true).toBool()) {
            continue;
        }
        const double tlA = sourceToTimeline(*clip, row.value(QStringLiteral("sourceStart")).toDouble());
        const double tlB = sourceToTimeline(*clip, row.value(QStringLiteral("sourceEnd")).toDouble());
        const drift::TimeUs sUs = drift::secondsToUs(qMin(tlA, tlB));
        const drift::TimeUs eUs = drift::secondsToUs(qMax(tlA, tlB));
        if (eUs <= sUs + 10'000)
            continue;
        const QStringList labels = row.value(QStringLiteral("labels")).toStringList();
        const QString suffix = labels.isEmpty() ? QString() : QStringLiteral(" - %1").arg(labels.first());
        drift::Region reg;
        reg.id = QStringLiteral("scene_%1").arg(i + 1);
        reg.startUs = sUs;
        reg.endUs = eUs;
        reg.label = QStringLiteral("Scene %1%2").arg(i + 1).arg(suffix);
        out.append(reg);
    }
    return out;
}

bool SceneDetectController::sceneMatches(const QVariantMap &scene, const QString &label, double minScore)
{
    if (scene.value(QStringLiteral("score")).toDouble() < minScore)
        return false;
    if (label.isEmpty())
        return true;
    return scene.value(QStringLiteral("labels")).toStringList().contains(label, Qt::CaseInsensitive);
}

QList<double> SceneDetectController::cutTimes(double minScore, const QString &label) const
{
    if (m_scenes.isEmpty())
        return {};

    const drift::Clip *clip = nullptr;
    for (const drift::Track &track : m_app->m_project.tracks()) {
        for (const drift::Clip &candidate : track.clips) {
            if (candidate.id == m_sceneClipId) {
                clip = &candidate;
                break;
            }
        }
    }
    if (!clip)
        return {};

    QList<double> times;
    for (const QVariant &value : m_scenes) {
        const QVariantMap scene = value.toMap();
        // Scene 0 opens at the clip's own start, which is not a cut.
        if (scene.value(QStringLiteral("index")).toInt() == 0)
            continue;
        if (!sceneMatches(scene, label, minScore))
            continue;
        times.append(sourceToTimeline(*clip, scene.value(QStringLiteral("sourceStart")).toDouble()));
    }
    // Reverse playback maps later source times to earlier timeline ones.
    std::sort(times.begin(), times.end());
    return times;
}

QVariantMap SceneDetectController::splitClipAtScenes(int trackIndex, int clipIndex, double minScore,
                                                     const QString &label, double minGap)
{
    // Read the boundaries before touching anything. Unlike beats the analysis survives edits,
    // but the times are relative to the clip being cut, and each cut renumbers what follows.
    const QList<double> times = cutTimes(minScore, label);
    if (times.isEmpty()) {
        return QVariantMap{{QStringLiteral("error"), QStringLiteral("not_found")},
                           {QStringLiteral("message"),
                            QStringLiteral("No scene analysis for that clip — call detect_scenes first")}};
    }
    return m_app->splitClipAtTimes(trackIndex, clipIndex, times, qMax(0.0, minGap),
                                   QStringLiteral("Split on scenes"),
                                   QStringLiteral("No scene boundaries fall inside that clip"));
}

int SceneDetectController::bookmarkScenes(double minScore, const QString &label,
                                          const QString &labelPrefix)
{
    return m_app->addBookmarksAtTimes(cutTimes(minScore, label), 0.0, 0.0, false, labelPrefix,
                                      QStringLiteral("Bookmark scenes"));
}

void SceneDetectController::splitAtScenes(int trackIndex, int clipIndex)
{
    const QVariantMap result = splitClipAtScenes(trackIndex, clipIndex, 0.0, {}, 0.1);
    if (result.contains(QStringLiteral("error"))) {
        m_app->setLastMessage(tr("No scene cuts fall inside this clip"), QStringLiteral("warning"));
        return;
    }
    m_app->setLastMessage(tr("Split into %n scene(s)", nullptr, result.value(QStringLiteral("clips")).toList().size()));
}

void SceneDetectController::addMarkersAtScenes()
{
    const int added = bookmarkScenes(0.0, {}, tr("Scene"));
    if (added > 0)
        m_app->setLastMessage(tr("Added %n marker(s)", nullptr, added));
    else
        m_app->setLastMessage(tr("No new markers to add"), QStringLiteral("warning"));
}
