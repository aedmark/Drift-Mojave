#include "engine/audio/AudioMixer.h"

#include "engine/packages/audio/AudioEffectCatalog.h"
#include "engine/decode/readers/ClipReaderPool.h"
#include "engine/packages/transitions/TransitionCatalog.h"
#include "core/project/clip/Clip.h"
#include "core/edit/TimelineOps.h"
#include "core/project/Transition.h"

#include <QtMath>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

namespace {

// Summing several clips, each with up to 2.0 of gain, regularly overshoots. Clamping squared off
// the peaks; this rounds them instead, asymptotically approaching full scale so the result can
// never exceed 1.0 however hard the mix is driven. Stateless — no attack, no release, no pumping
// across the timeline, nothing to reset on seek.
//
// The knee sits just under full scale on purpose. Anything lower colours audio that was never
// going to clip: normal material crosses -3 dBFS on every peak, so a knee down there is an
// always-on waveshaper rather than a safety net.
constexpr float kSoftClipKnee = 0.95f; // -0.45 dBFS

float softClip(float sample)
{
    const float magnitude = std::fabs(sample);
    if (magnitude <= kSoftClipKnee)
        return sample;

    const float over = (magnitude - kSoftClipKnee) / (1.0f - kSoftClipKnee);
    const float shaped = kSoftClipKnee + (1.0f - kSoftClipKnee) * std::tanh(over);
    return std::copysign(shaped, sample);
}

double volumeForClip(const drift::Clip &clip, drift::TimeUs timelineUs)
{
    double vol = 1.0;
    if (!clip.volume.isEmpty()) {
        const drift::TimeUs relative = qMax<drift::TimeUs>(0, timelineUs - clip.timelineStart);
        vol = qBound(0.0, clip.volume.evaluateAt(relative), 2.0);
    }
    return vol * qBound(0.01, clip.normalizeGain, 16.0);
}

void applyClipAudioSwitches(QVector<float> &out, const drift::Clip &clip)
{
    const bool needMode = clip.audioChannelMode != drift::AudioChannelMode::Stereo;
    const bool needInvert = clip.invertPhase;
    if (!needMode && !needInvert)
        return;

    const int frames = out.size() / 2;
    for (int i = 0; i < frames; ++i) {
        float l = out[i * 2];
        float r = out[i * 2 + 1];
        switch (clip.audioChannelMode) {
        case drift::AudioChannelMode::LeftOnly:
            r = l;
            break;
        case drift::AudioChannelMode::RightOnly:
            l = r;
            break;
        case drift::AudioChannelMode::CombineMono: {
            const float m = 0.5f * (l + r);
            l = m;
            r = m;
            break;
        }
        case drift::AudioChannelMode::SwapChannels:
            std::swap(l, r);
            break;
        case drift::AudioChannelMode::Stereo:
        default:
            break;
        }
        if (needInvert) {
            l = -l;
            r = -r;
        }
        out[i * 2] = l;
        out[i * 2 + 1] = r;
    }
}

// Balance law: attenuate one side, leave the other alone. Unity at centre, unlike a
// constant-power sin/cos pan, which would drop every existing clip's level by 3 dB the moment
// this shipped.
void panGainsForClip(const drift::Clip &clip, float *leftOut, float *rightOut)
{
    const double pan = qBound(-1.0, clip.pan, 1.0);
    *leftOut = static_cast<float>(qMin(1.0, 1.0 - pan));
    *rightOut = static_cast<float>(qMin(1.0, 1.0 + pan));
}

void panGainsForPan(double pan, float *leftOut, float *rightOut)
{
    const double clamped = qBound(-1.0, pan, 1.0);
    *leftOut = static_cast<float>(qMin(1.0, 1.0 - clamped));
    *rightOut = static_cast<float>(qMin(1.0, 1.0 + clamped));
}

void panGainsForTrack(const drift::Track &track, float *leftOut, float *rightOut)
{
    panGainsForPan(track.pan, leftOut, rightOut);
}

double transitionGainForClip(const drift::Track &track, const drift::Clip &clip, drift::TimeUs timelineUs,
                             const drift::AudioTransitionEdge &edge)
{
    drift::TimeUs windowStart = 0;
    drift::TimeUs windowEnd = 0;
    const drift::Transition *transition = drift::activeTransitionAt(track, timelineUs, windowStart, windowEnd);
    if (!transition)
        return 1.0;

    const double p = drift::transitionProgress(*transition, timelineUs, windowStart, windowEnd);
    const TransitionPresetEntry *def = transitionDefForId(transition->kindId);
    const QString curve = def ? def->audioCurve : QStringLiteral("crossfade");
    // Clips that only touch: each side crossfades when it has media past the cut, and dips when
    // it doesn't. Overlapping clips have real audio across the window already.
    if (clip.id == transition->fromClipId) {
        const QString side = edge.ownsOut ? drift::effectiveAudioCurve(curve, edge.outHasHandle) : curve;
        return drift::transitionAudioGains(side, p).outgoing;
    }
    if (clip.id == transition->toClipId) {
        const QString side = edge.ownsIn ? drift::effectiveAudioCurve(curve, edge.inHasHandle) : curve;
        return drift::transitionAudioGains(side, p).incoming;
    }
    return 1.0;
}

constexpr drift::TimeUs kTimelineGapToleranceUs = 2'000; // ~2 ms: allow frame rounding between blocks

drift::TimeUs framesToUs(int frames, int sampleRate)
{
    return static_cast<drift::TimeUs>(static_cast<int64_t>(frames) * drift::kUsPerSecond / sampleRate);
}

// Everything about a clip that decides where a timeline position lands in its source. When one of
// them moves, a running retimer's cursor is describing a mapping that no longer exists, so the
// stream has to restart — that is what makes dragging the speed slider during playback safe.
// The curve is sampled through speedAt(), which is const and allocation-free by design, rather
// than by walking its point list while the GUI thread may be rewriting it.
quint64 clipAudioIdentity(const drift::Clip &clip)
{
    return qHashMulti(0, clip.path, clip.srcIn, clip.srcOut, clip.timelineStart, clip.timelineDuration,
                      clip.reverse, clip.preservePitch, clip.speed, clip.pitchSemitones, clip.lockPitchToStretch,
                      static_cast<int>(clip.audioChannelMode), clip.invertPhase,
                      clip.speedCurve.isEmpty(), clip.speedCurve.speedAt(0.0),
                      clip.speedCurve.speedAt(0.25), clip.speedCurve.speedAt(0.5),
                      clip.speedCurve.speedAt(0.75), clip.speedCurve.speedAt(1.0));
}

} // namespace

// Silence outside the clip means this is safe to call for a preroll window that runs off the
// clip's front edge.
namespace {

// A block that runs past the clip's end still reads a full block of source (the decoder and the
// retimer both need the continuity), so whatever lies beyond srcOut would otherwise be heard: up
// to a block of the audio a cut was meant to remove, and a click where it stops.
void silencePastEnd(QVector<float> &out, drift::TimeUs winStartUs, drift::TimeUs audibleEndUs, int sampleRate)
{
    const qsizetype frames = out.size() / 2;
    const int64_t tail = ((audibleEndUs - winStartUs) * sampleRate + drift::kUsPerSecond - 1) / drift::kUsPerSecond;
    for (qsizetype i = std::clamp<qsizetype>(static_cast<qsizetype>(tail), 0, frames); i < frames; ++i) {
        out[i * 2] = 0.0f;
        out[i * 2 + 1] = 0.0f;
    }
}

// The pass of a looped clip that `timelineUs` falls in, as a plain clip covering just that stretch
// of the timeline and the matching part of the range.
drift::Clip loopPassAt(const drift::Clip &clip, drift::TimeUs timelineUs)
{
    const drift::TimeUs range = clip.srcOut - clip.srcIn;
    const double speed = clip.effectiveSpeed();
    const drift::TimeUs rel = qBound(drift::TimeUs{0}, timelineUs - clip.timelineStart, clip.timelineDuration - 1);
    const drift::TimeUs pass = (clip.loopOffsetUs + clip.sourceDeltaForTimelineDelta(rel)) / range;
    const auto boundary = [&](drift::TimeUs k) {
        return qBound(drift::TimeUs{0},
                      static_cast<drift::TimeUs>(llround(static_cast<double>(k * range - clip.loopOffsetUs) / speed)),
                      clip.timelineDuration);
    };
    drift::TimeUs startRel = boundary(pass);
    drift::TimeUs endRel = boundary(pass + 1);
    // Rounding can put rel a microsecond outside the pass it was computed from.
    if (rel < startRel)
        startRel = rel;
    if (rel >= endRel)
        endRel = qMin(clip.timelineDuration, rel + 1);

    const drift::TimeUs startOffset = pass == 0 ? clip.loopOffsetUs : 0;
    const drift::TimeUs endOffset =
        qMin(range, startOffset + clip.sourceDeltaForTimelineDelta(endRel - startRel));

    drift::Clip out = clip;
    out.loop = false;
    out.loopOffsetUs = 0;
    out.timelineStart = clip.timelineStart + startRel;
    out.timelineDuration = endRel - startRel;
    if (clip.reverse) {
        out.srcOut = clip.srcOut - startOffset;
        out.srcIn = clip.srcOut - endOffset;
    } else {
        out.srcIn = clip.srcIn + startOffset;
        out.srcOut = clip.srcIn + endOffset;
    }
    return out;
}

} // namespace

QVector<float> AudioMixer::readClipAudio(const drift::Clip &clip, quint64 streamId,
                                         drift::TimeUs winStartUs, int outFrames, int sampleRate,
                                         drift::ClipAudioRetimer *retimer, const SourceReader &source,
                                         drift::TimeUs audibleStartUs, drift::TimeUs audibleEndUs)
{
    QVector<float> out;
    readClipAudio(out, clip, streamId, winStartUs, outFrames, sampleRate, retimer, source,
                  audibleStartUs, audibleEndUs);
    return out;
}

void AudioMixer::readClipAudio(QVector<float> &out, const drift::Clip &clip, quint64 streamId,
                               drift::TimeUs winStartUs, int outFrames, int sampleRate,
                               drift::ClipAudioRetimer *retimer, const SourceReader &source,
                               drift::TimeUs audibleStartUs, drift::TimeUs audibleEndUs)
{
    out.resize(qMax(0, outFrames) * 2);
    std::fill(out.begin(), out.end(), 0.0f);
    if (outFrames <= 0)
        return;

    // A looped clip is read one pass at a time, each as a plain clip; the source jumps back to the
    // head of the range at every boundary. Transition handles are not extended past its edges.
    if (clip.loops()) {
        QVector<float> part;
        int done = 0;
        while (done < outFrames) {
            const drift::TimeUs t = winStartUs + framesToUs(done, sampleRate);
            if (t >= clip.timelineEnd())
                break;
            const drift::Clip pass = loopPassAt(clip, qMax(t, clip.timelineStart));
            const int64_t untilEnd =
                ((pass.timelineEnd() - t) * sampleRate + drift::kUsPerSecond - 1) / drift::kUsPerSecond;
            const int frames = static_cast<int>(std::clamp<int64_t>(untilEnd, 1, outFrames - done));
            readClipAudio(part, pass, streamId, t, frames, sampleRate, retimer, source, -1, -1);
            std::copy(part.cbegin(), part.cend(), out.begin() + done * 2);
            done += frames;
        }
        return;
    }

    // A remixed audio clip plays its planned sequence of beat-matched segments with 20 ms
    // equal-power overlaps at each joint.
    if (clip.hasRemix()) {
        const auto &segs = clip.remix.plan;
        drift::Clip plainSeg = clip;
        plainSeg.remix.clear();
        plainSeg.loop = false;
        plainSeg.loopOffsetUs = 0;
        plainSeg.speed = 1.0;
        plainSeg.speedCurve.clear();
        plainSeg.velocityEnvelope.clear();
        plainSeg.reverse = false;

        QVector<float> part;
        const drift::TimeUs winDurUs = framesToUs(outFrames, sampleRate);
        const drift::TimeUs winEndUs = winStartUs + winDurUs;

        drift::TimeUs segRelStartUs = 0;
        for (int i = 0; i < segs.size(); ++i) {
            const drift::MusicRemixSegment &seg = segs.at(i);
            const drift::TimeUs segDurUs = seg.rawDurationUs();
            const drift::TimeUs xfIn = (i > 0) ? clip.remix.effectiveCrossfadeUs(i - 1) : 0;
            const drift::TimeUs xfOut = (i + 1 < segs.size()) ? clip.remix.effectiveCrossfadeUs(i) : 0;

            const drift::TimeUs segTlStart = clip.timelineStart + segRelStartUs;
            const drift::TimeUs segTlEnd = segTlStart + segDurUs;
            const drift::TimeUs effStart =
                (i == 0 && audibleStartUs >= 0) ? qMin(audibleStartUs, segTlStart) : segTlStart;
            const drift::TimeUs effEnd =
                (i + 1 == segs.size() && audibleEndUs >= 0) ? qMax(audibleEndUs, segTlEnd) : segTlEnd;

            if (winEndUs > effStart && winStartUs < effEnd) {
                plainSeg.timelineStart = segTlStart;
                plainSeg.timelineDuration = segDurUs;
                plainSeg.srcIn = seg.srcStartUs;
                plainSeg.srcOut = seg.srcEndUs;
                const quint64 segStreamId =
                    (i & 1) == 0 ? streamId : (streamId ^ 0x9E3779B97F4A7C15ULL);
                readClipAudio(part, plainSeg, segStreamId, winStartUs, outFrames, sampleRate, retimer, source,
                              i == 0 ? audibleStartUs : -1, i + 1 == segs.size() ? audibleEndUs : -1);

                const int copyFrames = qMin(outFrames, part.size() / 2);
                for (int f = 0; f < copyFrames; ++f) {
                    const drift::TimeUs t = winStartUs + framesToUs(f, sampleRate);
                    float gain = 1.0f;
                    if (xfIn > 0 && t >= segTlStart && t < segTlStart + xfIn) {
                        const double alpha = std::clamp(
                            static_cast<double>(t - segTlStart) / static_cast<double>(xfIn), 0.0, 1.0);
                        gain *= static_cast<float>(std::sin(0.5 * M_PI * alpha));
                    }
                    if (xfOut > 0 && t >= segTlEnd - xfOut && t < segTlEnd) {
                        const double beta = std::clamp(
                            static_cast<double>(t - (segTlEnd - xfOut)) / static_cast<double>(xfOut), 0.0, 1.0);
                        gain *= static_cast<float>(std::cos(0.5 * M_PI * beta));
                    }
                    out[f * 2] += part[f * 2] * gain;
                    out[f * 2 + 1] += part[f * 2 + 1] * gain;
                }
            }
            if (i + 1 < segs.size())
                segRelStartUs += segDurUs - xfOut;
        }
        return;
    }

    const drift::TimeUs startUs = audibleStartUs >= 0 ? qMin(audibleStartUs, clip.timelineStart) : clip.timelineStart;
    const drift::TimeUs endUs = audibleEndUs >= 0 ? qMax(audibleEndUs, clip.timelineEnd()) : clip.timelineEnd();
    // Inside the clip this is exactly timelineToSourceUs; only a handle needs the unclamped form.
    const bool extended = startUs < clip.timelineStart || endUs > clip.timelineEnd();
    const auto toSource = [&clip, extended](drift::TimeUs t) {
        return extended ? clip.timelineToSourceUsUnclamped(t) : clip.timelineToSourceUs(t);
    };

    const drift::TimeUs winDurUs = framesToUs(outFrames, sampleRate);
    const drift::TimeUs winEndUs = winStartUs + winDurUs;
    if (winEndUs <= startUs || winStartUs >= endUs)
        return; // window is entirely outside the clip — pure silence

    // Clamp the window to the clip; frames before the clip's start stay as the leading zeros above.
    const drift::TimeUs playStartUs = qMax(winStartUs, startUs);
    const int leadFrames = static_cast<int>(((playStartUs - winStartUs) * sampleRate) / drift::kUsPerSecond);
    const int wantFrames = outFrames - leadFrames;
    if (wantFrames <= 0)
        return;

    // Whether a clip is retimed or pitch-shifted is a property of the clip, not of the moment. A ramp that
    // happens to pass through 1.0 in this block still goes through the stretcher: bypassing it for one
    // block would skip the source read, leave the retimer's cursor where it was, and re-enter the
    // stream with a hole in it.
    if (!clip.hasSpeedCurve() && !clip.hasVelocityEnvelope() && qFuzzyCompare(clip.effectiveSpeed(), 1.0)
        && std::abs(clip.pitchSemitones) <= 1e-4) {
        // Frame counts are derived in the sample domain, never by going through microseconds. A
        // block whose duration is not a whole number of microseconds — 1024 frames at 48 kHz is
        // 21333.33 — used to truncate twice, once into µs and once back out, and ask the decoder
        // for 1023 frames to fill 1024. The frame left behind stayed at the buffer's initial zero,
        // putting a single-sample dropout on every block boundary: a periodic impulse, which is a
        // harmonic comb all the way to Nyquist.
        const drift::TimeUs sourceSpanUs = qMax<drift::TimeUs>(1, framesToUs(wantFrames, sampleRate));
        // Reverse reads the block ahead of the mapped position and flips it below.
        const drift::TimeUs sourceStartUs =
            clip.reverse ? qMax<drift::TimeUs>(0, toSource(playStartUs) - sourceSpanUs)
                         : toSource(playStartUs);

        const int got =
            source ? source(sourceStartUs, wantFrames, out.data() + leadFrames * 2)
                   : ClipReaderPool::instance().readAudioInterleaved(
                         clip.path, streamId, sourceStartUs, wantFrames, sampleRate,
                         out.data() + leadFrames * 2, clip.audioStreamIndex);
        if (got > 1 && clip.reverse) {
            for (int i = leadFrames, j = leadFrames + got - 1; i < j; ++i, --j) {
                std::swap(out[i * 2], out[j * 2]);
                std::swap(out[i * 2 + 1], out[j * 2 + 1]);
            }
        }
        silencePastEnd(out, winStartUs, endUs, sampleRate);
        applyClipAudioSwitches(out, clip);
        return;
    }

    if (!retimer)
        return;

    // Take the ramp's average over the block rather than its value at the left edge: differencing
    // the mapping is the curve's integral, so the audio cannot slowly slide against the picture
    // over a long ramp. The exception is the final, partly-overhanging block — timelineToSourceUs
    // clamps at the clip's end, so differencing there would under-report the rate.
    const drift::TimeUs blockEndUs = playStartUs + framesToUs(wantFrames, sampleRate);
    double tempo = clip.effectiveSpeed();
    if (clip.hasVelocityEnvelope()) {
        const double v = clip.velocityEnvelope.velocityAtTimelineOffset(
            playStartUs - clip.timelineStart, clip.timelineDuration);
        if (v <= 0.001) {
            silencePastEnd(out, winStartUs, winEndUs, sampleRate);
            return;
        }
        tempo = v;
    } else if (clip.hasSpeedCurve()) {
        tempo = blockEndUs <= clip.timelineEnd()
                    ? static_cast<double>(clip.timelineToSourceUs(blockEndUs)
                                          - clip.timelineToSourceUs(playStartUs))
                          / static_cast<double>(blockEndUs - playStartUs)
                    : clip.speedCurve.speedAtTimelineOffset(playStartUs - clip.timelineStart,
                                                            clip.srcOut - clip.srcIn);
    }

    drift::ClipAudioBlock block;
    block.identity = clipAudioIdentity(clip);
    block.sampleRate = sampleRate;
    block.timelineStartUs = playStartUs;
    // For a reversed clip this is already the source position of the first sample in playback
    // order, which is exactly what the retimer's cursor means; it walks backwards from there.
    block.sourceStartUs = toSource(playStartUs);
    // Varispeed needs the magnitude of a reversed curve; the pull handles direction.
    const bool lockPitch = clip.lockPitchToStretch || !clip.preservePitch;
    block.tempo = lockPitch && clip.reverse && clip.hasSpeedCurve() ? std::abs(tempo) : tempo;
    block.pitchSemitones = clip.pitchSemitones;
    block.lockPitchToStretch = lockPitch;
    block.preservePitch = !lockPitch;
    block.reverse = clip.reverse;

    const QString path = clip.path;
    const int audioStreamIndex = clip.audioStreamIndex;
    retimer->process(
        block,
        [&path, &source, streamId, sampleRate, audioStreamIndex](drift::TimeUs sourceStartUs, int frames,
                                                                 float *dst) {
            if (source)
                return source(sourceStartUs, frames, dst);
            return ClipReaderPool::instance().readAudioInterleaved(path, streamId, sourceStartUs, frames,
                                                                   sampleRate, dst, audioStreamIndex);
        },
        wantFrames, out.data() + leadFrames * 2);
    silencePastEnd(out, winStartUs, endUs, sampleRate);
    applyClipAudioSwitches(out, clip);
}

namespace {

constexpr int kMaxCompositeDepth = 4;

void trackFaderScalesAt(const drift::Track &track, drift::TimeUs t, float trackVol,
                        float trackPanL, float trackPanR, bool hasVolEnv, bool hasPanEnv,
                        bool hasMuteEnv, float *outL, float *outR)
{
    if (hasMuteEnv && track.muteEnvelope.evaluateAt(t) < 0.5) {
        *outL = 0.0f;
        *outR = 0.0f;
        return;
    }
    const float envVol =
        hasVolEnv ? static_cast<float>(std::clamp(track.volumeEnvelope.evaluateAt(t), 0.0, 2.0))
                  : 1.0f;
    float tPanL = trackPanL;
    float tPanR = trackPanR;
    if (hasPanEnv) {
        const double effectivePan = qBound(-1.0, track.pan + track.panEnvelope.evaluateAt(t), 1.0);
        panGainsForPan(effectivePan, &tPanL, &tPanR);
    }
    *outL = trackVol * envVol * tPanL;
    *outR = trackVol * envVol * tPanR;
}

void applyTrackFaderToBuffer(float *buffer, const drift::Track &track, drift::TimeUs timelineStartUs,
                             int sampleCount, int sampleRate)
{
    if (!buffer || sampleCount <= 0 || sampleRate <= 0)
        return;
    float trackPanL = 1.0f;
    float trackPanR = 1.0f;
    panGainsForTrack(track, &trackPanL, &trackPanR);
    const float trackVol = static_cast<float>(qMax(0.0, track.volume));
    const bool hasVolEnv = !track.volumeEnvelope.isEmpty() && track.volumeEnvelope.enabled();
    const bool hasPanEnv = !track.panEnvelope.isEmpty() && track.panEnvelope.enabled();
    const bool hasMuteEnv = !track.muteEnvelope.isEmpty() && track.muteEnvelope.enabled();

    constexpr int kGainStep = 32;
    auto evalAt = [&](int frame, float *lOut, float *rOut) {
        const drift::TimeUs t =
            timelineStartUs
            + static_cast<drift::TimeUs>((static_cast<int64_t>(frame) * drift::kUsPerSecond) / sampleRate);
        trackFaderScalesAt(track, t, trackVol, trackPanL, trackPanR, hasVolEnv, hasPanEnv,
                           hasMuteEnv, lOut, rOut);
    };
    float scaleLA = 0.0f;
    float scaleRA = 0.0f;
    evalAt(0, &scaleLA, &scaleRA);
    for (int start = 0; start < sampleCount; start += kGainStep) {
        const int end = qMin(sampleCount, start + kGainStep);
        float scaleLB = 0.0f;
        float scaleRB = 0.0f;
        evalAt(end < sampleCount ? end : sampleCount - 1, &scaleLB, &scaleRB);
        const int span = end < sampleCount ? kGainStep : qMax(1, sampleCount - 1 - start);
        const float slopeL = (scaleLB - scaleLA) / float(span);
        const float slopeR = (scaleRB - scaleRA) / float(span);
        for (int i = start; i < end; ++i) {
            const float step = float(i - start);
            buffer[i * 2] *= (scaleLA + slopeL * step);
            buffer[i * 2 + 1] *= (scaleRA + slopeR * step);
        }
        scaleLA = scaleLB;
        scaleRA = scaleRB;
    }
}

void accumulateClipAudio(const drift::Project &project, const drift::Clip &clip,
                         const drift::Track &track, drift::TimeUs timelineStartUs,
                         int sampleCount, int sampleRate, float *mixBuffer,
                         QMutex &stateMutex,
                         QHash<QString, std::shared_ptr<ClipAudioState>> &clipAudio,
                         const QList<const drift::Clip *> &laneClips, size_t laneKey,
                         quint64 streamSalt, int depth,
                         quint64 snapshotSerial, float *outPeakL = nullptr,
                         float *outPeakR = nullptr, bool applyTrackFader = true)
{
    if (clip.path.isEmpty() && clip.sequenceId.isEmpty())
        return;
    if (!clip.sequenceId.isEmpty()
        && (depth >= kMaxCompositeDepth || !project.hasSequence(clip.sequenceId)))
        return;

    const drift::TimeUs bufferEndUs = timelineStartUs + static_cast<drift::TimeUs>(
                                                            (static_cast<int64_t>(sampleCount) * drift::kUsPerSecond)
                                                            / sampleRate);

    // A transition across a butt cut can play this clip into the media past its edges.
    drift::AudioTransitionEdge edge;
    if (!track.transitions.isEmpty())
        edge = drift::audioTransitionEdgeFor(track, clip, drift::sourceDurationForClip(project, clip));
    const drift::TimeUs audibleStartUs = clip.timelineStart - edge.extendBeforeUs;
    const drift::TimeUs audibleEndUs = clip.timelineEnd() + edge.extendAfterUs;

    if (bufferEndUs <= audibleStartUs || timelineStartUs >= audibleEndUs)
        return;

    const drift::TimeUs blockDurUs = static_cast<drift::TimeUs>(
        (static_cast<int64_t>(sampleCount) * drift::kUsPerSecond) / sampleRate);

    // Hold a strong reference rather than pointing into the hash. mix() runs on the audio thread
    // while resetClipAudioState() clears this hash from the GUI thread on every seek, play and
    // pause: an unguarded operator[] can rehash underneath that clear(), and a reference into the
    // hash dangles the moment clear() drops the last owner — the state's buffers are then freed
    // while this thread is still processing into them.
    //
    // Looked up unconditionally, above the effects branch: a retimed clip needs its stretcher
    // whether or not it also has an effect chain.
    std::shared_ptr<ClipAudioState> statePtr;
    {
        QMutexLocker locker(&stateMutex);
        statePtr = clipAudio.value(clip.id);
        if (!statePtr) {
            statePtr = std::make_shared<ClipAudioState>();
            clipAudio.insert(clip.id, statePtr);
        }
    }
    // Safe even if the hash is cleared right now: this copy keeps the state alive until the block
    // finishes, and the next block simply builds a fresh one.
    ClipAudioState &state = *statePtr;

    const quint64 streamId = ClipReaderPool::streamIdForClip(clip.id) ^ streamSalt;

    // A composite's source is its nested timeline's mix, read at the clip's source time.
    AudioMixer::SourceReader source;
    if (!clip.sequenceId.isEmpty()) {
        if (!state.nestedMixer) {
            state.nestedView = std::make_shared<drift::Project>();
            state.nestedMixer = std::make_shared<AudioMixer>();
            state.nestedMixer->setMasterClipEnabled(false);
            state.nestedMixer->setNesting(qHashMulti(streamSalt, clip.id), depth + 1);
            state.nestedMixer->setProject(state.nestedView.get());
        }
        // Refreshed whenever the project changed so edits inside the composite are heard; the
        // address stays put, so the nested mixer keeps its per-clip state. Keyed on the snapshot
        // serial, not its address: a new snapshot can be allocated where a freed one was.
        if (snapshotSerial == 0 || state.nestedSerial != snapshotSerial) {
            *state.nestedView = project.sequenceView(clip.sequenceId);
            state.nestedSerial = snapshotSerial;
        }
        AudioMixer *nested = state.nestedMixer.get();
        source = [nested, sampleRate](drift::TimeUs sourceStartUs, int frames, float *dst) {
            nested->mix(sourceStartUs, frames, sampleRate, dst);
            return frames;
        };
    }

    QVector<float> &chunk = state.chunk;
    // The asset's Media Pool FX stack (upstream, pre-timeline VEGAS parity) plus the clip's
    // own stack plus whatever the nested audio lanes on its track contribute right now.
    // A lane can begin and end part-way through a clip, so this list changes shape mid-clip
    // — which is exactly the case the rebuild check below exists to cover.
    const drift::MediaAsset *asset = project.asset(clip.assetId);
    const bool hasAssetAudioFx = asset && !asset->audioEffects.isEmpty();
    if (!clip.audioEffects.isEmpty() || !laneClips.isEmpty() || hasAssetAudioFx) {
        drift::AudioEffectRack &rack = state.rack;
        const size_t combinedKey = qHashMulti(laneKey, hasAssetAudioFx ? asset->audioEffects.size() : 0);
        if (snapshotSerial == 0 || state.effectSpecsSerial != snapshotSerial
            || state.effectSpecsKey != combinedKey) {
            // Specs are built per owner: keyframe times count from the start of the clip that
            // carries the effect, which for a lane's effects is the adjustment, not this clip.
            state.effectSpecs.clear();
            if (hasAssetAudioFx) {
                // Media pool audio FX run upstream of clip audio FX.
                // Keyframe times for asset-level effects are relative to source time 0,
                // which aligns to timeline time (clip.timelineStart - clip.srcIn).
                state.effectSpecs += audioEffectSpecsFor(asset->audioEffects, clip.timelineStart - clip.srcIn);
            }
            state.effectSpecs += audioEffectSpecsFor(clip.audioEffects, clip.timelineStart);
            for (const drift::Clip *adjustment : laneClips)
                state.effectSpecs += audioEffectSpecsFor(adjustment->audioEffects, adjustment->timelineStart);
            state.effectSpecsSerial = snapshotSerial;
            state.effectSpecsKey = combinedKey;
        }

        const drift::TimeUs lastEndUs = rack.lastTimelineEndUs();
        const bool continuous = lastEndUs >= 0
                                && qAbs(timelineStartUs - lastEndUs) <= kTimelineGapToleranceUs;

        // A rebuild means the stages themselves are new and hold no history, so it is as much a
        // discontinuity as a seek. Without this, a lane starting mid-clip opens its tail cold.
        bool rebuilt = false;
        const bool active =
            rack.configure(state.effectSpecs, sampleRate, &rebuilt);
        if (active && (!continuous || rebuilt)) {
            // Warm the stages on the audio immediately before this block. That is what makes an
            // echo tail already present after a seek instead of fading in from silence, and what
            // lines up a latent stage instead of leaving it permanently late.
            const int primeFrames = rack.primeFrames();
            const drift::TimeUs primeStartUs =
                timelineStartUs
                - static_cast<drift::TimeUs>((static_cast<int64_t>(primeFrames) * drift::kUsPerSecond)
                                             / sampleRate);
            rack.reset(primeStartUs);
            if (primeFrames > 0) {
                // The preroll window ends exactly where this block starts, so the retimer sees one
                // continuous stream across the two reads and does not restart between them.
                AudioMixer::readClipAudio(state.preroll, clip, streamId, primeStartUs, primeFrames,
                                          sampleRate, &state.retimer, source, audibleStartUs,
                                          audibleEndUs);
                rack.warmUp(state.preroll.constData(), primeFrames, primeStartUs);
            }
        }

        AudioMixer::readClipAudio(chunk, clip, streamId, timelineStartUs, sampleCount, sampleRate,
                                  &state.retimer, source, audibleStartUs, audibleEndUs);
        if (active)
            rack.process(chunk.data(), sampleCount, timelineStartUs);
        rack.setLastTimelineEndUs(timelineStartUs + blockDurUs);
    } else {
        AudioMixer::readClipAudio(chunk, clip, streamId, timelineStartUs, sampleCount, sampleRate,
                                  &state.retimer, source, audibleStartUs, audibleEndUs);
    }

    const int frames = static_cast<int>(qMin(static_cast<qsizetype>(sampleCount), chunk.size() / 2));
    // Pan is a plain scalar, so it is constant across the block — hoisted out of the loop.
    float panL = 1.0f;
    float panR = 1.0f;
    panGainsForClip(clip, &panL, &panR);
    float trackPanL = 1.0f;
    float trackPanR = 1.0f;
    panGainsForTrack(track, &trackPanL, &trackPanR);
    const float trackVol = static_cast<float>(qMax(0.0, track.volume));

    // The clip & track gain (volume keys, transition, fades, edge ramps, track volume/pan/mute envelopes)
    // is evaluated at control points every kGainStep frames and interpolated between them. Each evaluation
    // walks keyframes and the track's transitions; doing that per sample was most of the mixer's time, and at
    // 32 frames (under a millisecond) the steps are far finer than any of those curves change.
    constexpr int kGainStep = 32;
    const bool hasTrackVolumeEnv = !track.volumeEnvelope.isEmpty() && track.volumeEnvelope.enabled();
    const bool hasTrackPanEnv = !track.panEnvelope.isEmpty() && track.panEnvelope.enabled();
    const bool hasTrackMuteEnv = !track.muteEnvelope.isEmpty() && track.muteEnvelope.enabled();
    const auto channelScalesAt = [&](int frame, float *scaleLOut, float *scaleROut) {
        const drift::TimeUs t =
            timelineStartUs + static_cast<drift::TimeUs>((static_cast<int64_t>(frame) * drift::kUsPerSecond) / sampleRate);
        float tScaleL = 1.0f;
        float tScaleR = 1.0f;
        if (applyTrackFader) {
            trackFaderScalesAt(track, t, trackVol, trackPanL, trackPanR, hasTrackVolumeEnv,
                               hasTrackPanEnv, hasTrackMuteEnv, &tScaleL, &tScaleR);
        }
        // An edge a butt-cut transition covers is shaped by the transition alone.
        const float clipGain = static_cast<float>(volumeForClip(clip, t) * transitionGainForClip(track, clip, t, edge)
                                                  * clip.fadeMultiplier(t, edge.ownsIn, edge.ownsOut)
                                                  * clip.audioEdgeMultiplier(t, edge.ownsIn, edge.ownsOut));
        *scaleLOut = clipGain * panL * tScaleL;
        *scaleROut = clipGain * panR * tScaleR;
    };

    float peakL = 0.0f;
    float peakR = 0.0f;
    float scaleLA = 0.0f;
    float scaleRA = 0.0f;
    if (frames > 0)
        channelScalesAt(0, &scaleLA, &scaleRA);
    for (int start = 0; start < frames; start += kGainStep) {
        const int end = qMin(frames, start + kGainStep);
        // The span's far end: the next control point, or the block's last frame.
        float scaleLB = 0.0f;
        float scaleRB = 0.0f;
        channelScalesAt(end < frames ? end : frames - 1, &scaleLB, &scaleRB);
        const int span = end < frames ? kGainStep : qMax(1, frames - 1 - start);
        const float slopeL = (scaleLB - scaleLA) / float(span);
        const float slopeR = (scaleRB - scaleRA) / float(span);
        for (int i = start; i < end; ++i) {
            const float step = float(i - start);
            const float sampleL = chunk[i * 2] * (scaleLA + slopeL * step);
            const float sampleR = chunk[i * 2 + 1] * (scaleRA + slopeR * step);
            mixBuffer[i * 2] += sampleL;
            mixBuffer[i * 2 + 1] += sampleR;
            peakL = qMax(peakL, qAbs(sampleL));
            peakR = qMax(peakR, qAbs(sampleR));
        }
        scaleLA = scaleLB;
        scaleRA = scaleRB;
    }
    if (outPeakL)
        *outPeakL = qMax(*outPeakL, peakL);
    if (outPeakR)
        *outPeakR = qMax(*outPeakR, peakR);
}

} // namespace

QVector<float> AudioMixer::readClipGainedAudio(const drift::Project &project, const drift::Track &track,
                                               const drift::Clip &clip, quint64 streamId,
                                               drift::TimeUs winStartUs, int outFrames, int sampleRate)
{
    drift::AudioTransitionEdge edge;
    if (!track.transitions.isEmpty())
        edge = drift::audioTransitionEdgeFor(track, clip, drift::sourceDurationForClip(project, clip));

    drift::ClipAudioRetimer retimer;
    QVector<float> out;
    readClipAudio(out, clip, streamId, winStartUs, outFrames, sampleRate, &retimer, {},
                  clip.timelineStart - edge.extendBeforeUs, clip.timelineEnd() + edge.extendAfterUs);
    if (outFrames <= 0)
        return out;

    const auto gainAt = [&](int frame) {
        const drift::TimeUs t =
            winStartUs + static_cast<drift::TimeUs>((static_cast<int64_t>(frame) * drift::kUsPerSecond) / sampleRate);
        return static_cast<float>(volumeForClip(clip, t) * transitionGainForClip(track, clip, t, edge)
                                  * clip.fadeMultiplier(t, edge.ownsIn, edge.ownsOut)
                                  * clip.audioEdgeMultiplier(t, edge.ownsIn, edge.ownsOut));
    };
    // Same control-point stepping as accumulateClipAudio.
    constexpr int kGainStep = 32;
    float gainA = gainAt(0);
    for (int start = 0; start < outFrames; start += kGainStep) {
        const int end = qMin(outFrames, start + kGainStep);
        const float gainB = end < outFrames ? gainAt(end) : gainAt(outFrames - 1);
        const int span = end < outFrames ? kGainStep : qMax(1, outFrames - 1 - start);
        const float slope = (gainB - gainA) / float(span);
        for (int i = start; i < end; ++i) {
            const float gain = gainA + slope * float(i - start);
            out[i * 2] *= gain;
            out[i * 2 + 1] *= gain;
        }
        gainA = gainB;
    }
    return out;
}

void AudioMixer::setProject(const drift::Project *project)
{
    if (m_project != project) {
        QMutexLocker locker(&m_clipAudioMutex);
        m_clipAudio.clear();
        // A snapshot of the previous project must not outlive the switch.
        QMutexLocker snapshotLocker(&m_snapshotMutex);
        m_snapshot.reset();
        m_snapshotSerial = 0;
    }
    m_project = project;
}

void AudioMixer::setSnapshot(std::shared_ptr<const drift::Project> snapshot, quint64 serial)
{
    QMutexLocker locker(&m_snapshotMutex);
    m_snapshot = std::move(snapshot);
    m_snapshotSerial = m_snapshot ? serial : 0;
}

void AudioMixer::resetClipAudioState()
{
    {
        QMutexLocker locker(&m_clipAudioMutex);
        m_clipAudio.clear();
    }
    {
        QMutexLocker lock(&m_levelsMutex);
        m_trackLevels.clear();
        m_masterLevels = {0.0f, 0.0f};
        m_trackMeterPeaks.clear();
        m_masterMeterPeak = {0.0f, 0.0f};
        m_busLevels.clear();
        m_busMeterPeaks.clear();
    }
    // The decoders behind those clips are just as discontinuous. Their sequential fast path cannot
    // see a playhead move on its own — a forward seek shorter than its threshold reads as ordinary
    // playback — so it has to be told.
    ClipReaderPool::instance().resetAudioStreams();
}

namespace {

// Distinct from any clip id, which is always a UUID, so the bus can share the per-clip state hash
// and be torn down by resetClipAudioState() on seek along with everything else.
const QString kMasterBusStateKey = QStringLiteral("__master_bus__");

// The audio-kind adjustments on each track's nested lanes append their effects to each of that
// track's clips, which is the audio mirror of how a video lane folds into the clip's own layer
// pass. Standalone ones are the master bus: an audio track has no z-order, so "everything below"
// simply means the whole mix, and every live one contributes to a single chain.
AudioMixer::AudioAdjustments collectAudioAdjustments(const drift::Project &project)
{
    AudioMixer::AudioAdjustments result;
    const QList<drift::Track> &tracks = project.tracks();
    for (int i = 0; i < tracks.size(); ++i) {
        const drift::Track &track = tracks.at(i);
        if (!track.isAdjustment() || track.muted || track.hidden)
            continue;
        QList<const drift::Clip *> *target = &result.masterBus;
        if (track.isAdjustmentLane()) {
            const int parent = drift::adjustmentLaneParentIndex(project, i);
            if (parent < 0)
                continue;
            target = &result.lanes[parent];
        }
        for (const drift::Clip &adjustment : track.clips) {
            if (adjustment.adjustmentKind == drift::AdjustmentKind::AudioEffects
                && !adjustment.audioEffects.isEmpty())
                target->append(&adjustment);
        }
    }
    return result;
}

// The adjustments among `candidates` live at `timelineUs`, into `live`. Returns a key for that
// set, which is all that can change an effect chain within one snapshot.
size_t liveAdjustments(const QList<const drift::Clip *> &candidates, drift::TimeUs timelineUs,
                       QList<const drift::Clip *> &live)
{
    live.clear();
    size_t key = 0;
    for (const drift::Clip *adjustment : candidates) {
        if (!adjustment->activeAt(timelineUs))
            continue;
        live.append(adjustment);
        key = qHashMulti(key, adjustment->id);
    }
    return key;
}

// The subset of a track's live lane adjustments that applies to `hostClipId`: an adjustment pinned
// to a clip (linkedClipId) is that clip's alone, so across a crossfade the outgoing clip's audio
// chain stays off the incoming one.
size_t adjustmentsForClip(const QList<const drift::Clip *> &trackLive, const QString &hostClipId,
                          QList<const drift::Clip *> &live)
{
    live.clear();
    size_t key = 0;
    for (const drift::Clip *adjustment : trackLive) {
        if (!adjustment->linkedClipId.isEmpty() && adjustment->linkedClipId != hostClipId)
            continue;
        live.append(adjustment);
        key = qHashMulti(key, adjustment->id);
    }
    return key;
}

} // namespace

void processFixedEffectRack(const QString &stateKey, const QList<drift::Effect> &effects,
                            quint64 serial, drift::TimeUs timelineStartUs, int sampleCount,
                            int sampleRate, float *buffer, QMutex &stateMutex,
                            QHash<QString, std::shared_ptr<ClipAudioState>> &clipAudio)
{
    if (effects.isEmpty() || !buffer || sampleCount <= 0)
        return;
    std::shared_ptr<ClipAudioState> statePtr;
    {
        QMutexLocker locker(&stateMutex);
        statePtr = clipAudio.value(stateKey);
        if (!statePtr) {
            statePtr = std::make_shared<ClipAudioState>();
            clipAudio.insert(stateKey, statePtr);
        }
    }
    drift::AudioEffectRack &rack = statePtr->rack;
    const drift::TimeUs lastEndUs = rack.lastTimelineEndUs();
    const bool continuous =
        lastEndUs >= 0 && qAbs(timelineStartUs - lastEndUs) <= kTimelineGapToleranceUs;

    ClipAudioState &state = *statePtr;
    if (serial == 0 || state.effectSpecsSerial != serial) {
        state.effectSpecs = audioEffectSpecsFor(effects, 0);
        state.effectSpecsSerial = serial;
    }
    bool rebuilt = false;
    const bool active = rack.configure(state.effectSpecs, sampleRate, &rebuilt);
    if (active && (!continuous || rebuilt))
        rack.reset(timelineStartUs);
    if (active)
        rack.process(buffer, sampleCount, timelineStartUs);
}

void addScaledStereo(float *dst, const float *src, float gainL, float gainR, int totalFloats)
{
    for (int i = 0; i < totalFloats; i += 2) {
        dst[i] += src[i] * gainL;
        dst[i + 1] += src[i + 1] * gainR;
    }
}

void AudioMixer::mix(drift::TimeUs timelineStartUs, int sampleCount, int sampleRate,
                     float *interleavedStereoOut) const
{
    // Held for the whole block. The GUI thread keeps a reference to the previous snapshot until
    // the next swap, so letting go of this one here never frees a project on the audio thread.
    std::shared_ptr<const drift::Project> hold;
    quint64 serial = 0;
    {
        QMutexLocker locker(&m_snapshotMutex);
        hold = m_snapshot;
        serial = m_snapshotSerial;
    }
    const drift::Project *project = hold ? hold.get() : m_project;
    if (!interleavedStereoOut || sampleCount <= 0 || !project)
        return;

    m_realtimeLoudness.setSampleRate(sampleRate);
    std::memset(interleavedStereoOut, 0, static_cast<size_t>(sampleCount) * 2 * sizeof(float));

    const int totalFloats = sampleCount * 2;
    const QList<drift::Track> &tracks = project->tracks();
    const bool anySolo = drift::anyTrackSoloed(tracks);
    const QList<drift::AudioBus> &buses = project->audioBuses();
    bool anyBusSolo = false;
    QHash<QString, QVector<float>> busBuffers;
    if (!buses.isEmpty()) {
        busBuffers.reserve(buses.size());
        for (const drift::AudioBus &bus : buses) {
            if (bus.id.isEmpty())
                continue;
            if (bus.solo && !bus.muted)
                anyBusSolo = true;
            busBuffers.insert(bus.id, QVector<float>(totalFloats, 0.0f));
        }
    }

    // A snapshot's adjustments are fixed, so they are gathered once per serial; without one the
    // project can change between blocks and they are gathered every time.
    AudioAdjustments unsnapshotted;
    if (serial != 0 && m_adjustments.serial != serial) {
        m_adjustments = collectAudioAdjustments(*project);
        m_adjustments.serial = serial;
    } else if (serial == 0) {
        unsnapshotted = collectAudioAdjustments(*project);
    }
    const AudioAdjustments &adjustments = serial != 0 ? m_adjustments : unsnapshotted;
    QList<const drift::Clip *> live;
    QList<const drift::Clip *> trackLive;

    QHash<int, QPair<float, float>> newTrackLevels;
    for (int ti = 0; ti < tracks.size(); ++ti) {
        const drift::Track &track = tracks.at(ti);
        if (!drift::trackAudible(track, anySolo))
            continue;

        // Adjustment tracks carry no audio of their own: a lane's effects reach the mix through
        // the clips it modifies, a standalone one through the master bus below.
        if (track.isAdjustment())
            continue;

        liveAdjustments(adjustments.lanes.value(ti), timelineStartUs, trackLive);

        bool hasPreFaderSend = false;
        bool hasPostFaderSend = false;
        for (const drift::AudioSend &send : track.audioSends) {
            if (!send.enabled || send.level <= 0.0 || !busBuffers.contains(send.busId))
                continue;
            if (send.preFader)
                hasPreFaderSend = true;
            else
                hasPostFaderSend = true;
        }

        const bool hasTrackAudioFx = !track.audioEffects.isEmpty();
        const bool routedToSubBus =
            !track.outputBusId.isEmpty() && busBuffers.contains(track.outputBusId);
        const bool needsTrackBuffer =
            hasTrackAudioFx || hasPreFaderSend || hasPostFaderSend || routedToSubBus;

        float peakL = 0.0f;
        float peakR = 0.0f;

        float *destBuffer = interleavedStereoOut;
        if (needsTrackBuffer) {
            if (m_trackMixBuffer.size() < totalFloats)
                m_trackMixBuffer.resize(totalFloats);
            std::memset(m_trackMixBuffer.data(), 0, static_cast<size_t>(totalFloats) * sizeof(float));
            destBuffer = m_trackMixBuffer.data();
        } else if (anyBusSolo && !(anySolo && track.solo)) {
            // Another sub-bus is soloed and this track isn't soloed directly; skip master write
            // unless it has sub-bus routing/sends (already captured by needsTrackBuffer above).
            continue;
        }

        const bool applyFaderInAccumulate = !hasPreFaderSend;
        if (track.type == drift::TrackType::Audio) {
            for (const drift::Clip &clip : track.clips) {
                if (!clip.enabled)
                    continue;
                const size_t laneKey = adjustmentsForClip(trackLive, clip.id, live);
                accumulateClipAudio(*project, clip, track, timelineStartUs, sampleCount, sampleRate,
                                    destBuffer, m_clipAudioMutex, m_clipAudio, live, laneKey,
                                    m_streamSalt, m_depth, serial, &peakL, &peakR,
                                    applyFaderInAccumulate);
            }
        } else if (track.type == drift::TrackType::Video) {
            for (const drift::Clip &clip : track.clips) {
                if (clip.enabled && (clip.type == drift::ClipType::Video || clip.type == drift::ClipType::Composite)
                    && !clip.suppressEmbeddedAudio) {
                    const size_t laneKey = adjustmentsForClip(trackLive, clip.id, live);
                    accumulateClipAudio(*project, clip, track, timelineStartUs, sampleCount,
                                        sampleRate, destBuffer, m_clipAudioMutex, m_clipAudio,
                                        live, laneKey, m_streamSalt, m_depth, serial, &peakL,
                                        &peakR, applyFaderInAccumulate);
                }
            }
        }

        if (needsTrackBuffer) {
            if (hasPreFaderSend) {
                for (const drift::AudioSend &send : track.audioSends) {
                    if (!send.enabled || !send.preFader || send.level <= 0.0)
                        continue;
                    auto it = busBuffers.find(send.busId);
                    if (it != busBuffers.end()) {
                        const float g = static_cast<float>(send.level);
                        addScaledStereo(it->data(), m_trackMixBuffer.data(), g, g, totalFloats);
                    }
                }
                applyTrackFaderToBuffer(m_trackMixBuffer.data(), track, timelineStartUs, sampleCount,
                                        sampleRate);
            }

            if (hasTrackAudioFx) {
                processFixedEffectRack(QStringLiteral("__track_%1__").arg(track.id),
                                       track.audioEffects, serial, timelineStartUs, sampleCount,
                                       sampleRate, m_trackMixBuffer.data(), m_clipAudioMutex,
                                       m_clipAudio);
            }

            peakL = 0.0f;
            peakR = 0.0f;
            for (int i = 0; i < totalFloats; i += 2) {
                peakL = qMax(peakL, qAbs(m_trackMixBuffer[i]));
                peakR = qMax(peakR, qAbs(m_trackMixBuffer[i + 1]));
            }

            if (hasPostFaderSend) {
                for (const drift::AudioSend &send : track.audioSends) {
                    if (!send.enabled || send.preFader || send.level <= 0.0)
                        continue;
                    auto it = busBuffers.find(send.busId);
                    if (it != busBuffers.end()) {
                        const float g = static_cast<float>(send.level);
                        addScaledStereo(it->data(), m_trackMixBuffer.data(), g, g, totalFloats);
                    }
                }
            }

            if (routedToSubBus) {
                addScaledStereo(busBuffers[track.outputBusId].data(), m_trackMixBuffer.data(), 1.0f,
                                1.0f, totalFloats);
            } else if (!anyBusSolo || (anySolo && track.solo)) {
                addScaledStereo(interleavedStereoOut, m_trackMixBuffer.data(), 1.0f, 1.0f,
                                totalFloats);
            }
        }

        newTrackLevels.insert(ti, {peakL, peakR});
    }

    QHash<QString, QPair<float, float>> newBusLevels;
    QSet<QString> validBusIds;
    validBusIds.reserve(buses.size());
    for (const drift::AudioBus &bus : buses) {
        if (!bus.id.isEmpty())
            validBusIds.insert(bus.id);
    }

    // Topological pass ordering so bus-to-bus routing feeds downstream sub-buses
    // before those buses run their own FX/fader/pan stage. Any remaining cyclic
    // entries are drained cleanly on a fallback pass with feedback prevention.
    QVector<int> orderedBusIndices;
    orderedBusIndices.reserve(buses.size());
    QSet<QString> scheduled;
    scheduled.reserve(buses.size());

    auto allFeedersScheduled = [&](const QString &targetBusId) {
        for (const drift::AudioBus &candidate : buses) {
            if (!candidate.id.isEmpty() && candidate.outputBusId == targetBusId
                && !scheduled.contains(candidate.id)) {
                return false;
            }
        }
        return true;
    };

    for (int pass = 0; pass < buses.size() && orderedBusIndices.size() < buses.size(); ++pass) {
        bool progressed = false;
        for (int bi = 0; bi < buses.size(); ++bi) {
            const drift::AudioBus &bus = buses.at(bi);
            if (bus.id.isEmpty() || scheduled.contains(bus.id))
                continue;
            if (allFeedersScheduled(bus.id)) {
                orderedBusIndices.append(bi);
                scheduled.insert(bus.id);
                progressed = true;
            }
        }
        if (!progressed)
            break;
    }
    for (int bi = 0; bi < buses.size(); ++bi) {
        const drift::AudioBus &bus = buses.at(bi);
        if (!bus.id.isEmpty() && !scheduled.contains(bus.id))
            orderedBusIndices.append(bi);
    }

    QSet<QString> processedBuses;
    processedBuses.reserve(buses.size());
    for (const int bi : std::as_const(orderedBusIndices)) {
        const drift::AudioBus &bus = buses.at(bi);
        processedBuses.insert(bus.id);
        auto bufIt = busBuffers.find(bus.id);
        if (bufIt == busBuffers.end())
            continue;
        if (bus.muted || (anyBusSolo && !bus.solo)) {
            newBusLevels.insert(bus.id, {0.0f, 0.0f});
            continue;
        }
        float *busData = bufIt->data();
        if (!bus.audioEffects.isEmpty()) {
            processFixedEffectRack(QStringLiteral("__bus_%1__").arg(bus.id), bus.audioEffects,
                                   serial, timelineStartUs, sampleCount, sampleRate, busData,
                                   m_clipAudioMutex, m_clipAudio);
        }
        float busPanL = 1.0f;
        float busPanR = 1.0f;
        panGainsForPan(bus.pan, &busPanL, &busPanR);
        const float busGainL = static_cast<float>(qMax(0.0, bus.volume)) * busPanL;
        const float busGainR = static_cast<float>(qMax(0.0, bus.volume)) * busPanR;

        // Route into another bus if configured, valid, and not already processed (cycle-safe);
        // otherwise sum to the master mix.
        float *targetOut = interleavedStereoOut;
        if (!bus.outputBusId.isEmpty() && bus.outputBusId != bus.id
            && validBusIds.contains(bus.outputBusId) && !processedBuses.contains(bus.outputBusId)) {
            auto destIt = busBuffers.find(bus.outputBusId);
            if (destIt != busBuffers.end())
                targetOut = destIt->data();
        }

        float bPeakL = 0.0f;
        float bPeakR = 0.0f;
        for (int i = 0; i < totalFloats; i += 2) {
            const float l = busData[i] * busGainL;
            const float r = busData[i + 1] * busGainR;
            bPeakL = qMax(bPeakL, qAbs(l));
            bPeakR = qMax(bPeakR, qAbs(r));
            targetOut[i] += l;
            targetOut[i + 1] += r;
        }
        newBusLevels.insert(bus.id, {bPeakL, bPeakR});
    }

    // The master bus runs on the summed mix, before the limiter — an adjustment that raises level
    // must still be caught by the soft clip rather than sitting outside it.
    const size_t busKey = liveAdjustments(adjustments.masterBus, timelineStartUs, live);
    const bool hasMasterTrackFx = !project->masterAudioEffects().isEmpty();
    if (!live.isEmpty() || hasMasterTrackFx) {
        std::shared_ptr<ClipAudioState> statePtr;
        {
            // Keyed like a clip so resetClipAudioState() tears the bus down on seek along with
            // everything else; the id cannot collide with a clip's UUID.
            QMutexLocker locker(&m_clipAudioMutex);
            statePtr = m_clipAudio.value(kMasterBusStateKey);
            if (!statePtr) {
                statePtr = std::make_shared<ClipAudioState>();
                m_clipAudio.insert(kMasterBusStateKey, statePtr);
            }
        }
        drift::AudioEffectRack &rack = statePtr->rack;

        const drift::TimeUs lastEndUs = rack.lastTimelineEndUs();
        const bool continuous = lastEndUs >= 0
                                && qAbs(timelineStartUs - lastEndUs) <= kTimelineGapToleranceUs;

        ClipAudioState &state = *statePtr;
        const size_t masterHash = qHashMulti(busKey, project->masterAudioEffects().size());
        if (serial == 0 || state.effectSpecsSerial != serial || state.effectSpecsKey != masterHash) {
            state.effectSpecs.clear();
            if (hasMasterTrackFx)
                state.effectSpecs += audioEffectSpecsFor(project->masterAudioEffects(), 0);
            for (const drift::Clip *adjustment : std::as_const(live))
                state.effectSpecs += audioEffectSpecsFor(adjustment->audioEffects, adjustment->timelineStart);
            state.effectSpecsSerial = serial;
            state.effectSpecsKey = masterHash;
        }
        bool rebuilt = false;
        const bool active = rack.configure(state.effectSpecs, sampleRate, &rebuilt);
        // No preroll here, unlike a clip: the bus's input is the mix itself, which cannot be
        // re-read for the window before this block without re-running every clip. A tail on the
        // master therefore opens cold after a seek.
        if (active && (!continuous || rebuilt))
            rack.reset(timelineStartUs);
        if (active)
            rack.process(interleavedStereoOut, sampleCount, timelineStartUs);
    }

    if (m_masterMuted) {
        std::memset(interleavedStereoOut, 0, static_cast<size_t>(sampleCount) * 2 * sizeof(float));
    } else {
        const float mGain = static_cast<float>(qMax(0.0, m_masterVolume));
        if (!qFuzzyCompare(mGain, 1.0f)) {
            for (int i = 0; i < sampleCount * 2; ++i)
                interleavedStereoOut[i] *= mGain;
        }
        if (m_masterClipEnabled) {
            for (int i = 0; i < sampleCount * 2; ++i)
                interleavedStereoOut[i] = softClip(interleavedStereoOut[i]);
        }
    }

    float mPeakL = 0.0f;
    float mPeakR = 0.0f;
    for (int i = 0; i < sampleCount; ++i) {
        mPeakL = qMax(mPeakL, qAbs(interleavedStereoOut[i * 2]));
        mPeakR = qMax(mPeakR, qAbs(interleavedStereoOut[i * 2 + 1]));
    }

    m_realtimeLoudness.processInterleavedStereo(interleavedStereoOut, sampleCount);

    {
        QMutexLocker lock(&m_levelsMutex);
        for (auto it = newTrackLevels.cbegin(); it != newTrackLevels.cend(); ++it) {
            QPair<float, float> &peak = m_trackMeterPeaks[it.key()];
            peak.first = qMax(peak.first, it.value().first);
            peak.second = qMax(peak.second, it.value().second);
        }
        m_trackLevels = std::move(newTrackLevels);
        for (auto it = newBusLevels.cbegin(); it != newBusLevels.cend(); ++it) {
            QPair<float, float> &peak = m_busMeterPeaks[it.key()];
            peak.first = qMax(peak.first, it.value().first);
            peak.second = qMax(peak.second, it.value().second);
        }
        m_busLevels = std::move(newBusLevels);
        m_masterLevels = {mPeakL, mPeakR};
        m_masterMeterPeak.first = qMax(m_masterMeterPeak.first, mPeakL);
        m_masterMeterPeak.second = qMax(m_masterMeterPeak.second, mPeakR);
    }
}

QList<float> AudioMixer::takeMeterPeaks(const QList<int> &trackIndexes) const
{
    QList<float> out;
    out.reserve(2 + trackIndexes.size() * 2);
    QMutexLocker lock(&m_levelsMutex);
    out.append(m_masterMeterPeak.first);
    out.append(m_masterMeterPeak.second);
    for (int trackIndex : trackIndexes) {
        const QPair<float, float> peak = m_trackMeterPeaks.value(trackIndex, {0.0f, 0.0f});
        out.append(peak.first);
        out.append(peak.second);
    }
    m_trackMeterPeaks.clear();
    m_masterMeterPeak = {0.0f, 0.0f};
    return out;
}

QPair<float, float> AudioMixer::trackLevels(int trackIndex) const
{
    QMutexLocker lock(&m_levelsMutex);
    return m_trackLevels.value(trackIndex, {0.0f, 0.0f});
}

QPair<float, float> AudioMixer::masterLevels() const
{
    QMutexLocker lock(&m_levelsMutex);
    return m_masterLevels;
}

QPair<float, float> AudioMixer::busLevels(const QString &busId) const
{
    QMutexLocker lock(&m_levelsMutex);
    return m_busLevels.value(busId, {0.0f, 0.0f});
}

drift::RealtimeLoudnessSnapshot AudioMixer::masterLoudness() const
{
    return m_realtimeLoudness.snapshot();
}

void AudioMixer::resetMasterLoudness()
{
    m_realtimeLoudness.reset();
}
