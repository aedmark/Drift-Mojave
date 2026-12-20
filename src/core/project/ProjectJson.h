#pragma once

// Glaze meta for the project core types: clips, tracks, transitions, assets, cues and the small
// project-level records. Include it first in a .cpp that reads or writes them.
//
#include "core/effects/EffectJson.h"
#include "core/project/sources/SourcesJson.h"
#include "core/tracking/TrackingJson.h"
#include "core/project/BinFolder.h"
#include "core/project/Project.h"
#include "core/project/SubtitleCue.h"
#include "core/project/Track.h"
#include "core/project/Transition.h"
#include "core/project/clip/Clip.h"
#include "core/project/media/MediaAsset.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

// Instantiating Glaze for these types costs seconds per translation unit. They are instantiated
// once, in Clip.cpp and Track.cpp.
namespace drift::json {
extern template Expected<drift::Clip> read<drift::Clip>(QByteArrayView);
extern template QByteArray write<drift::Clip>(const drift::Clip &, bool);
extern template Expected<drift::Track> read<drift::Track>(QByteArrayView);
extern template QByteArray write<drift::Track>(const drift::Track &, bool);
} // namespace drift::json

namespace drift {

// One asset as it is saved: the asset and, when the project keeps one, its transcript nested in it.
struct AssetExtras
{
    std::optional<json::Generic> transcript;
};

struct AssetEntry
{
    MediaAsset asset;
    AssetExtras extras;
};

} // namespace drift

template <>
struct glz::meta<drift::ClipType>
{
    using enum drift::ClipType;
    static constexpr auto value =
        glz::enumerate("video", Video, "audio", Audio, "image", Image, "text", Text, "subtitle", Subtitle, "shape", Shape,
                       "adjustment", Adjustment, "vector", Vector, "model3d", Model3d, "pdf", Pdf, "composite",
                       Composite, "procedural", Procedural, "generator", Generator);
};

template <>
struct glz::meta<drift::AdjustmentKind>
{
    using enum drift::AdjustmentKind;
    static constexpr auto value = glz::enumerate("videoEffects", VideoEffects, "audioEffects", AudioEffects, "mask", Mask,
                                                 "transform", Transform, "camera", Camera);
};

template <>
struct glz::meta<drift::StabilizeMode>
{
    using enum drift::StabilizeMode;
    static constexpr auto value = glz::enumerate("bake", Bake, "keyframes", Keyframes);
};

template <>
struct glz::meta<drift::BlendMode>
{
    using enum drift::BlendMode;
    static constexpr auto value = glz::enumerate(
        "normal", Normal, "multiply", Multiply, "screen", Screen, "overlay", Overlay, "add", Add, "darken", Darken,
        "lighten", Lighten, "colorBurn", ColorBurn, "linearBurn", LinearBurn, "darkerColor", DarkerColor,
        "colorDodge", ColorDodge, "lighterColor", LighterColor, "softLight", SoftLight, "hardLight", HardLight,
        "vividLight", VividLight, "linearLight", LinearLight, "pinLight", PinLight, "hardMix", HardMix,
        "difference", Difference, "exclusion", Exclusion, "subtract", Subtract, "divide", Divide, "hue", Hue,
        "saturation", Saturation, "color", Color, "luminosity", Luminosity);
};

template <>
struct glz::meta<drift::AudioChannelMode>
{
    using enum drift::AudioChannelMode;
    static constexpr auto value =
        glz::enumerate("stereo", Stereo, "leftOnly", LeftOnly, "rightOnly", RightOnly, "combineMono", CombineMono,
                       "swapChannels", SwapChannels);
};

template <>
struct glz::meta<drift::TrackType>
{
    using enum drift::TrackType;
    static constexpr auto value = glz::enumerate("video", Video, "audio", Audio, "text", Text, "subtitle", Subtitle,
                                                 "shape", Shape, "adjustment", Adjustment);
};

template <>
struct glz::meta<drift::AdjustmentScope>
{
    using enum drift::AdjustmentScope;
    static constexpr auto value =
        glz::enumerate("allBelow", AllBelow, "parentTrack", ParentTrack, "range", Range, "camera", Camera);
};

// A number in files before v48; drift::migrateTrackJson rewrites it.
template <>
struct glz::meta<drift::Track::ClipDisplay>
{
    using enum drift::Track::ClipDisplay;
    static constexpr auto value = glz::enumerate("video", Video, "both", Both, "waveform", Waveform);
};

template <>
struct glz::meta<drift::MediaKind>
{
    using enum drift::MediaKind;
    static constexpr auto value = glz::enumerate("video", Video, "audio", Audio, "image", Image, "vector", Vector,
                                                 "model3d", Model3d, "pdf", Pdf, "composite", Composite, "other", Other);
};

template <>
struct glz::meta<drift::BackgroundKind>
{
    using enum drift::BackgroundKind;
    static constexpr auto value = glz::enumerate("color", Color, "blur", Blur, "transparent", Transparent);
};

template <>
struct glz::meta<drift::BinFolder>
{
    using T = drift::BinFolder;
    static constexpr auto value = glz::object("id", &T::id, "name", &T::name, "parentId", &T::parentId);
};

template <>
struct glz::meta<drift::MediaChapter>
{
    using T = drift::MediaChapter;
    static constexpr auto value = glz::object("endUs", &T::endUs, "startUs", &T::startUs, "title", &T::title);
};

template <>
struct glz::meta<drift::Region>
{
    using T = drift::Region;
    static constexpr auto value = glz::object(
        "color", DRIFT_JSON_SKIP_IF(T, color, self.color.isEmpty()),
        "endUs", &T::endUs,
        "id", &T::id,
        "label", &T::label,
        "startUs", &T::startUs);
};

template <>
struct glz::meta<drift::AudioSend>
{
    using T = drift::AudioSend;
    static constexpr auto value =
        glz::object("busId", &T::busId, "enabled", &T::enabled, "level", &T::level, "preFader", &T::preFader);
};

template <>
struct glz::meta<drift::AudioBus>
{
    using T = drift::AudioBus;
    static constexpr auto value =
        glz::object("audioEffects", &T::audioEffects, "id", &T::id, "muted", &T::muted, "name", &T::name,
                    "outputBusId", &T::outputBusId, "pan", &T::pan, "solo", &T::solo, "volume", &T::volume);
};

template <>
struct glz::meta<drift::TrackMotion>
{
    using T = drift::TrackMotion;
    static constexpr auto value = glz::object(
        "enabled", &T::enabled,
        "opacity", &T::opacity,
        "opacityTrack", DRIFT_JSON_SKIP_IF(T, opacityTrack, self.opacityTrack.isEmpty()),
        "posX", &T::posX,
        "posXTrack", DRIFT_JSON_SKIP_IF(T, posXTrack, self.posXTrack.isEmpty()),
        "posY", &T::posY,
        "posYTrack", DRIFT_JSON_SKIP_IF(T, posYTrack, self.posYTrack.isEmpty()),
        "rotationDeg", &T::rotationDeg,
        "rotationTrack", DRIFT_JSON_SKIP_IF(T, rotationTrack, self.rotationTrack.isEmpty()),
        "rotationXDeg", &T::rotationXDeg,
        "rotationYDeg", &T::rotationYDeg,
        "scaleX", &T::scaleX,
        "scaleXTrack", DRIFT_JSON_SKIP_IF(T, scaleXTrack, self.scaleXTrack.isEmpty()),
        "scaleY", &T::scaleY,
        "scaleYTrack", DRIFT_JSON_SKIP_IF(T, scaleYTrack, self.scaleYTrack.isEmpty()),
        "zOffset", &T::zOffset);
};

template <>
struct glz::meta<drift::Bookmark>
{
    using T = drift::Bookmark;
    static constexpr auto value = glz::object(
        // Written only when set, so a project with no coloured flags is byte-for-byte what an
        // older build wrote and keeps opening in one.
        "color",
        glz::custom<[](T &self, const std::string &in) {
                        const QString name = QString::fromStdString(in);
                        if (!name.isEmpty() && QColor::isValidColorName(name))
                            self.color = QColor(name);
                    },
                    [](const T &self) -> std::optional<std::string> {
                        if (!self.color.isValid())
                            return std::nullopt;
                        return self.color.name().toStdString();
                    }>,
        "label", &T::label,
        "timeUs", &T::timeUs);
};

template <>
struct glz::meta<drift::Background>
{
    using T = drift::Background;
    static constexpr auto value = glz::object(
        // Version 47 added blur scale; absent means 100%. Kept off the file at 100% so existing
        // bakes keep their serialized background.
        "blurScalePercent", DRIFT_JSON_SKIP_IF(T, blurScalePercent, self.blurScalePercent == drift::Background::minBlurScalePercent),
        "blurStrength", &T::blurStrength,
        "color", &T::color,
        "kind", &T::kind);
};

template <>
struct glz::meta<drift::WordStyleOverride>
{
    using T = drift::WordStyleOverride;
    static constexpr auto value = glz::object(
        "bold", DRIFT_JSON_SKIP_IF(T, bold, !self.bold),
        "color", &T::color,
        "italic", DRIFT_JSON_SKIP_IF(T, italic, !self.italic),
        "scale", &T::scale);
};

template <>
struct glz::meta<drift::CueWord>
{
    using T = drift::CueWord;
    static constexpr auto value = glz::object(
        "confidence",
        glz::custom<[](T &self, const double &in) { self.confidence = static_cast<float>(in); },
                    [](const T &self) -> std::optional<double> {
                        if (self.confidence < 0.f)
                            return std::nullopt;
                        return std::round(self.confidence * 1000.0) / 1000.0;
                    }>,
        "emoji", DRIFT_JSON_SKIP_IF(T, emoji, self.emoji.isEmpty()),
        "endUs", &T::endUs,
        "hidden", DRIFT_JSON_SKIP_IF(T, hidden, !self.hidden),
        "locked", DRIFT_JSON_SKIP_IF(T, locked, !self.locked),
        "role", DRIFT_JSON_SKIP_IF(T, role, self.role < 0),
        "startUs", &T::startUs,
        "style",
        glz::custom<[](T &self, const drift::WordStyleOverride &in) { self.style = in; },
                    [](const T &self) -> std::optional<drift::WordStyleOverride> {
                        if (!self.style || self.style->isDefault())
                            return std::nullopt;
                        return self.style;
                    }>,
        "text", &T::text);
};

template <>
struct glz::meta<drift::SubtitleCue>
{
    using T = drift::SubtitleCue;
    static constexpr auto value = glz::object(
        "endUs", &T::endUs,
        "source", DRIFT_JSON_SKIP_IF(T, source, self.source.isEmpty()),
        "startUs", &T::startUs,
        "styleId", DRIFT_JSON_SKIP_IF(T, styleId, self.styleId.isEmpty()),
        "styleOverride",
        glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readJsonObject(self.styleOverride, in, ctx);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.styleOverride.isEmpty())
                            return std::nullopt;
                        return drift::json::toGeneric(self.styleOverride);
                    }>,
        "text", &T::text,
        "words", DRIFT_JSON_SKIP_IF(T, words, self.words.isEmpty()));
};

template <>
struct glz::meta<drift::Transition>
{
    using T = drift::Transition;
    static constexpr auto value = glz::object(
        "durationUs", &T::durationUs,
        // Written only when set, so a project with no eased transition round-trips byte-identically
        // to what older builds produced.
        "easingCurve", DRIFT_JSON_SKIP_IF(T, easingCurve, self.easingCurve == drift::FadeCurve::Linear),
        "easingShape",
        DRIFT_JSON_SKIP_IF(T, easingShape,
                           !((self.easingCurve == drift::FadeCurve::Custom && !self.easingShape.isEmpty())
                             || self.easingCurve == drift::FadeCurve::Bezier)),
        "fromClipId", &T::fromClipId,
        "id", &T::id,
        // The transition package id. The pre-shader enum serialized the same strings, and an empty
        // one keeps the default.
        "kind",
        glz::custom<[](T &self, const QString &in) {
                        if (!in.isEmpty())
                            self.kindId = in;
                    },
                    [](const T &self) { return self.kindId; }>,
        "parameters", &T::parameters,
        "toClipId", &T::toClipId);
};

template <>
struct glz::meta<drift::Track>
{
    using T = drift::Track;
    static constexpr auto value = glz::object(
        "adjustmentScope", &T::adjustmentScope,
        "audioEffects", DRIFT_JSON_SKIP_IF(T, audioEffects, self.audioEffects.isEmpty()),
        "audioSends", DRIFT_JSON_SKIP_IF(T, audioSends, self.audioSends.isEmpty()),
        "clipDisplay", &T::clipDisplay,
        "clips", &T::clips,
        "compositeBlendMode", DRIFT_JSON_SKIP_IF(T, compositeBlendMode, self.compositeBlendMode == drift::BlendMode::Normal),
        "compositeEnvelope", DRIFT_JSON_SKIP_IF(T, compositeEnvelope, self.compositeEnvelope.isEmpty()),
        "compositeParentTrackId", DRIFT_JSON_SKIP_IF(T, compositeParentTrackId, self.compositeParentTrackId.isEmpty()),
        "effects", DRIFT_JSON_SKIP_IF(T, effects, self.effects.isEmpty()),
        "excludeFromExport", DRIFT_JSON_SKIP_IF(T, excludeFromExport, !self.excludeFromExport),
        "folderCollapsed", DRIFT_JSON_SKIP_IF(T, folderCollapsed, !self.folderCollapsed),
        "folderName", DRIFT_JSON_SKIP_IF(T, folderName, self.folderName.isEmpty()),
        "generatedBy", DRIFT_JSON_SKIP_IF(T, generatedBy, self.generatedBy.isEmpty()),
        "heightScale", &T::heightScale,
        "hidden", &T::hidden,
        "id", &T::id,
        "lanesCollapsed", &T::lanesCollapsed,
        "locked", &T::locked,
        "motion", DRIFT_JSON_SKIP_IF(T, motion, self.motion.isDefault()),
        "muteEnvelope", DRIFT_JSON_SKIP_IF(T, muteEnvelope, self.muteEnvelope.isEmpty()),
        "muted", &T::muted,
        "name", &T::name,
        "number", DRIFT_JSON_SKIP_IF(T, number, self.number <= 0),
        "outputBusId", DRIFT_JSON_SKIP_IF(T, outputBusId, self.outputBusId.isEmpty()),
        "pan", &T::pan,
        "panEnvelope", DRIFT_JSON_SKIP_IF(T, panEnvelope, self.panEnvelope.isEmpty()),
        "parentTrackId", &T::parentTrackId,
        "showChannelWaveforms", &T::showChannelWaveforms,
        "showCompositeEnvelope", DRIFT_JSON_SKIP_IF(T, showCompositeEnvelope, !self.showCompositeEnvelope),
        "showMuteEnvelope", DRIFT_JSON_SKIP_IF(T, showMuteEnvelope, !self.showMuteEnvelope),
        "showPanEnvelope", DRIFT_JSON_SKIP_IF(T, showPanEnvelope, !self.showPanEnvelope),
        "showVolumeEnvelope", DRIFT_JSON_SKIP_IF(T, showVolumeEnvelope, !self.showVolumeEnvelope),
        "solo", &T::solo,
        "spanEndTrackId", DRIFT_JSON_SKIP_IF(T, spanEndTrackId, !self.isTransformLayer()),
        "transitions", &T::transitions,
        "type", &T::type,
        "volume", &T::volume,
        "volumeEnvelope", DRIFT_JSON_SKIP_IF(T, volumeEnvelope, self.volumeEnvelope.isEmpty()));
};

template <>
struct glz::meta<drift::Sequence>
{
    using T = drift::Sequence;
    static constexpr auto value = glz::object(
        "id", &T::id,
        "tracks",
        glz::custom<[](T &self, std::vector<drift::Track> &&in) { self.tracks = QList<drift::Track>(in.begin(), in.end()); },
                    [](const T &self) { return std::vector<drift::Track>(self.tracks.begin(), self.tracks.end()); }>);
};

// Format 31 replaced the top-left layout rect with a frame placed by its anchor, so the legacy
// layout keys, the shared fade keys and the like are rewritten by drift::migrateClipJson first.
template <>
struct glz::meta<drift::ClipTake>
{
    using T = drift::ClipTake;
    static constexpr auto value = glz::object(
        "assetId", &T::assetId,
        "audioStreamIndex", &T::audioStreamIndex,
        "effects", DRIFT_JSON_SKIP_IF(T, effects, self.effects.isEmpty()),
        "filmstripPath", &T::filmstripPath,
        "id", &T::id,
        "name", &T::name,
        "path", &T::path,
        "srcInUs", &T::srcIn,
        "srcOutUs", &T::srcOut,
        "thumbnailPath", &T::thumbnailPath);
};

template <>
struct glz::meta<drift::MotionBlurQuality>
{
    using enum drift::MotionBlurQuality;
    static constexpr auto value = glz::enumerate("auto", Auto, "low", Low, "high", High);
};

template <>
struct glz::meta<drift::ClipMotionBlur>
{
    using T = drift::ClipMotionBlur;
    // Key order matches the v48 writer: enabled, shutterAngle, quality. A hand-written angle past
    // 360 is clamped; the enum itself stays strict.
    static constexpr auto value = glz::object(
        "enabled", &T::enabled, "shutterAngle",
        glz::custom<[](T &self, double in) { self.shutterAngle = std::clamp(in, 0.0, 360.0); },
                    [](const T &self) { return self.shutterAngle; }>,
        "quality", &T::quality);
};

template <>
struct glz::meta<drift::Clip>
{
    using T = drift::Clip;
    static constexpr auto value = glz::object(
        "activeTakeIndex", DRIFT_JSON_SKIP_IF(T, activeTakeIndex, self.takes.isEmpty()),
        "adjustmentKind", &T::adjustmentKind,
        "aimAtTarget", DRIFT_JSON_SKIP_IF(T, aimAtTarget, !self.aimAtTarget),
        "anchorX", DRIFT_JSON_SKIP_IF(T, anchorX, self.anchorX.isEmpty()),
        "anchorY", DRIFT_JSON_SKIP_IF(T, anchorY, self.anchorY.isEmpty()),
        "anchorZ", DRIFT_JSON_SKIP_IF(T, anchorZ, self.anchorZ.isEmpty()),
        "animIn", &T::animIn,
        "animOut", &T::animOut,
        "assetId", &T::assetId,
        "audioChannelMode", DRIFT_JSON_SKIP_IF(T, audioChannelMode, self.audioChannelMode == drift::AudioChannelMode::Stereo),
        "audioEffects", &T::audioEffects,
        "audioFadeInUs", DRIFT_JSON_SKIP_IF(T, audioFadeInUs, self.audioFadeInUs <= 0),
        "audioFadeOutUs", DRIFT_JSON_SKIP_IF(T, audioFadeOutUs, self.audioFadeOutUs <= 0),
        "audioStreamIndex", &T::audioStreamIndex,
        "blendMode", &T::blendMode,
        "depthOcclude", DRIFT_JSON_SKIP_IF(T, depthOcclude, !self.depthOcclude),
        "depthPath", &T::depthPath,
        "effects", &T::effects,
        "emoji", &T::emoji,
        "enabled", DRIFT_JSON_SKIP_IF(T, enabled, self.enabled),
        "faceTrackPath", &T::faceTrackPath,
        "faceTrackSrcOffsetUs", &T::faceTrackSrcOffsetUs,
        "fadeInCurve", &T::fadeInCurve,
        "fadeInShape", &T::fadeInShape,
        "fadeInUs", &T::fadeInUs,
        "fadeOutCurve", &T::fadeOutCurve,
        "fadeOutShape", &T::fadeOutShape,
        "fadeOutUs", &T::fadeOutUs,
        "filmstripPath", &T::filmstripPath,
        "flipH", &T::flipH,
        "flipV", &T::flipV,
        "frameH", DRIFT_JSON_SKIP_IF(T, frameH, self.frameH <= 0.0),
        "frameW", DRIFT_JSON_SKIP_IF(T, frameW, self.frameW <= 0.0),
        "generatedBy", DRIFT_JSON_SKIP_IF(T, generatedBy, self.generatedBy.isEmpty()),
        "hiddenInLane", DRIFT_JSON_SKIP_IF(T, hiddenInLane, !self.hiddenInLane),
        "id", &T::id,
        "ignoreCamera", DRIFT_JSON_SKIP_IF(T, ignoreCamera, !self.ignoreCamera),
        "invertPhase", DRIFT_JSON_SKIP_IF(T, invertPhase, !self.invertPhase),
        "label", DRIFT_JSON_SKIP_IF(T, label, self.label.isEmpty()),
        "layer3d", DRIFT_JSON_SKIP_IF(T, layer3d, !self.layer3d),
        "linkId", &T::linkId,
        "linkLoose", &T::linkLoose,
        "linkedClipId", &T::linkedClipId,
        "lockPitchToStretch", DRIFT_JSON_SKIP_IF(T, lockPitchToStretch, !self.lockPitchToStretch),
        "locked", DRIFT_JSON_SKIP_IF(T, locked, !self.locked),
        "loop", &T::loop,
        "loopOffsetUs", &T::loopOffsetUs,
        "mask", &T::mask,
        "motionBlur", DRIFT_JSON_SKIP_IF(T, motionBlur, self.motionBlur == drift::ClipMotionBlur{}),
        "model3d", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNested(self.model3d, in, ctx, "unreadable 3D model", false);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.type != drift::ClipType::Model3d)
                            return std::nullopt;
                        return drift::json::toGeneric(self.model3d);
                    }>,
        "motionTrackers", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNestedList(self.motionTrackers, in, ctx, "unreadable motion tracker");
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.motionTrackers.isEmpty())
                            return std::nullopt;
                        return drift::json::toGeneric(self.motionTrackers);
                    }>,
        "name", &T::name,
        "normalizeGain", DRIFT_JSON_SKIP_IF(T, normalizeGain, qFuzzyCompare(self.normalizeGain, 1.0)),
        "opacity", &T::opacity,
        "pan", &T::pan,
        "path", &T::path,
        "pdf", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNested(self.pdf, in, ctx, "unreadable PDF source", false);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.type != drift::ClipType::Pdf)
                            return std::nullopt;
                        return drift::json::toGeneric(self.pdf);
                    }>,
        "perspective", DRIFT_JSON_SKIP_IF(T, perspective, self.perspective.isEmpty()),
        "pitchSemitones", DRIFT_JSON_SKIP_IF(T, pitchSemitones, std::abs(self.pitchSemitones) <= 1e-6),
        "positionX", &T::positionX,
        "positionY", &T::positionY,
        "preservePitch", DRIFT_JSON_SKIP_IF(T, preservePitch, self.preservePitch),
        "procedural", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNested(self.procedural, in, ctx, "unreadable procedural source", false);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.type != drift::ClipType::Procedural && self.type != drift::ClipType::Generator)
                            return std::nullopt;
                        return drift::json::toGeneric(self.procedural);
                    }>,
        "remix", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        QJsonObject obj;
                        if (drift::json::readJsonObject(obj, in, ctx))
                            self.remix = drift::MusicRemixPlan::fromJson(obj);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.remix == drift::MusicRemixPlan{})
                            return std::nullopt;
                        return drift::json::toGeneric(self.remix.toJson());
                    }>,
        "reverse", &T::reverse,
        "rotation", &T::rotation,
        "rotationCorrection", &T::rotationCorrection,
        "rotationX", DRIFT_JSON_SKIP_IF(T, rotationX, self.rotationX.isEmpty()),
        "rotationY", DRIFT_JSON_SKIP_IF(T, rotationY, self.rotationY.isEmpty()),
        "scaleX", &T::scaleX,
        "scaleY", &T::scaleY,
        "sequenceId", DRIFT_JSON_SKIP_IF(T, sequenceId, self.sequenceId.isEmpty()),
        "shapeStyle", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNested(self.shapeStyle, in, ctx, "unreadable shape style", false);
                    },
                    [](const T &self) { return drift::json::toGeneric(self.shapeStyle); }>,
        "sourceFrame", glz::custom<[](T &self, const QRectF &in) {
                        self.sourceFrame = drift::normalizedSourceFrame(in.x(), in.y(), in.width(), in.height());
                    },
                    [](const T &self) -> std::optional<QRectF> {
                        if (self.sourceFrame == QRectF(0, 0, 1, 1))
                            return std::nullopt;
                        return self.sourceFrame;
                    }>,
        "sourceFrameAngle", glz::custom<[](T &self, const double &in) { self.sourceFrameAngle = drift::normalizedSourceAngle(in); },
                    [](const T &self) -> std::optional<double> {
                        if (self.sourceFrameAngle == 0.0)
                            return std::nullopt;
                        return self.sourceFrameAngle;
                    }>,
        "sourceVideoClipId", &T::sourceVideoClipId,
        "speed", &T::speed,
        "speedCurve", &T::speedCurve,
        "srcInUs", &T::srcIn,
        "srcOutUs", &T::srcOut,
        "stabilizeAppliedMode", &T::stabilizeAppliedMode,
        "stabilizeAppliedSmoothing", &T::stabilizeAppliedSmoothing,
        "stabilizeAppliedTripod", &T::stabilizeAppliedTripod,
        "stabilizeHasRestPose", &T::stabilizeHasRestPose,
        "stabilizeMode", &T::stabilizeMode,
        "stabilizeRestH", &T::stabilizeRestH,
        "stabilizeRestRot", &T::stabilizeRestRot,
        "stabilizeRestW", &T::stabilizeRestW,
        "stabilizeRestX", &T::stabilizeRestX,
        "stabilizeRestY", &T::stabilizeRestY,
        "stabilizeSmoothing", &T::stabilizeSmoothing,
        "stabilizeTripod", &T::stabilizeTripod,
        "subtitleCues", &T::subtitleCues,
        "suppressEmbeddedAudio", &T::suppressEmbeddedAudio,
        "takes", DRIFT_JSON_SKIP_IF(T, takes, self.takes.isEmpty()),
        "textContent", &T::textContent,
        "textLayoutMode", glz::custom<[](T &self, const QString &mode) {
            self.textLayoutMode = drift::textLayoutModeFromString(mode);
        }, [](const T &self) -> std::optional<QString> {
            if (self.textLayoutMode == drift::TextLayoutMode::FixedBox)
                return std::nullopt;
            return drift::textLayoutModeToString(self.textLayoutMode);
        }>,
        "textPaddingInsideBounds", DRIFT_JSON_SKIP_IF(T, textPaddingInsideBounds, !self.textPaddingInsideBounds),
        "textScript", DRIFT_JSON_SKIP_IF(T, textScript, self.textScript.isEmpty()),
        // Unknown keys stay allowed: presets, the UI and MCP still send fields this build does not
        // know. A wrong type fails the clip.
        "textStyle", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNested(self.textStyle, in, ctx, "unreadable text style", true);
                    },
                    [](const T &self) { return drift::json::toGeneric(self.textStyle); }>,
        "textWordRoles", glz::custom<[](T &self, const std::map<std::string, int> &in) {
                        self.textWordRoles.clear();
                        for (const auto &[word, role] : in)
                            self.textWordRoles.insert(QString::fromStdString(word).toInt(), role);
                    },
                    [](const T &self) -> std::optional<std::map<std::string, int>> {
                        if (self.textWordRoles.isEmpty())
                            return std::nullopt;
                        std::map<std::string, int> out;
                        for (auto it = self.textWordRoles.constBegin(); it != self.textWordRoles.constEnd(); ++it)
                            out.emplace(QString::number(it.key()).toStdString(), it.value());
                        return out;
                    }>,
        "thumbnailPath", &T::thumbnailPath,
        "timelineDurationUs", &T::timelineDuration,
        "timelineStartUs", &T::timelineStart,
        "type", &T::type,
        "vector", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNested(self.vector, in, ctx, "unreadable vector source", false);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.type != drift::ClipType::Vector)
                            return std::nullopt;
                        return drift::json::toGeneric(self.vector);
                    }>,
        "velocityEnvelope", glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        QJsonObject obj;
                        if (drift::json::readJsonObject(obj, in, ctx))
                            self.velocityEnvelope = drift::VelocityEnvelope::fromJson(obj);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.velocityEnvelope.isEmpty() && !self.velocityEnvelope.enabled())
                            return std::nullopt;
                        return drift::json::toGeneric(self.velocityEnvelope.toJson());
                    }>,
        "volume", &T::volume,
        "z", DRIFT_JSON_SKIP_IF(T, positionZ, self.positionZ.isEmpty()));
};

template <>
struct glz::meta<drift::MediaAsset>
{
    using T = drift::MediaAsset;
    static constexpr auto value = glz::object(
        "audioEffects", DRIFT_JSON_SKIP_IF(T, audioEffects, self.audioEffects.isEmpty()),
        "channels", &T::channels,
        "chapters", DRIFT_JSON_SKIP_IF(T, chapters, self.chapters.isEmpty()),
        "codecName", &T::codecName,
        "duration", &T::durationLabel,
        "durationUs", &T::durationUs,
        // Only when set, so a desktop project's JSON is byte-for-byte what it was before the key
        // existed. Older builds ignore the key; a project without it simply reads back empty.
        "editFriendly", DRIFT_JSON_SKIP_IF(T, editFriendly, !self.editFriendly),
        "effects", DRIFT_JSON_SKIP_IF(T, effects, self.effects.isEmpty()),
        "filmstripPath", &T::filmstripPath,
        "folderId", DRIFT_JSON_SKIP_IF(T, folderId, self.folderId.isEmpty()),
        "fps", &T::fps,
        "generatedBy", DRIFT_JSON_SKIP_IF(T, generatedBy, self.generatedBy.isEmpty()),
        "generator",
        glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readJsonObject(self.generator, in, ctx);
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.generator.isEmpty())
                            return std::nullopt;
                        return drift::json::toGeneric(self.generator);
                    }>,
        "hasAudio",
        glz::custom<[](T &self, const bool &in) {
                        self.hasAudioKnown = true;
                        self.hasAudio = in;
                    },
                    [](const T &self) -> std::optional<bool> {
                        if (!self.hasAudioKnown)
                            return std::nullopt;
                        return self.hasAudio;
                    }>,
        "height", &T::height,
        "id", &T::id,
        "kind", &T::kind,
        "markers",
        glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNestedList(self.markers, in, ctx, "unreadable source marker");
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.markers.isEmpty())
                            return std::nullopt;
                        return drift::json::toGeneric(self.markers);
                    }>,
        "maskRole", DRIFT_JSON_SKIP_IF(T, maskRole, self.maskRole.isEmpty()),
        "name", &T::name,
        "path", &T::path,
        "ranges",
        glz::custom<[](T &self, const drift::json::Generic &in, glz::context &ctx) {
                        drift::json::readNestedList(self.ranges, in, ctx, "unreadable source range");
                    },
                    [](const T &self) -> std::optional<drift::json::Generic> {
                        if (self.ranges.isEmpty())
                            return std::nullopt;
                        return drift::json::toGeneric(self.ranges);
                    }>,
        "rating",
        glz::custom<[](T &self, const int &in) { self.rating = qBound(-1, in, 1); },
                    [](const T &self) -> std::optional<int> {
                        if (self.rating == 0)
                            return std::nullopt;
                        return self.rating;
                    }>,
        "rotationDegrees", &T::rotationDegrees,
        "rotationOverride", &T::rotationOverride,
        "sampleRate", &T::sampleRate,
        "sequenceId", DRIFT_JSON_SKIP_IF(T, sequenceId, self.sequenceId.isEmpty()),
        "sourceFrame",
        glz::custom<[](T &self, const QRectF &in) {
                        self.sourceFrame = drift::normalizedSourceFrame(in.x(), in.y(), in.width(), in.height());
                    },
                    [](const T &self) -> std::optional<QRectF> {
                        if (self.sourceFrame == QRectF(0, 0, 1, 1))
                            return std::nullopt;
                        return self.sourceFrame;
                    }>,
        // Only when known, like the keys above: an older project round-trips unchanged.
        "sourceModifiedMs", DRIFT_JSON_SKIP_IF(T, sourceModifiedMs, !drift::sourceFingerprintKnown(self)),
        "sourceSize", DRIFT_JSON_SKIP_IF(T, sourceSize, !drift::sourceFingerprintKnown(self)),
        "sourceUri", DRIFT_JSON_SKIP_IF(T, sourceUri, self.sourceUri.isEmpty()),
        "thumbnailPath", &T::thumbnailPath,
        "trimInUs", &T::trimInUs,
        "trimOutUs", &T::trimOutUs,
        "variableFrameRate",
        glz::custom<[](T &self, const bool &in) {
                        self.frameRateKnown = true;
                        self.variableFrameRate = in;
                    },
                    [](const T &self) -> std::optional<bool> {
                        if (!self.frameRateKnown)
                            return std::nullopt;
                        return self.variableFrameRate;
                    }>,
        "width", &T::width);
};

template <>
struct glz::meta<drift::SavedAsset>
{
    static constexpr auto value = glz::custom<
        [](drift::SavedAsset &self, drift::AssetEntry &&in, glz::context &ctx) {
            self.asset = std::move(in.asset);
            if (!in.extras.transcript)
                return;
            auto transcript = drift::json::readGeneric<drift::Transcript>(*in.extras.transcript);
            if (!transcript) {
                drift::json::rejectRead(ctx, "unreadable transcript", transcript.error());
                return;
            }
            self.transcript = std::make_shared<const drift::Transcript>(std::move(*transcript));
        },
        [](const drift::SavedAsset &self) {
            drift::AssetEntry entry{self.asset, {}};
            if (self.transcript)
                entry.extras.transcript = drift::json::toGeneric(*self.transcript);
            return entry;
        }>;
};

template <>
struct glz::meta<drift::ProjectDoc>
{
    using T = drift::ProjectDoc;
    static constexpr auto value = glz::object(
        "assets", &T::assets,
        "audioBuses", DRIFT_JSON_SKIP_IF(T, audioBuses, self.audioBuses.isEmpty()),
        "author", &T::author,
        "background", &T::background,
        "binFolders", &T::binFolders,
        "bookmarks", &T::bookmarks,
        "createdAt", &T::createdAt,
        "description", &T::description,
        "dropFrame", DRIFT_JSON_SKIP_IF(T, dropFrame, !self.dropFrame),
        "fps", &T::fps,
        "fpsDen", &T::fpsDen,
        "fpsNum", &T::fpsNum,
        "height", &T::height,
        "id", &T::id,
        "masterAudioEffects", DRIFT_JSON_SKIP_IF(T, masterAudioEffects, self.masterAudioEffects.isEmpty()),
        "masterVideoEffects", DRIFT_JSON_SKIP_IF(T, masterVideoEffects, self.masterVideoEffects.isEmpty()),
        "modifiedAt", &T::modifiedAt,
        "notes", DRIFT_JSON_SKIP_IF(T, notes, self.notes.isEmpty()),
        "openSequenceTabs", DRIFT_JSON_SKIP_IF(T, openSequenceTabs, self.openSequenceTabs.isEmpty()),
        "projectName", &T::projectName,
        "regions", DRIFT_JSON_SKIP_IF(T, regions, self.regions.isEmpty()),
        "sampleRate", &T::sampleRate,
        "sequences", DRIFT_JSON_SKIP_IF(T, sequences, self.sequences.isEmpty()),
        "teleprompterScript", DRIFT_JSON_SKIP_IF(T, teleprompterScript, self.teleprompterScript.isEmpty()),
        "tracks", &T::tracks,
        "width", &T::width,
        "workAreaInUs", &T::workAreaInUs,
        "workAreaOutUs", &T::workAreaOutUs);
};

template <>
struct glz::meta<drift::AssetExtras>
{
    using T = drift::AssetExtras;
    static constexpr auto value = glz::object("transcript", &T::transcript);
};

template <>
struct glz::meta<drift::AssetEntry>
{
    using T = drift::AssetEntry;
    static constexpr auto value =
        glz::merge<decltype(&T::asset), decltype(&T::extras)>{{{{&T::asset}, {&T::extras}}}};
};

namespace drift {

// R8 (v1): a v1 clip becomes a v48 clip. `assetOrder` is the v1 asset ids in file order, which
// `assetIndex` pointed into.
void migrateClipV1Json(json::Generic &clip, const QList<QString> &assetOrder);

// C1-C11 and E1 over every track the clip holds, plus the nested mask, effects and animations.
// `version` is the document's, `canvasW` x `canvasH` the project canvas the pre-v31 fractional
// layout was relative to. Mints a missing `id`. `stabilizePath` is not a v48 key: it is removed
// and, when `legacyStabilizePath` is given, returned there for StabilizeController::migrateLegacyClips.
void migrateClipJson(json::Generic &clip, int version, int canvasW, int canvasH, QString *legacyStabilizePath = nullptr);

// Fixes what the strict read cannot express: a depth occlusion without a 3D pose is dropped.
void normalizeClipAfterRead(Clip &clip);

// R6, R9, R12.
void migrateAssetJson(json::Generic &asset, int version);

// R10, R11.
void migrateTrackJson(json::Generic &track);

// R7.
void migrateBookmarkJson(json::Generic &bookmark, int version);

// A transition without an eased shape read as the default diagonal; the key is made explicit.
void migrateTransitionJson(json::Generic &transition);

} // namespace drift
