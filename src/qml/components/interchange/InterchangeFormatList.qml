pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Drift

Rectangle {
    id: root

    property var model: []
    property string currentId: ""

    signal selected(string formatId)

    color: Theme.c.interchange.panelBackground
    border.width: Theme.c.interchange.borderWidth
    border.color: Theme.c.interchange.panelBorder
    radius: Theme.c.interchange.radius

    ListView {
        id: list
        anchors.fill: parent
        anchors.margins: Theme.spacingSm
        clip: true
        spacing: Theme.spacingXs
        model: root.model
        ScrollBar.vertical: AppScrollBar { }

        delegate: AbstractButton {
            id: row

            required property var modelData

            width: list.width
            leftPadding: Theme.spacingMd
            rightPadding: Theme.spacingMd
            topPadding: Theme.spacingSm
            bottomPadding: Theme.spacingSm
            implicitHeight: info.implicitHeight + topPadding + bottomPadding
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            onClicked: root.selected(row.modelData.id)

            Accessible.role: Accessible.RadioButton
            Accessible.name: row.modelData.name

            background: Rectangle {
                radius: Theme.c.interchange.radius
                color: root.currentId === row.modelData.id ? Theme.c.interchange.itemSelected
                       : row.hovered ? Theme.c.interchange.itemHover : "transparent"
                border.width: root.currentId === row.modelData.id ? Theme.c.interchange.borderWidth : 0
                border.color: Theme.c.interchange.panelBorder
            }

            contentItem: ColumnLayout {
                id: info
                spacing: Theme.spacingXs

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSm

                    Text {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: row.modelData.name
                        color: Theme.c.interchange.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeBase
                        font.weight: root.currentId === row.modelData.id ? Font.DemiBold : Font.Normal
                    }

                    InterchangeStabilityChip {
                        Layout.alignment: Qt.AlignVCenter
                        stability: row.modelData.stability
                    }
                }

                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: row.modelData.extensions.map(e => "." + e).join("  ")
                    color: Theme.c.interchange.foregroundMuted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                }
            }
        }
    }
}
