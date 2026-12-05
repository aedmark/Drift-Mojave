import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Drift

// Preview, copy, or save timeline chapters, bookmarks, regions, and segment metadata
// in YouTube/plain TXT, FFMETADATA, Matroska XML, OGM, CSV, JSON, or VEGAS TSV formats.
ThemedDialog {
    id: root

    property var formats: []
    readonly property var scopes: [
        { id: "auto", name: qsTr("Auto (Chapters / Regions / Segments)") },
        { id: "bookmarks", name: qsTr("Bookmarks / Virtual Chapters Only") },
        { id: "regions", name: qsTr("Regions Only") },
        { id: "clips", name: qsTr("Timeline Segments (Clips) Only") },
        { id: "all", name: qsTr("All Items Combined") }
    ]

    property string selectedFormatId: "youtube_txt"
    property string selectedScopeId: "auto"
    property string previewText: ""
    property int entryCount: 0

    readonly property var currentFormat: {
        for (let i = 0; i < formats.length; ++i) {
            if (formats[i].id === selectedFormatId)
                return formats[i]
        }
        return formats.length > 0 ? formats[0] : null
    }

    title: qsTr("Export Chapters & Metadata")
    preferredWidth: Theme.dialogWidthLg
    acceptText: qsTr("Save…")
    rejectText: qsTr("Close")
    acceptOnReturn: false
    extraButtons: [{ id: "copy", text: qsTr("Copy to Clipboard"), variant: "secondary" }]

    function openDialog(defaultScope, defaultFormat) {
        formats = EditorState.metadataExportFormats()
        if (defaultScope && defaultScope.length > 0)
            selectedScopeId = defaultScope
        else
            selectedScopeId = "auto"

        if (defaultFormat && defaultFormat.length > 0)
            selectedFormatId = defaultFormat
        else if (formats.length > 0)
            selectedFormatId = formats[0].id

        syncCombos()
        refreshPreview()
        open()
    }

    function syncCombos() {
        for (let i = 0; i < formats.length; ++i) {
            if (formats[i].id === selectedFormatId) {
                formatCombo.currentIndex = i
                break
            }
        }
        for (let j = 0; j < scopes.length; ++j) {
            if (scopes[j].id === selectedScopeId) {
                scopeCombo.currentIndex = j
                break
            }
        }
    }

    function refreshPreview() {
        previewText = EditorState.previewMetadataExport(selectedFormatId, selectedScopeId)
        entryCount = EditorState.metadataExportCount(selectedFormatId, selectedScopeId)
    }

    onExtraClicked: (id) => {
        if (id === "copy")
            EditorState.copyMetadataToClipboard(selectedFormatId, selectedScopeId)
    }

    onAccepted: {
        const f = root.currentFormat
        if (!f)
            return
        const baseName = EditorState.projectFile.projectName || qsTr("Chapters")
        const url = FileDialogs.saveFile(qsTr("Export Chapters & Metadata"),
                                         [f.filter],
                                         baseName,
                                         f.extension,
                                         EditorState.lastExportFolder())
        if (url != "")
            EditorState.exportMetadataFile(url, f.id, root.selectedScopeId)
    }

    Connections {
        target: EditorState
        function onBookmarksChanged() { if (root.visible) root.refreshPreview() }
        function onRegionsChanged() { if (root.visible) root.refreshPreview() }
        function onProjectMutated() { if (root.visible) root.refreshPreview() }
    }

    contentItem: Column {
        width: parent ? parent.width : 520
        spacing: Theme.spacingLg

        RowLayout {
            width: parent.width
            spacing: Theme.spacingLg

            Column {
                Layout.fillWidth: true
                spacing: Theme.spacingXs

                ThemedLabel {
                    text: qsTr("Format")
                }

                ThemedComboBox {
                    id: formatCombo
                    width: parent.width
                    model: root.formats
                    textRole: "name"
                    onActivated: (idx) => {
                        if (idx >= 0 && idx < root.formats.length) {
                            root.selectedFormatId = root.formats[idx].id
                            root.refreshPreview()
                        }
                    }
                }
            }

            Column {
                Layout.fillWidth: true
                spacing: Theme.spacingXs

                ThemedLabel {
                    text: qsTr("Scope")
                }

                ThemedComboBox {
                    id: scopeCombo
                    width: parent.width
                    enabled: root.selectedFormatId !== "vegas_tsv"
                    model: root.scopes
                    textRole: "name"
                    onActivated: (idx) => {
                        if (idx >= 0 && idx < root.scopes.length) {
                            root.selectedScopeId = root.scopes[idx].id
                            root.refreshPreview()
                        }
                    }
                }
            }
        }

        RowLayout {
            width: parent.width
            spacing: Theme.spacingMd

            ThemedLabel {
                Layout.fillWidth: true
                size: "sm"
                tone: "muted"
                wrapMode: Text.Wrap
                text: root.currentFormat ? root.currentFormat.description : ""
            }

            ThemedChip {
                variant: "outline"
                text: root.entryCount === 1
                      ? qsTr("1 entry")
                      : qsTr("%1 entries").arg(root.entryCount)
            }
        }

        Flickable {
            id: previewFlick
            width: parent.width
            height: 240
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: previewArea.height
            ScrollBar.vertical: AppScrollBar { policy: ScrollBar.AsNeeded }

            ThemedTextArea {
                id: previewArea
                width: previewFlick.width
                height: Math.max(implicitHeight, previewFlick.height)
                readOnly: true
                font.family: Theme.monoFontFamily
                font.pixelSize: Theme.fontSizeXs
                wrapMode: TextArea.Wrap
                text: root.previewText
                placeholderText: qsTr("Add bookmarks, regions, or timeline clips to preview metadata.")
            }
        }
    }
}
