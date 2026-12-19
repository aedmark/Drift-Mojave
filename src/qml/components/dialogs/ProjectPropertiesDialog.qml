import QtQuick
import QtQuick.Controls.Basic
import Drift

// Title, author and description — the metadata stamped into the .drift bundle. Author defaults
// from the last one used, so it is typed once rather than per project.
ThemedDialog {
    id: root

    title: qsTr("Project properties")
    acceptText: qsTr("Save")
    preferredWidth: Theme.dialogWidthMd
    // Return would commit while the user is still in the description.
    acceptOnReturn: false

    function openDialog() {
        const meta = EditorState.projectFile.projectMetadata
        titleField.text = meta.title
        authorField.text = meta.author
        descriptionField.text = meta.description
        createdLabel.text = Qt.formatDateTime(meta.createdAt, Locale.ShortFormat)
        modifiedLabel.text = Qt.formatDateTime(meta.modifiedAt, Locale.ShortFormat)
        open()
    }

    onAccepted: EditorState.projectFile.setProjectMetadata(titleField.text, authorField.text,
                                               descriptionField.text)

    contentItem: Column {
        spacing: Theme.spacingMd
        width: parent ? parent.width : 400

        Column {
            width: parent.width
            spacing: Theme.spacingXs

            ThemedLabel {
                text: qsTr("Title")
            }

            ThemedTextField {
                id: titleField
                width: parent.width
                placeholderText: qsTr("Untitled Project")
            }
        }

        Column {
            width: parent.width
            spacing: Theme.spacingXs

            ThemedLabel {
                text: qsTr("Author")
            }

            ThemedTextField {
                id: authorField
                width: parent.width
                placeholderText: qsTr("Your name")
            }
        }

        Column {
            width: parent.width
            spacing: Theme.spacingXs

            ThemedLabel {
                text: qsTr("Description / Notes")
            }

            ThemedTextArea {
                id: descriptionField
                width: parent.width
                height: 96
                placeholderText: qsTr("What this project is or project notes")
            }
        }

        Row {
            spacing: Theme.spacingLg

            ThemedLabel {
                size: "sm"
                text: qsTr("Created")
            }

            ThemedLabel {
                id: createdLabel
                size: "sm"
                tone: "default"
            }

            ThemedLabel {
                size: "sm"
                text: qsTr("Modified")
            }

            ThemedLabel {
                id: modifiedLabel
                size: "sm"
                tone: "default"
            }
        }
    }
}
