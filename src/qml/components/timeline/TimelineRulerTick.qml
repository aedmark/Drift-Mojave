import QtQuick
import Drift

// One ruler tick and its timestamp. Only ticks in the viewport are created.
Item {
    id: tick

    required property int index
    property real firstTick: 0
    property real stepSeconds: 1
    property real pxPerSecond: 1
    property var formatTick
    property real rulerHeight: 0
    property int subTickCount: 1

    readonly property real tickSeconds: (firstTick + index) * stepSeconds

    x: tickSeconds * pxPerSecond
    width: stepSeconds * pxPerSecond
    height: rulerHeight

    Rectangle {
        x: 0
        y: parent.height - 10
        width: 1
        height: 8
        color: Qt.alpha(Theme.c.timelineRulerTick.tick, Theme.c.timelineRulerTick.tickOpacity)
    }

    Repeater {
        model: tick.subTickCount > 1 ? tick.subTickCount - 1 : 0
        delegate: Rectangle {
            id: subTick
            required property int index
            x: (subTick.index + 1) * (tick.width / tick.subTickCount)
            y: tick.height - 5
            width: 1
            height: 4
            color: Qt.alpha(Theme.c.timelineRulerTick.tick, Theme.c.timelineRulerTick.tickOpacity * 0.55)
        }
    }

    Text {
        x: 4
        y: 4
        text: tick.formatTick(tick.tickSeconds)
        color: Theme.c.timelineRulerTick.foregroundMuted
        font.pixelSize: Theme.fontSizeTick
        font.family: Theme.fontFamily
    }
}
