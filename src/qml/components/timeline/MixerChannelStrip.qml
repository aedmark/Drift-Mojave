import QtQuick
import Drift

// One channel strip. Tracks and Master share it so their meters and faders line up;
// Master simply hides the controls it does not have.
Item {
    id: strip

    property var mixer
    property bool master: false
    property string name: ""
    property string fullName: name
    property bool muted: false
    property bool solo: false
    property bool armed: false
    // Voiceover recording targets audio tracks only.
    property bool canRecord: true
    property bool isVideo: false
    property bool armPaused: false
    property real volume: 1.0
    // Control-surface target for the fader while learn mode is on, e.g. "mixer.volume.1".
    property string learnId: ""
    property real pan: 0.0
    property real levelL: 0
    property real levelR: 0
    property real peakL: 0
    property real peakR: 0
    property bool hasFx: false
    property int fxCount: 0
    property bool fxBypassed: false
    property bool isBus: false
    property string routeLabel: ""
    property bool hasSends: false

    signal muteToggled()
    signal soloToggled()
    signal armToggled()
    signal fxClicked()
    signal fxBypassToggled()
    signal routeClicked()
    signal volumePreviewed(real gain)
    signal volumeCommitted()
    signal volumeSet(real gain)
    signal panPreviewed(real value)
    signal panCommitted()
    signal panSet(real value)

    // On a short timeline the fixed rows (name, toggles, pan, readout) leave the meter and fader
    // no room (#539). The fader matters most, so the pan dial goes first, as in compact mixers.
    readonly property bool compact: height < 280
    readonly property real curDb: mixer.linearToDb(volume)
    readonly property color fillColor: armed ? Theme.c.mixerChannelStrip.armedFill : Theme.c.mixerChannelStrip.fill

    function nudgeDb(step) {
        volumeSet(mixer.dbToLinear(mixer.snapDb(mixer.linearToDb(volume) + step)))
    }
    function nudgePan(step) {
        var p = Math.max(-1.0, Math.min(1.0, pan + step))
        panSet(Math.abs(p) < 0.03 ? 0.0 : p)
    }

    MixerChannelArmTint {
        anchors.fill: parent
        armed: strip.armed
    }

    MixerChannelName {
        id: nameRow
        channel: strip
    }

    // --- Mute / Solo / Record -------------------------------------------------
    Row {
        id: toggleRow
        anchors.top: nameRow.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        height: 32
        spacing: Theme.spacingXs

        MixerStripToggle {
            glyph: strip.muted ? Theme.icons.volumeOff : Theme.icons.volumeHigh
            checked: strip.muted
            tooltip: strip.master ? (strip.muted ? qsTr("Unmute master") : qsTr("Mute master"))
                                  : (strip.muted ? qsTr("Unmute") : qsTr("Mute"))
            onClicked: strip.muteToggled()
        }
        MixerStripToggle {
            visible: !strip.master
            glyph: Theme.icons.headphones
            tone: "active"
            checked: strip.solo
            tooltip: strip.solo ? qsTr("Unsolo") : qsTr("Solo")
            onClicked: strip.soloToggled()
        }
        MixerStripToggle {
            visible: !strip.master && strip.canRecord
            glyph: Theme.icons.mic
            checked: strip.armed
            blinking: strip.armed && !strip.armPaused
            tooltip: strip.armed
                     ? (strip.armPaused ? qsTr("Recording paused — click to finish") : qsTr("Recording — click to finish"))
                     : qsTr("Record voiceover on %1").arg(strip.name)
            onClicked: strip.armToggled()
        }
    }

    MixerPanControl {
        id: panArea
        channel: strip
        visible: !strip.compact
        height: strip.compact ? 0 : implicitHeight
        anchors.top: toggleRow.bottom
        anchors.topMargin: strip.compact ? 0 : Theme.spacingSm
        anchors.left: parent.left
        anchors.right: parent.right
    }

    Row {
        id: fxRow
        anchors.top: panArea.bottom
        anchors.topMargin: Theme.spacingXs
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: Theme.spacingXs

        MixerStripToggle {
            id: fxButton
            text: strip.fxCount > 0 ? "FX " + strip.fxCount : "FX"
            tone: "active"
            checked: strip.hasFx && !strip.fxBypassed
            strikeout: strip.fxBypassed
            opacity: strip.fxBypassed ? 0.55 : 1.0
            tooltip: {
                const label = strip.master ? qsTr("Master FX")
                            : (strip.isBus ? qsTr("Bus FX on %1").arg(strip.name)
                                           : qsTr("Track FX on %1").arg(strip.name))
                if (!strip.hasFx)
                    return label
                return strip.fxBypassed
                    ? qsTr("%1 (%2 bypassed — right-click to enable)").arg(label).arg(strip.fxCount)
                    : qsTr("%1 (%2 — right-click to bypass)").arg(label).arg(strip.fxCount)
            }
            onClicked: strip.fxClicked()
            onRightClicked: if (strip.fxCount > 0) strip.fxBypassToggled()
        }

        MixerStripToggle {
            id: routeButton
            visible: !strip.master && (strip.isBus || EditorState.audioBuses.length > 0)
            text: strip.isBus ? "⋯" : (strip.routeLabel.length > 0 ? strip.routeLabel : (strip.hasSends ? "Snd" : "Mst"))
            tone: "active"
            checked: !strip.isBus && (strip.routeLabel.length > 0 || strip.hasSends)
            tooltip: strip.isBus ? qsTr("Bus options (%1)").arg(strip.name)
                                 : qsTr("Output bus & aux sends for %1").arg(strip.name)
            onClicked: strip.routeClicked()
        }
    }

    MixerLevelReadout {
        id: readout
        channel: strip
    }

    // --- Meter + fader ------------------------------------------------------------
    Row {
        id: meterRow
        anchors.top: fxRow.bottom
        anchors.topMargin: Theme.spacingSm
        anchors.bottom: readout.top
        anchors.bottomMargin: Theme.spacingLg
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: Theme.spacingSm

        MixerLevelMeter {
            height: parent.height
            mixer: strip.mixer
            levelL: strip.levelL
            levelR: strip.levelR
            peakL: strip.peakL
            peakR: strip.peakR
        }

        MixerDbScale {
            mixer: strip.mixer
        }

        MixerFader {
            channel: strip
        }
    }

    SurfaceLearnArea {
        anchors.fill: meterRow
        targetId: strip.learnId
        label: qsTr("%1 volume").arg(strip.name)
        visible: strip.learnId !== "" && EditorState.surfaces.learnMode
    }

    MixerChannelDivider {
    }
}
