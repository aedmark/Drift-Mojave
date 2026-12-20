import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Drift

// Non-destructive folder packager ("Collect & Archive"). Copies (or losslessly stream-copies with
// handles) project media into categorized subfolders alongside a standalone <Project>.drift copy
// without modifying or relinking the open working project.
ThemedDialog {
    id: root

    property url folder: ""
    property bool onlyUsedMedia: true
    property bool includeDerived: true
    property bool trimMedia: false
    property double trimHandleSeconds: 2.0
    property var estimate: ({ fileCount: 0, totalBytes: 0, missingCount: 0, trimmableCount: 0 })

    readonly property bool archiving: EditorState.projectFile.archivingProject
    readonly property var handleOptions: [
        { label: qsTr("0.5 s"), value: 0.5 },
        { label: qsTr("1 s"), value: 1.0 },
        { label: qsTr("2 s"), value: 2.0 },
        { label: qsTr("5 s"), value: 5.0 },
        { label: qsTr("10 s"), value: 10.0 }
    ]

    title: archiving ? qsTr("Archiving project") : qsTr("Collect & Archive")
    preferredWidth: 460
    showFooter: false
    showAccept: false
    showReject: false
    acceptOnReturn: false
    closePolicy: archiving ? Popup.CloseOnEscape
                           : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)

    function openDialog() {
        refreshEstimate()
        open()
    }

    function refreshEstimate() {
        estimate = EditorState.projectFile.estimateArchive(
            onlyUsedMedia, includeDerived, trimMedia, trimHandleSeconds)
    }

    function chooseFolder() {
        const url = FileDialogs.openDirectory(qsTr("Collect & Archive to Folder"))
        if (url != "")
            folder = url
    }

    function displayFolderPath(urlValue) {
        const text = urlValue ? decodeURIComponent(urlValue.toString()) : ""
        if (text.startsWith("file://"))
            return text.slice(7)
        return text
    }

    function formatBytes(bytes) {
        const n = Number(bytes) || 0
        if (n >= 1024 * 1024 * 1024)
            return (n / (1024 * 1024 * 1024)).toFixed(2) + " " + qsTr("GB")
        if (n >= 1024 * 1024)
            return (n / (1024 * 1024)).toFixed(1) + " " + qsTr("MB")
        if (n >= 1024)
            return (n / 1024).toFixed(0) + " " + qsTr("KB")
        return n + " " + qsTr("B")
    }

    function estimateSummary() {
        const files = Number(estimate.fileCount) || 0
        const bytes = formatBytes(estimate.totalBytes)
        const trimmable = Number(estimate.trimmableCount) || 0
        let text = qsTr("%1 files · %2").arg(files).arg(bytes)
        if (trimMedia && trimmable > 0)
            text += " · " + qsTr("%1 trimmable").arg(trimmable)
        return text
    }

    function startArchive() {
        if (folder == "" || archiving)
            return
        EditorState.projectFile.archiveProjectToFolder(
            folder, onlyUsedMedia, includeDerived, trimMedia, trimHandleSeconds)
    }

    onClosed: {
        if (root.archiving)
            EditorState.projectFile.cancelArchiveProject()
    }

    Connections {
        target: EditorState.projectFile
        function onArchiveFinished(ok, _result) {
            if (ok && root.opened)
                root.close()
        }
    }

    contentItem: Column {
        spacing: Theme.spacingXl
        width: parent ? parent.width : 428

        LabelledProgressRing {
            width: parent.width
            visible: root.archiving
            value: EditorState.projectFile.archiveProgress
            indeterminate: EditorState.projectFile.archiveProgress <= 0
        }

        ThemedLabel {
            width: parent.width
            visible: root.archiving
            horizontalAlignment: Text.AlignHCenter
            size: "sm"
            wrapMode: Text.WordWrap
            text: qsTr("Copying media and writing standalone .drift archive…")
        }

        Column {
            width: parent.width
            visible: !root.archiving
            spacing: Theme.spacingLg

            RowLayout {
                width: parent.width
                spacing: Theme.spacingMd

                ThemedTextField {
                    Layout.fillWidth: true
                    readOnly: true
                    placeholderText: qsTr("Choose destination folder…")
                    text: root.displayFolderPath(root.folder)
                }

                ThemedButton {
                    text: qsTr("Browse…")
                    variant: "secondary"
                    onClicked: root.chooseFolder()
                }
            }

            ThemedCheckBox {
                width: parent.width
                text: qsTr("Used media only")
                tooltip: qsTr("Exclude unused media bin items from the archived project and folder.")
                checked: root.onlyUsedMedia
                onToggled: {
                    root.onlyUsedMedia = checked
                    root.refreshEstimate()
                }
            }

            ThemedCheckBox {
                width: parent.width
                text: qsTr("Include derived files")
                tooltip: qsTr("Include mattes, face tracks, depth maps, and stabilized files.")
                checked: root.includeDerived
                onToggled: {
                    root.includeDerived = checked
                    root.refreshEstimate()
                }
            }

            ThemedCheckBox {
                width: parent.width
                text: qsTr("Trim media with handles (lossless)")
                tooltip: qsTr("Stream-copy only used clip ranges with handles; falls back to full copy when needed.")
                checked: root.trimMedia
                onToggled: {
                    root.trimMedia = checked
                    root.refreshEstimate()
                }
            }

            RowLayout {
                width: parent.width
                visible: root.trimMedia
                spacing: Theme.spacingMd

                ThemedLabel {
                    text: qsTr("Handles")
                    size: "sm"
                }

                ThemedComboBox {
                    id: handleCombo
                    Layout.preferredWidth: 110
                    model: root.handleOptions
                    textRole: "label"
                    currentIndex: 2
                    onActivated: {
                        const entry = root.handleOptions[currentIndex]
                        if (entry) {
                            root.trimHandleSeconds = entry.value
                            root.refreshEstimate()
                        }
                    }
                }

                Item { Layout.fillWidth: true }
            }

            ThemedLabel {
                width: parent.width
                size: "sm"
                wrapMode: Text.WordWrap
                text: root.estimateSummary()
            }

            ThemedLabel {
                width: parent.width
                visible: (Number(root.estimate.missingCount) || 0) > 0
                size: "xs"
                wrapMode: Text.WordWrap
                color: Theme.warning
                text: qsTr("%1 missing file(s) will be skipped.").arg(Number(root.estimate.missingCount) || 0)
            }

            ThemedLabel {
                width: parent.width
                size: "xs"
                wrapMode: Text.WordWrap
                text: qsTr("Creates Video, Audio, Images, Derived and Other next to the archived .drift copy without changing the open project.")
            }
        }

        Row {
            anchors.right: parent.right
            spacing: Theme.spacingLg

            ThemedButton {
                text: qsTr("Cancel")
                variant: root.archiving ? "destructive" : "secondary"
                onClicked: root.close()
            }

            ThemedButton {
                visible: !root.archiving
                text: qsTr("Archive")
                variant: "primary"
                enabled: root.folder != ""
                onClicked: root.startArchive()
            }
        }
    }
}
