import QtQuick
import Drift

// Timeline toolbar: transport, user-arranged edit actions with a More menu, timeline
// switcher (main / composites), snap/ripple toggles, zoom controls and the overview toggle. Zoom and the
// time readout are read from and written back to the owning TimelinePanel via `panel`.
// New tracks are added from the plus button above the track headers.
Item {
    id: toolbar

    // Owning TimelinePanel; provides zoom (read/write via setZoom), zoom bounds and formatTime.
    property var panel

    height: Theme.timelineToolbarHeight

    ThemeSlot {
        slot: "TimelineToolbarBackground"
        control: toolbar
        anchors.fill: parent
        z: -1
        fallback: Component {
            Rectangle {
                anchors.fill: parent
                color: Theme.c.timelineToolbar.background
            }
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.c.timelineToolbar.border
    }

    TimelineToolbarActions {
        id: actions
    }

    readonly property var actionMeta: actions.actionMeta
    readonly property var layout: actions.layout

    function actionTooltip(id) {
        const meta = actionMeta[id]
        return meta.label
    }

    function triggerAction(id) {
        switch (id) {
        case "select": panel.timelineTool = ""; break
        case "cut": panel.timelineTool = panel.timelineTool === "split" ? "" : "split"; break
        case "slip": panel.timelineTool = panel.timelineTool === "slip" ? "" : "slip"; break
        case "roll": panel.timelineTool = panel.timelineTool === "roll" ? "" : "roll"; break
        case "slide": panel.timelineTool = panel.timelineTool === "slide" ? "" : "slide"; break
        case "trimStart": panel.timelineTool = panel.timelineTool === "trimStart" ? "" : "trimStart"; break
        case "trimEnd": panel.timelineTool = panel.timelineTool === "trimEnd" ? "" : "trimEnd"; break
        case "deleteLeft": EditorState.splitSelectedClipLeft(); break
        case "deleteRight": EditorState.splitSelectedClipRight(); break
        case "separateAudio": EditorState.separateAudioFromSelection(); break
        case "unlink": EditorState.unlinkSelectedClips(); break
        case "link": EditorState.linkSelectedClips(); break
        case "undo": EditorState.undo(); break
        case "redo": EditorState.redo(); break
        case "delete": EditorState.deleteSelectedClip(); break
        case "copy": EditorState.copySelection(); break
        case "paste": EditorState.pasteAtPlayhead(); break
        case "duplicate": EditorState.duplicateSelectedClip(); break
        case "bookmark": EditorState.toggleBookmarkAtPlayhead(); break
        case "markIn": EditorState.markWorkAreaIn(); break
        case "markOut": EditorState.markWorkAreaOut(); break
        case "loop": EditorState.toggleLoopWorkArea(); break
        case "clearWorkArea": EditorState.clearWorkArea(); break
        case "merge": EditorState.mergeSelectedClips(); break
        case "freeze": EditorState.freezeFrameAtPlayhead(); break
        case "adjustmentLayer": EditorState.addAdjustmentClip(-1, -1); break
        case "transformLayer": EditorState.addTransformLayerForSelection(); break
        case "camera": EditorState.addCameraTrack(); break
        case "saveFrame": ShellBridge.main.saveCurrentFrame(); break
        case "copyFrame": EditorState.copyCurrentFrame(); break
        }
    }

    function actionEnabled(id) {
        switch (id) {
        case "separateAudio": return EditorState.separateAudioAvailable
        case "unlink": return EditorState.unlinkAvailable
        case "link": return EditorState.linkAvailable
        case "undo": return EditorState.undoAvailable
        case "redo": return EditorState.redoAvailable
        case "loop": return EditorState.workAreaActive
        case "clearWorkArea": return EditorState.workAreaInSeconds >= 0
                                     || EditorState.workAreaOutSeconds >= 0
        case "merge": return EditorState.mergeAvailable
        case "saveFrame":
        case "copyFrame": return !EditorState.exportInProgress && !EditorState.imageExportInProgress
        }
        return true
    }

    function actionActive(id) {
        switch (id) {
        case "select": return panel.timelineTool === ""
        case "cut": return panel.timelineTool === "split"
        case "slip": return panel.timelineTool === "slip"
        case "roll": return panel.timelineTool === "roll"
        case "slide": return panel.timelineTool === "slide"
        case "trimStart": return panel.timelineTool === "trimStart"
        case "trimEnd": return panel.timelineTool === "trimEnd"
        case "markIn": return EditorState.workAreaInSeconds >= 0
        case "markOut": return EditorState.workAreaOutSeconds >= 0
        case "loop": return EditorState.loopWorkAreaEnabled
        }
        return false
    }

    // On the toolbar the A/V pair only appears when it applies to the selection, so a
    // selection shows one or the other rather than two mostly-disabled buttons.
    function actionShownOnToolbar(id) {
        if (id === "separator")
            return true
        if (id === "separateAudio")
            return EditorState.separateAudioAvailable
        if (id === "unlink")
            return EditorState.unlinkAvailable
        if (id === "link")
            return EditorState.linkAvailable
        return true
    }

    // A separator only divides something: not at either end, and not next to another one
    // (which happens when the buttons between them are all contextually hidden).
    function separatorNeeded(list, i, shown) {
        var before = false
        for (var b = i - 1; b >= 0 && list[b] !== "separator"; b--) {
            if (shown(list[b])) { before = true; break }
        }
        if (!before)
            return false
        for (var a = i + 1; a < list.length; a++) {
            if (list[a] === "separator")
                return false
            if (shown(list[a]))
                return true
        }
        return false
    }


    TimelineToolbarHairline { }

    Row {
        id: leftControls
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingLg
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spacingXs
        // Never runs under the right-hand controls; buttons past the
        // available width are clipped rather than overlapping. Worked out from
        // widths, not x: under RTL mirroring the two groups swap edges.
        width: Math.max(0, toolbar.width - rightControls.width - Theme.spacingLg * 3)
        clip: true

        ThemedButton {
            variant: "primary"
            glyph: Theme.icons.plus
            text: qsTr("Import media")
            tooltip: qsTr("Add video or audio files directly to the timeline at the playhead")
            tooltipActionId: "importMedia"
            height: Math.min(Theme.controlHeightSm, toolbar.height - Theme.spacingXs * 2)
            topPadding: Theme.spacingXs
            bottomPadding: Theme.spacingXs
            enabled: !MediaImport.importing
            onClicked: toolbar.panel.importMediaDirectlyToTimeline()
        }

        TimelineToolbarSeparator { }

        TimelineToolbarToolButton {
            glyph: EditorState.playing ? Theme.icons.pause : Theme.icons.play
            tooltip: EditorState.playing ? qsTr("Pause") : qsTr("Play")
            onClicked: EditorState.togglePlayback()
        }

        TimelineToolbarTimecode {
            panel: toolbar.panel
        }

        TimelineToolbarSeparator { }

        Repeater {
            model: toolbar.layout.toolbar
            delegate: TimelineToolbarActionSlot {
                host: toolbar
            }
        }

        TimelineToolbarOverflowButton {
            id: overflowButton
            host: toolbar
            onCustomizeRequested: customizeDialog.open()
        }
    }

    TimelineToolbarCustomizeDialog {
        id: customizeDialog
    }

    TimelineSequenceTabs {
        leftGroup: leftControls
        rightGroup: rightControls
    }

    Row {
        id: rightControls
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacingLg
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spacingSm

        TimelineToolbarToolButton {
            glyph: Theme.icons.option
            tooltip: qsTr("Allow clip overlap")
            tooltipBody: qsTr("Let clips sit on top of each other on one track instead of pushing apart.")
            tooltipActionId: "toggleOverlap"
            active: EditorState.allowClipOverlap
            onClicked: EditorState.allowClipOverlap = !EditorState.allowClipOverlap
        }
        TimelineToolbarToolButton {
            glyph: Theme.icons.locateFixed
            tooltip: qsTr("Auto-select")
            tooltipBody: qsTr("Selects the clip under the playhead as you move it, so the inspector follows.")
            tooltipIllustration: Component { AutoSelectIllustration { } }
            tooltipActionId: "toggleAutoSelect"
            active: EditorState.preferences.autoSelectUnderPlayhead
            onClicked: EditorState.preferences.autoSelectUnderPlayhead = !EditorState.preferences.autoSelectUnderPlayhead
        }

        TimelineToolbarSeparator { }

        // Keep the magnetic tools next to zoom, where CapCut users expect them.
        Row {
            spacing: 0

            TimelineToolbarToolButton {
                glyph: Theme.icons.magnet
                tooltip: qsTr("Snapping")
                tooltipBody: qsTr("Clips and the playhead snap to neighbouring edges so cuts line up exactly.")
                tooltipIllustration: Component { SnappingIllustration { } }
                tooltipActionId: "toggleSnapping"
                active: EditorState.snapEnabled
                onClicked: EditorState.snapEnabled = !EditorState.snapEnabled
            }

            IconButton {
                id: snapChevron
                anchors.verticalCenter: parent.verticalCenter
                glyph: Theme.icons.chevronDown
                variant: "text"
                tooltip: qsTr("Snapping target options")
                buttonSize: Theme.iconButtonSize * 0.6
                iconSize: Theme.iconSizeBase * 0.75
                active: snapContextMenu.visible
                onClicked: snapContextMenu.popup(snapChevron, 0, snapChevron.height + Theme.spacingMd)
            }

            ThemedContextMenu {
                id: snapContextMenu

                ThemedMenuItem {
                    text: EditorState.snapEnabled ? qsTr("Disable Snapping") : qsTr("Enable Snapping (N)")
                    onTriggered: EditorState.snapEnabled = !EditorState.snapEnabled
                }

                ThemedMenuSeparator {}

                ThemedMenuItem {
                    text: qsTr("Snap to Clip Edges") + (EditorState.snapToEvents ? "  ✓" : "")
                    onTriggered: EditorState.snapToEvents = !EditorState.snapToEvents
                }

                ThemedMenuItem {
                    text: qsTr("Snap to Markers & Regions") + (EditorState.snapToMarkers ? "  ✓" : "")
                    onTriggered: EditorState.snapToMarkers = !EditorState.snapToMarkers
                }

                ThemedMenuItem {
                    text: qsTr("Snap to Beat Grid") + (EditorState.snapToGrid ? "  ✓" : "")
                    onTriggered: EditorState.snapToGrid = !EditorState.snapToGrid
                }

                ThemedMenuItem {
                    text: qsTr("Snap to Video Keyframes") + (EditorState.snapToKeyframes ? "  ✓" : "")
                    onTriggered: EditorState.snapToKeyframes = !EditorState.snapToKeyframes
                }
            }
        }
        Row {
            spacing: 0

            TimelineToolbarToolButton {
                glyph: Theme.icons.foldHorizontal
                tooltip: {
                    const modeText = !EditorState.rippleEnabled ? qsTr("Off") :
                        EditorState.rippleMode === "allTracksMarkersRegions" ? qsTr("All Tracks, Markers, and Regions") :
                        EditorState.rippleMode === "affectedTracksMarkersRegions" ? qsTr("Affected Tracks, Markers, and Regions") :
                        qsTr("Affected Tracks");
                    return qsTr("Auto-Ripple: %1").arg(modeText);
                }
                tooltipActionId: "toggleAutoRipple"
                active: EditorState.rippleEnabled
                onClicked: EditorState.toggleAutoRipple()
            }

            IconButton {
                id: rippleChevron
                anchors.verticalCenter: parent.verticalCenter
                glyph: Theme.icons.chevronDown
                variant: "text"
                tooltip: qsTr("Auto-Ripple mode options")
                buttonSize: Theme.iconButtonSize * 0.6
                iconSize: Theme.iconSizeBase * 0.75
                active: rippleContextMenu.visible
                onClicked: rippleContextMenu.popup(rippleChevron, 0, rippleChevron.height + Theme.spacingMd)
            }

            ThemedContextMenu {
                id: rippleContextMenu

                ThemedMenuItem {
                    text: EditorState.rippleEnabled ? qsTr("Disable Auto-Ripple") : qsTr("Enable Auto-Ripple (Ctrl+L)")
                    onTriggered: EditorState.toggleAutoRipple()
                }

                ThemedMenuSeparator {}

                ThemedMenuItem {
                    text: qsTr("Affected Tracks") + (EditorState.rippleMode === "affectedTracks" ? "  ✓" : "")
                    onTriggered: {
                        EditorState.setRippleMode("affectedTracks")
                        if (!EditorState.rippleEnabled) EditorState.rippleEnabled = true
                    }
                }

                ThemedMenuItem {
                    text: qsTr("Affected Tracks, Markers, and Regions") + (EditorState.rippleMode === "affectedTracksMarkersRegions" ? "  ✓" : "")
                    onTriggered: {
                        EditorState.setRippleMode("affectedTracksMarkersRegions")
                        if (!EditorState.rippleEnabled) EditorState.rippleEnabled = true
                    }
                }

                ThemedMenuItem {
                    text: qsTr("All Tracks, Markers, and Regions") + (EditorState.rippleMode === "allTracksMarkersRegions" ? "  ✓" : "")
                    onTriggered: {
                        EditorState.setRippleMode("allTracksMarkersRegions")
                        if (!EditorState.rippleEnabled) EditorState.rippleEnabled = true
                    }
                }

                ThemedMenuSeparator {}

                ThemedMenuItem {
                    text: qsTr("Ripple Delete (Shift+Del)")
                    icon.name: Theme.icons.foldHorizontal
                    onTriggered: EditorState.rippleDelete()
                }
            }
        }

        TimelineToolbarToolButton {
            glyph: EditorState.ignoreGrouping ? Theme.icons.unlink : Theme.icons.link
            tooltip: EditorState.ignoreGrouping
                ? qsTr("Ignore Event Grouping: ON (Clips move independently)")
                : qsTr("Ignore Event Grouping: OFF (Grouped clips move together)")
            tooltipActionId: "toggleIgnoreGrouping"
            active: EditorState.ignoreGrouping
            onClicked: EditorState.toggleIgnoreGrouping()
        }

        TimelineToolbarToolButton {
            glyph: Theme.icons.foldHorizontal
            tooltip: qsTr("Ripple editing")
            tooltipBody: qsTr("When you trim or delete, later clips shift to close or open the gap.")
            tooltipIllustration: Component { RippleIllustration { } }
            tooltipActionId: "toggleRipple"
            active: EditorState.rippleEnabled
            onClicked: EditorState.rippleEnabled = !EditorState.rippleEnabled
        }

        TimelineToolbarZoomControl {
            host: toolbar
        }

        Rectangle {
            id: waveformZoomPill
            readonly property real zoom: EditorState.preferences.waveformZoom
            readonly property string labelText: zoom < 1.0
                ? qsTr("WF ×%1").arg(zoom.toFixed(2).replace(/0$/, ""))
                : qsTr("WF ×%1").arg(zoom.toFixed(1))

            visible: Math.abs(zoom - 1.0) > 0.01
            anchors.verticalCenter: parent.verticalCenter
            height: 20
            width: waveformZoomLabel.implicitWidth + 12
            radius: Theme.radiusSm
            color: waveformZoomMouse.containsMouse
                ? Theme.c.timelineToolbar.border
                : Theme.c.timelineToolbar.background
            border.width: 1
            border.color: Theme.c.timelineToolbar.border

            Text {
                id: waveformZoomLabel
                anchors.centerIn: parent
                text: waveformZoomPill.labelText
                color: Theme.c.timelineToolbarZoomReadout.foregroundMuted
                font.family: Theme.monoFontFamily
                font.pixelSize: Theme.fontSizeTick
            }

            ThemedToolTip {
                text: qsTr("Waveform vertical zoom (%1×). Does not affect audio gain. Click to reset, or use Shift+Up / Shift+Down.")
                    .arg(waveformZoomPill.zoom < 1.0
                         ? waveformZoomPill.zoom.toFixed(2).replace(/0$/, "")
                         : waveformZoomPill.zoom.toFixed(1))
                visible: waveformZoomMouse.containsMouse
            }

            MouseArea {
                id: waveformZoomMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: EditorState.preferences.resetWaveformZoom()
            }
        }

        TimelineToolbarSeparator { }

        TimelineToolbarToolButton {
            glyph: Theme.icons.slidersVertical
            tooltip: qsTr("Toggle audio mixer strip")
            tooltipActionId: "toggleMixerStrip"
            active: EditorState.preferences.audioMixerVisible
            onClicked: EditorState.preferences.audioMixerVisible = !EditorState.preferences.audioMixerVisible
        }

        TimelineToolbarToolButton {
            glyph: Theme.icons.spline
            tooltip: qsTr("Toggle keyframe strip")
            tooltipActionId: "toggleKeyframeStrip"
            active: EditorState.preferences.keyframeStripVisible
            onClicked: EditorState.preferences.keyframeStripVisible = !EditorState.preferences.keyframeStripVisible
        }

        TimelineToolbarToolButton {
            glyph: Theme.icons.film
            tooltip: qsTr("Toggle GOP structure overlay (I/P/B frames)")
            tooltipActionId: "toggleGopOverlay"
            active: EditorState.preferences.gopOverlayVisible
            onClicked: EditorState.preferences.gopOverlayVisible = !EditorState.preferences.gopOverlayVisible
        }

        TimelineToolbarToolButton {
            glyph: Theme.icons.search
            tooltip: qsTr("Find clips, markers, regions, or tracks")
            active: timelineFindDialog.opened
            onClicked: {
                timelineFindDialog.open()
                timelineFindInput.forceActiveFocus()
                timelineFindInput.selectAll()
            }
        }

        TimelineToolbarToolButton {
            glyph: Theme.icons.panelTop
            tooltip: qsTr("Timeline overview — a minimap of the whole project; click or drag it to jump the view")
            tooltipActionId: "toggleOverview"
            active: EditorState.preferences.timelineOverviewVisible
            onClicked: EditorState.preferences.timelineOverviewVisible = !EditorState.preferences.timelineOverviewVisible
        }
    }

    ThemedDialog {
        id: timelineFindDialog
        title: qsTr("Find on Timeline")
        width: 420
        modal: false
        showAccept: false
        rejectText: qsTr("Close")

        property var matches: []

        function refreshMatches() {
            matches = EditorState.searchTimeline(timelineFindInput.text)
        }

        Column {
            width: parent.width
            spacing: Theme.spacingSm

            ThemedTextField {
                id: timelineFindInput
                width: parent.width
                placeholderText: qsTr("Search clips, markers, regions, or tracks…")
                onTextChanged: timelineFindDialog.refreshMatches()
                onAccepted: {
                    if (timelineFindDialog.matches.length > 0) {
                        EditorState.jumpToTimelineMatch(timelineFindDialog.matches[0])
                        timelineFindDialog.close()
                    }
                }
            }

            ListView {
                width: parent.width
                height: Math.min(240, Math.max(40, count * 32))
                clip: true
                model: timelineFindDialog.matches
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 32
                    radius: 4
                    color: matchMouse.containsMouse ? Theme.c.surfaceRaised : "transparent"

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 8

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "[" + (modelData.kind || "") + "]"
                            font.pixelSize: 10
                            color: Theme.c.textMuted
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.label || ""
                            font.pixelSize: 12
                            color: Theme.c.textPrimary
                            elide: Text.ElideRight
                            width: Math.max(80, parent.width - 150)
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.detail || ""
                            font.pixelSize: 10
                            color: Theme.c.textSecondary
                            elide: Text.ElideRight
                        }
                    }

                    MouseArea {
                        id: matchMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            EditorState.jumpToTimelineMatch(modelData)
                            timelineFindDialog.close()
                        }
                    }
                }
            }
        }
    }
}
