import QtQuick
import QtQuick.Controls.Basic
import Drift

// Pinned ruler and bookmark strip. Stays under the playhead head so a drag on the
// head wins, and follows vertical scroll so it never leaves the viewport.
Item {
    id: seekStrip

    property var panel
    property Flickable view
    property bool playheadDragging: false
    property var renameDialog
    property var renameField
    property alias bookmarkRenameIndex: bookmarkRow.renameIndex

    width: parent.width
    y: view.contentY
    z: 2
    height: Theme.timelineRulerHeight + Theme.timelineBookmarkRowHeight

    TimelineSeekStripFill { }
    TimelineSeekStripEdge { }

    MouseArea {
        id: rulerScrub
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        preventStealing: true
        // Leave room for the playhead head so its drag can start first.
        z: 1

        // Edge autoscroll while held near the pane edge, so a seek is not limited to what is
        // on screen. sceneX is kept so the timer can re-resolve the pointer after the view moves.
        property real pointerSceneX: 0

        function scrubTo(x) {
            const raw = Math.max(0, x) / seekStrip.panel.pxPerSecond
            const snapped = EditorState.snapTime(raw)
            // The playhead is among its own snap targets, so a scrub near where it already
            // sits snaps to itself; that is not a snap worth showing.
            seekStrip.panel.snapGuideSeconds = EditorState.snapEnabled
                    && Math.abs(snapped - raw) > 0.0005
                    && Math.abs(snapped - EditorState.playheadSeconds) > 0.0005 ? snapped : -1
            EditorState.playheadSeconds = snapped
        }

        Timer {
            interval: 16
            repeat: true
            running: rulerScrub.pressed && typeof seekStrip.panel.dragEdgeScroll === "function"
            onTriggered: {
                const panel = seekStrip.panel
                const px = rulerScrub.mapFromItem(null, rulerScrub.pointerSceneX, 0).x
                         - panel.timelineViewX
                const edgeX = Math.min(48, panel.timelineViewW * 0.25)
                let dx = 0
                if (px < edgeX)
                    dx = -Math.min(24, 6 + (edgeX - px) * 0.4)
                else if (px > panel.timelineViewW - edgeX)
                    dx = Math.min(24, 6 + (px - (panel.timelineViewW - edgeX)) * 0.4)
                if (dx === 0)
                    return
                if (panel.dragEdgeScroll(dx, 0).x !== 0)
                    rulerScrub.scrubTo(rulerScrub.mapFromItem(null, rulerScrub.pointerSceneX, 0).x)
            }
        }

        // Seeking is not a selection change: scrubbing to look at a
        // different point used to drop the clip you were editing.
        onPressed: (mouse) => {
            seekStrip.panel.forceActiveFocus()
            seekStrip.panel.beginPlayheadSeek()
            pointerSceneX = mapToItem(null, mouse.x, 0).x
            scrubTo(mouse.x)
        }
        onPositionChanged: (mouse) => {
            if (!pressed)
                return
            pointerSceneX = mapToItem(null, mouse.x, 0).x
            scrubTo(mouse.x)
        }
        onReleased: {
            seekStrip.panel.snapGuideSeconds = -1
            seekStrip.panel.endPlayheadSeek()
        }
        onCanceled: {
            seekStrip.panel.snapGuideSeconds = -1
            seekStrip.panel.endPlayheadSeek()
        }
        // MouseArea would otherwise swallow wheel and block Ctrl-zoom.
        onWheel: (wheel) => seekStrip.panel.handleTimelineWheel(wheel)

        ThemedToolTip {
            text: qsTr("Click or drag to seek")
            visible: rulerScrub.containsMouse && !rulerScrub.pressed
                     && !seekStrip.playheadDragging
        }
    }

    TimelineRuler {
        panel: seekStrip.panel
        view: seekStrip.view
    }

    Item {
        id: bookmarkRow
        y: Theme.timelineRulerHeight
        width: parent.width
        height: Theme.timelineBookmarkRowHeight
        z: 2

        property int renameIndex: -1

        // Timeline Regions (Tier 3A)
        Repeater {
            model: EditorState.regions
            delegate: Rectangle {
                id: regionBar
                required property var modelData
                readonly property real startPx: (modelData.startSeconds || 0) * seekStrip.panel.pxPerSecond
                readonly property real endPx: (modelData.endSeconds || 0) * seekStrip.panel.pxPerSecond
                x: startPx
                y: 2
                width: Math.max(8, endPx - startPx)
                height: Math.max(10, bookmarkRow.height - 4)
                radius: 3
                color: modelData.color && modelData.color.length > 0 ? modelData.color : "#3B82F6"
                opacity: regionMouse.containsMouse ? 0.55 : 0.35
                border.width: 1
                border.color: modelData.color && modelData.color.length > 0 ? modelData.color : "#60A5FA"
                z: 0

                Text {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 4
                    anchors.rightMargin: 4
                    text: regionBar.modelData.label || ""
                    color: "#FFFFFF"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize2xs
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    visible: parent.width >= 26
                }

                MouseArea {
                    id: regionMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor
                    onClicked: (mouse) => {
                        if (mouse.button === Qt.RightButton) {
                            regionContextMenu.targetRegionId = regionBar.modelData.id || ""
                            regionContextMenu.targetRegionLabel = regionBar.modelData.label || ""
                            regionContextMenu.popup(regionBar, mouse.x, mouse.y)
                        } else {
                            EditorState.jumpToRegion(regionBar.modelData.id || "", true)
                        }
                    }
                }

                ThemedToolTip {
                    visible: regionMouse.containsMouse && !regionContextMenu.opened
                    text: qsTr("Region: %1 (%2s – %3s) — Click to select work area, right-click for options")
                        .arg(regionBar.modelData.label || "")
                        .arg((regionBar.modelData.startSeconds || 0).toFixed(2))
                        .arg((regionBar.modelData.endSeconds || 0).toFixed(2))
                }
            }
        }

        ThemedContextMenu {
            id: regionContextMenu
            property string targetRegionId: ""
            property string targetRegionLabel: ""

            ThemedMenuItem {
                enabled: false
                text: qsTr("Region — %1").arg(regionContextMenu.targetRegionLabel)
            }
            ThemedMenuSeparator {}
            ThemedMenuItem {
                text: qsTr("Set work area to region")
                onTriggered: EditorState.jumpToRegion(regionContextMenu.targetRegionId, true)
            }
            ThemedMenuItem {
                text: qsTr("Open Region as New Sequence")
                icon.name: Theme.icons.layers
                onTriggered: EditorState.extractToNewSequence("region", regionContextMenu.targetRegionId)
            }
            ThemedMenuItem {
                text: qsTr("Extract Region as .drift Project…")
                icon.name: Theme.icons.save
                onTriggered: {
                    const name = EditorState.defaultExtractionName("region", regionContextMenu.targetRegionId)
                    const url = FileDialogs.saveFile(qsTr("Extract Region as New Project"),
                                                     [qsTr("Drift project (*.drift)")],
                                                     name, "drift")
                    if (url != "")
                        EditorState.extractToDriftProject(url, "region", regionContextMenu.targetRegionId)
                }
            }
            ThemedMenuItem {
                text: qsTr("Add region from work area (Alt+Shift+R)")
                enabled: EditorState.workAreaActive
                onTriggered: EditorState.addRegionFromWorkArea()
            }
            ThemedMenuItem {
                text: qsTr("Convert Regions to Bookmarks")
                visible: EditorState.regions.length > 0
                onTriggered: EditorState.convertRegionsToBookmarks()
            }
            ThemedMenuItem {
                text: qsTr("Export Regions / Metadata…")
                visible: EditorState.regions.length > 0
                onTriggered: EditorState.requestExportMetadata("regions", "csv")
            }
            ThemedMenuItem {
                text: qsTr("Batch Export All Regions…")
                visible: EditorState.regions.length > 0
                onTriggered: EditorState.requestBatchExportDialog("regions")
            }
            ThemedMenuItem {
                text: qsTr("Remove region")
                icon.name: Theme.icons.trash
                onTriggered: EditorState.removeRegion(regionContextMenu.targetRegionId)
            }
        }

        Repeater {
            model: EditorState.bookmarks
            delegate: TimelineBookmarkMarker {
                row: bookmarkRow
                panel: seekStrip.panel
                onContextMenu: (atPointer, anchor, ax, ay, bookmarkIndex, label, seconds, color) => {
                    bookmarkContextMenu.bookmarkIndex = bookmarkIndex
                    bookmarkContextMenu.bookmarkLabel = label
                    bookmarkContextMenu.bookmarkSeconds = seconds
                    bookmarkContextMenu.bookmarkColor = color
                    if (atPointer)
                        bookmarkContextMenu.popup(anchor, ax, ay)
                    else
                        bookmarkContextMenu.popup()
                }
                onRenameRequested: (bookmarkIndex, label) => seekStrip.openRename(bookmarkIndex, label)
            }
        }

        TimelineBookmarkContextMenu {
            id: bookmarkContextMenu
            onRenameRequested: (index, label) => seekStrip.openRename(index, label)
        }
    }

    TimelineBakeStrip {
        visible: EditorState.activeSequenceId === ""
        y: parent.height - height - 1
        width: parent.width
        z: 3
        panel: seekStrip.panel
        onManageRequested: ShellBridge.navigate("dialog:bakes")
    }

    function openRename(index, label) {
        bookmarkRow.renameIndex = index
        renameField.text = label
        renameDialog.open()
    }

    TimelineBookmarkLaneHighlight {
        pxPerSecond: panel.pxPerSecond
    }
}
