import QtQuick
import Drift

// ---- Lossless Stream Copy mode ----
Column {
    id: section
    required property var dialog
    readonly property var plan: dialog.losslessPlan || ({})
    readonly property bool eligible: !!(plan && plan.eligible)
    readonly property var reasons: (plan && plan.reasons) ? plan.reasons : []
    readonly property var warnings: (plan && plan.warnings) ? plan.warnings : []

    width: parent.width
    spacing: Theme.spacingLg
    visible: dialog.isLosslessExport
    height: visible ? implicitHeight : 0
    clip: true

    ThemedLabel {
        width: parent.width
        size: "sm"
        wrapMode: Text.WordWrap
        text: qsTr("Copies original video packets at keyframe boundaries without re-encoding — near-instant export with zero generation loss.")
    }

    Column {
        width: parent.width
        spacing: Theme.spacingSm

        ThemedLabel {
            text: qsTr("Keyframe cut policy")
        }

        Flow {
            width: parent.width
            spacing: Theme.spacingMd

            Repeater {
                model: [
                    { id: "previous", label: qsTr("Previous keyframe"), tip: qsTr("Widen In-point back to preceding keyframe so no frames in your cut are lost") },
                    { id: "next", label: qsTr("Next keyframe"), tip: qsTr("Trim In-point forward to next keyframe so no earlier frames appear") },
                    { id: "strict", label: qsTr("Strict (exact only)"), tip: qsTr("Refuse export unless every cut boundary already lands on a keyframe") }
                ]

                delegate: ThemedChip {
                    required property var modelData
                    text: modelData.label
                    selected: dialog.keyframeCutMode === modelData.id
                    tooltip: modelData.tip
                    onClicked: {
                        if (dialog.keyframeCutMode === modelData.id)
                            return
                        dialog.keyframeCutMode = modelData.id
                        dialog.refreshLosslessPlan()
                    }
                }
            }
        }
    }

    Rectangle {
        width: parent.width
        implicitHeight: statusCol.implicitHeight + Theme.spacingLg * 2
        radius: Theme.radiusMd
        color: Theme.c.surfaceRaised !== undefined ? Theme.c.surfaceRaised : "#1F2128"
        border.width: 1
        border.color: section.eligible
            ? (Theme.c.panelBorder !== undefined ? Theme.c.panelBorder : "#343742")
            : (Theme.c.destructive !== undefined ? Theme.c.destructive : "#E84A5F")

        Column {
            id: statusCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spacingLg
            spacing: Theme.spacingSm

            ThemedLabel {
                width: parent.width
                tone: section.eligible ? "default" : "warning"
                text: section.eligible
                    ? qsTr("Ready for lossless stream copy")
                    : qsTr("Cannot stream-copy this timeline")
            }

            ThemedLabel {
                width: parent.width
                size: "sm"
                visible: section.eligible
                wrapMode: Text.WordWrap
                text: {
                    const segCount = plan.segments ? plan.segments.length : 0
                    const audioLabel = !plan.hasAudio ? qsTr("None")
                        : plan.streamCopyAudio ? qsTr("%1 (stream copy)").arg(plan.audioCodec || "audio")
                        : qsTr("%1 (mixed)").arg(plan.audioCodec || "aac")
                    return qsTr("%1 %2×%3 • .%4 • %5 segment(s) • Audio: %6")
                        .arg((plan.videoCodec || "video").toUpperCase())
                        .arg(plan.width || 0)
                        .arg(plan.height || 0)
                        .arg(plan.container || "mkv")
                        .arg(segCount)
                        .arg(audioLabel)
                }
            }

            Repeater {
                model: section.eligible ? section.warnings : section.reasons
                delegate: ThemedLabel {
                    required property string modelData
                    width: statusCol.width
                    size: "sm"
                    wrapMode: Text.WordWrap
                    text: "• " + modelData
                }
            }

            ThemedButton {
                visible: !section.eligible
                variant: "secondary"
                text: qsTr("Switch to Video Re-Encode")
                onClicked: {
                    dialog.exportMode = "video"
                    dialog.syncComboIndices()
                }
            }
        }
    }
}
