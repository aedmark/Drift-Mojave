import QtQuick
import Drift

Item {
    implicitWidth: 280
    implicitHeight: 120

    EqCurvePreview {
        anchors.centerIn: parent
        width: 260
        height: 96
        lowDb: 4.0
        midDb: -3.5
        highDb: 5.0
    }
}
