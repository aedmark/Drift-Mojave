import QtQuick
import Drift

// Context menu for one bookmark flag.
ThemedContextMenu {
    id: menu

    property int bookmarkIndex: -1
    property string bookmarkLabel: ""
    property real bookmarkSeconds: 0
    // Empty means this flag is on the theme's marker colour.
    property string bookmarkColor: ""

    signal renameRequested(int index, string label)

    ThemedMenuItem {
        text: qsTr("Go to bookmark")
        icon.name: Theme.icons.bookmark
        onTriggered: EditorState.goToBookmark(menu.bookmarkIndex)
    }
    ThemedMenuItem {
        text: qsTr("Export Chapter Slice…")
        icon.name: Theme.icons.film
        onTriggered: {
            const slice = EditorState.virtualChapterSliceAtBookmark(menu.bookmarkIndex)
            if (!slice || !slice.valid)
                return
            if (slice.losslessEligible) {
                const container = slice.container || "mp4"
                const filters = EditorState.exportSaveFilters(container, false)
                const suffix = EditorState.exportDefaultSuffix(container, false)
                const url = FileDialogs.saveFile(qsTr("Export Chapter Slice"), filters,
                                                 slice.defaultFilename || "Chapter", suffix,
                                                 EditorState.lastExportFolder())
                if (url != "") {
                    EditorState.exportWithSettings(url, {
                        "streamCopy": true,
                        "keyframeCutMode": "previous",
                        "startUs": slice.startUs,
                        "endUs": slice.endUs
                    })
                }
            } else {
                EditorState.requestExportWorkArea(slice.startSeconds, slice.endSeconds)
            }
        }
    }
    ThemedMenuItem {
        text: qsTr("Set Work Area to Chapter Slice")
        onTriggered: EditorState.selectBookmarkSliceAsWorkArea(menu.bookmarkIndex)
    }
    ThemedMenuItem {
        text: qsTr("Open Chapter Slice as New Sequence")
        icon.name: Theme.icons.layers
        onTriggered: EditorState.extractToNewSequence("bookmark", String(menu.bookmarkIndex))
    }
    ThemedMenuItem {
        text: qsTr("Extract Chapter Slice as .drift Project…")
        icon.name: Theme.icons.save
        onTriggered: {
            const name = EditorState.defaultExtractionName("bookmark", String(menu.bookmarkIndex))
            const url = FileDialogs.saveFile(qsTr("Extract Chapter as New Project"),
                                             [qsTr("Drift project (*.drift)")],
                                             name, "drift")
            if (url != "")
                EditorState.extractToDriftProject(url, "bookmark", String(menu.bookmarkIndex))
        }
    }
    ThemedMenuItem {
        text: qsTr("Convert Bookmarks to Regions")
        visible: EditorState.bookmarks.length > 0
        onTriggered: EditorState.convertBookmarksToRegions()
    }
    ThemedMenuItem {
        text: qsTr("Export Chapters / Metadata…")
        visible: EditorState.bookmarks.length > 0
        onTriggered: EditorState.requestExportMetadata("bookmarks", "youtube_txt")
    }
    ThemedMenuItem {
        text: qsTr("Batch Export All Chapters…")
        visible: EditorState.bookmarks.length > 0
        onTriggered: EditorState.requestBatchExportDialog("bookmarks")
    }
    ThemedMenuItem {
        text: qsTr("Rename…")
        onTriggered: menu.renameRequested(menu.bookmarkIndex, menu.bookmarkLabel)
    }
    ThemedMenuSeparator { }

    // A row of shades rather than a submenu of colour names: picking a colour is a glance, and
    // the point of colouring flags is telling sections of a timeline apart at a glance too.
    // The first swatch is the theme's own colour, which is also how a flag is put back.
    Item {
        implicitWidth: colorRow.implicitWidth + Theme.spacingMd * 2
        implicitHeight: Theme.controlHeight

        Row {
            id: colorRow
            anchors.verticalCenter: parent.verticalCenter
            x: Theme.spacingMd
            spacing: Theme.spacingXs

            Repeater {
                model: [""].concat(Array.from(Theme.c.timelineBookmarkContextMenu.swatches, c => Qt.color(c).toString()))

                delegate: Rectangle {
                    id: swatch

                    required property string modelData

                    readonly property bool current: menu.bookmarkColor.toLowerCase()
                                                    === swatch.modelData.toLowerCase()

                    width: 18
                    height: 18
                    radius: Theme.radiusPill
                    color: swatch.modelData.length > 0 ? swatch.modelData
                                                       : Theme.c.timelineBookmarkMarker.foreground
                    border.width: swatch.current || swatchHover.hovered
                                  ? Theme.c.timelineBookmarkMarker.borderWidth * 2 : 0
                    border.color: Theme.c.timelineBookmarkMarker.border

                    HoverHandler { id: swatchHover }

                    TapHandler {
                        onTapped: {
                            EditorState.setBookmarkColor(menu.bookmarkIndex, swatch.modelData)
                            menu.close()
                        }
                    }

                    ThemedToolTip {
                        visible: swatchHover.hovered
                        text: swatch.modelData.length > 0 ? swatch.modelData : qsTr("Default colour")
                    }
                }
            }
        }
    }

    ThemedMenuSeparator { }
    ThemedMenuItem {
        text: qsTr("Delete")
        icon.name: Theme.icons.trash
        onTriggered: EditorState.removeBookmark(menu.bookmarkIndex)
    }
}
