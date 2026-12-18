import QtQuick
import Drift

Rectangle {
    id: root

    property var gaps: []

    visible: root.gaps.length > 0
    color: Theme.c.interchange.summaryBackground
    radius: Theme.c.interchange.radius
    border.width: Theme.c.interchange.borderWidth
    border.color: Theme.c.interchange.panelBorder
    implicitHeight: gapColumn.implicitHeight + Theme.spacingMd * 2

    Column {
        id: gapColumn

        anchors.fill: parent
        anchors.margins: Theme.spacingMd
        spacing: Theme.spacingSm

        ThemedLabel {
            width: parent.width
            tone: "muted"
            size: "xs"
            text: qsTr("Known limitations")
        }

        Repeater {
            model: root.gaps

            Row {
                id: gap

                required property string modelData

                width: parent.width
                spacing: Theme.spacingSm

                Text {
                    id: bullet
                    text: "•"
                    color: Theme.c.interchange.foregroundMuted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }

                Text {
                    width: parent.width - Theme.spacingSm - bullet.implicitWidth
                    text: gap.modelData
                    color: Theme.c.interchange.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
}
