import QtQuick
import Drift
// One detected shot: filmstrip frame, time range, and motion/loudness bars.
Rectangle {
    id: root

    property int tileRevision: 0
    width: ListView.view ? ListView.view.width : 0
    height: 76
    radius: Theme.c.scenesShotRow.radius
    color: rowMouse.containsMouse ? Theme.c.scenesShotRow.backgroundHover : "transparent"
    border.width: Theme.c.scenesShotRow.borderWidth
    border.color: rowMouse.containsMouse ? Theme.c.scenesShotRow.borderHover : "transparent"

    required property sceneRow modelData
    readonly property bool isSelected: modelData.selected

    MouseArea {
        id: rowMouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            Haptics.select()
            EditorState.scenes.seekTo(root.modelData.index)
        }
    }

    Row {
        anchors.fill: parent
        anchors.margins: Theme.spacingXs
        spacing: Theme.spacingSm

        ThemedCheckBox {
            anchors.verticalCenter: parent.verticalCenter
            checked: root.isSelected
            tooltip: qsTr("Include shot in batch export")
            onToggled: EditorState.scenes.toggleSceneSelected(root.modelData.index)
        }

        Rectangle {
            width: 72
            height: parent.height
            radius: Theme.c.scenesShotRow.thumbRadius
            color: Theme.c.scenesShotRow.thumbBackground
            clip: true

            Image {
                anchors.fill: parent
                // A recycled row keeps its old frame until the new one decodes.
                visible: status === Image.Ready
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: true
                // Level 0 tiles cover one source second each, so the tile index is
                // simply the whole second the representative frame falls in.
                source: {
                    Reactive.dependsOn(root.tileRevision) // re-evaluate when a decode lands
                    return EditorState.scenes.clipPath === ""
                        ? ""
                        : EditorState.filmstripTileUrl(
                              EditorState.scenes.clipPath, 0,
                              Math.floor(root.modelData.thumbnailSeconds),
                              EditorState.scenes.clipRotationCorrection)
                }
            }
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, root.width - 170)
            spacing: 2

            Text {
                text: qsTr("Scene %1").arg(root.modelData.index + 1)
                color: Theme.c.scenesShotRow.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                font.bold: true
            }

            Text {
                text: qsTr("%1 – %2  ·  %3s")
                    .arg(Number(root.modelData.sourceStart).toFixed(2))
                    .arg(Number(root.modelData.sourceEnd).toFixed(2))
                    .arg(Number(root.modelData.duration).toFixed(2))
                color: Theme.c.scenesShotRow.foregroundMuted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }

            Row {
                spacing: Theme.spacingXs
                visible: rowMouse.containsMouse

                ThemedButton {
                    variant: "ghost"
                    text: "-0.1s"
                    tooltip: qsTr("Move scene start -0.1s earlier")
                    onClicked: EditorState.scenes.nudgeSceneBoundary(root.modelData.index, false, -0.1)
                }
                ThemedButton {
                    variant: "ghost"
                    text: "+0.1s"
                    tooltip: qsTr("Move scene end +0.1s later")
                    onClicked: EditorState.scenes.nudgeSceneBoundary(root.modelData.index, true, 0.1)
                }
                ThemedButton {
                    variant: "ghost"
                    text: qsTr("In @ Playhead")
                    tooltip: qsTr("Set scene start boundary to current playhead")
                    onClicked: EditorState.scenes.setSceneBoundaryToPlayhead(root.modelData.index, false)
                }
                ThemedButton {
                    variant: "ghost"
                    text: qsTr("Merge Next")
                    visible: root.modelData.index + 1 < EditorState.scenes.list.length
                    tooltip: qsTr("Merge this shot with the next scene (remove cut)")
                    onClicked: EditorState.scenes.mergeSceneWithNext(root.modelData.index)
                }
            }

            Text {
                visible: !rowMouse.containsMouse && (root.modelData.labels || []).length > 0
                text: (root.modelData.labels || []).slice(0, 4).join(", ")
                color: Theme.c.scenesShotRow.foregroundMuted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                elide: Text.ElideRight
                width: parent.width
            }
        }
    }

    // Signal bars, right-aligned: movement over loudness. Kept separate rather
    // than folded into one number so the ranking is explainable at a glance.
    Column {
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacingMd
        anchors.verticalCenter: parent.verticalCenter
        spacing: 3

        Repeater {
            model: [
                { value: root.modelData.motion, tint: Theme.c.scenesShotRow.motionAccent },
                { value: root.modelData.loudness, tint: Theme.c.scenesShotRow.loudnessAccent }
            ]
            Rectangle {
                required property var modelData
                width: 48
                height: 4
                radius: Theme.c.scenesShotRow.meterRadius
                color: Theme.c.scenesShotRow.meterBackground

                Rectangle {
                    width: parent.width * Math.max(0, Math.min(1, parent.modelData.value))
                    height: parent.height
                    radius: parent.radius
                    color: parent.modelData.tint
                }
            }
        }
    }
}
