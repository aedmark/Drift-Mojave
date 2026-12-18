import QtQuick
import Drift

Column {
    id: root
    property var inspector
    readonly property bool phone: Theme.touchInput && Theme.compact
    width: parent.width
    spacing: Theme.spacingSm
    visible: inspector.selectedEffects.length > 0

    Row {
        width: parent.width
        spacing: Theme.spacingMd

        ThemedChip {
            id: autoKeyChip
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Auto keyframes")
            tooltip: qsTr("Auto keyframes")
            tooltipBody: Theme.touchInput
                ? qsTr("Tap a diamond to keyframe a value, or let Auto add one as you drag.")
                : qsTr("Move to a time, set a value, then click the diamond to add a keyframe. With Auto keyframes on, dragging a slider also creates them.")
            selected: EditorState.autoKeyEnabled
            onClicked: EditorState.autoKeyEnabled = !EditorState.autoKeyEnabled
        }

        Text {
            visible: root.phone
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - autoKeyChip.width - parent.spacing
            wrapMode: Text.WordWrap
            text: qsTr("Tap a diamond to keyframe a value, or let Auto add one as you drag.")
            color: Theme.c.effectsAutoKeyHint.foregroundMuted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }
}
