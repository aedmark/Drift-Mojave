import QtQuick
import QtQuick.Controls.Basic
import Drift

// Localhost MCP, written for the person connecting an assistant rather than for someone
// reading a protocol spec. Access is per session; the key persists so a pasted setup keeps
// working across launches.
//
// One surface, two hosts: AgentAccessDialog (the desktop header button) and the Agent
// access section of SettingsPane, which is where the phone reaches it. Phase 0 added a
// cut-down copy of this to SettingsPane, and the two immediately said different things
// about the same switch — the mobile copy offered only the Claude command, so an "Allow
// for this session" toggled there could not be connected from Cursor at all.
Column {
    id: root

    property bool detailsOpen: false
    // The dialog leads with its own explanation; the settings section has a heading above
    // it and does not need a second one.
    property bool showIntro: true

    spacing: Theme.spacingMd

    ThemedLabel {
        width: parent.width
        size: "sm"
        wrapMode: Text.WordWrap
        visible: root.showIntro
        text: qsTr("Localhost MCP access for Cursor, Claude, or other agents.")

        HoverHandler { id: introHover }

        ThemedToolTip {
            visible: introHover.hovered
            text: qsTr("Only programs on this device. Off by default each time you open Drift unless “Start agent on startup” is enabled. The key persists between sessions.")
        }
    }

    ThemedSwitch {
        checked: EditorState.mcp.enabled
        text: qsTr("Allow for this session")
        tooltip: qsTr("Let an assistant on this device edit this project until you turn it off or quit.")
        onToggled: EditorState.mcp.enabled = checked
    }

    // Visible whenever there is something to act on: normally that means access is
    // currently on, but a start-on-launch attempt that failed leaves startOnLaunch
    // set and running false — the switch has to stay reachable then too, or turning
    // it back off (to stop the next launch from trying again) has nowhere to happen.
    ThemedSwitch {
        visible: EditorState.mcp.running || EditorState.mcp.startOnLaunch
        checked: EditorState.mcp.startOnLaunch
        text: qsTr("Start agent on startup")
        tooltip: qsTr("Skip the manual toggle next time you open Drift. Turning access off resets this.")
        onToggled: EditorState.mcp.startOnLaunch = checked
    }

    ThemedLabel {
        width: parent.width
        visible: EditorState.mcp.error.length > 0
        text: EditorState.mcp.error
        color: Theme.c.agentAccessControls.foregroundError
    }

    Column {
        width: parent.width
        spacing: Theme.spacingMd
        visible: EditorState.mcp.running

        Row {
            spacing: Theme.spacingMd

            IconGlyph {
                glyph: Theme.icons.success
                iconSize: Theme.iconSizeMd
                iconColor: Theme.c.agentAccessControls.icon
                anchors.verticalCenter: parent.verticalCenter
            }

            Text {
                text: qsTr("Access is on")
                color: Theme.c.agentAccessControls.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                font.weight: Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        // The address alone is not enough to connect — the server rejects any request
        // without the session token — so the copyable setup has to sit beside the switch.
        ThemedLabel {
            width: parent.width
            wrapMode: Text.WordWrap
            visible: EditorState.mcp.url.length > 0
            size: "sm"
            text: qsTr("Listening on %1").arg(EditorState.mcp.url)
        }

        ThemedButton {
            variant: "ghost"
            glyph: Theme.icons.refresh
            text: qsTr("New key")
            tooltip: qsTr("Replace the key. Every assistant set up with the old one stops working until you copy the setup again.")
            onClicked: {
                EditorState.mcp.rotateToken()
                Toasts.success(qsTr("New key made — copy the setup again"))
            }
        }

        ThemedButton {
            width: parent.width
            variant: "secondary"
            glyph: Theme.icons.copy
            text: qsTr("Copy for Cursor")
            tooltip: qsTr("Copy a setup snippet to paste into Cursor")
            onClicked: {
                EditorState.mcp.copyCursorSnippet()
                Toasts.success(qsTr("Copied for Cursor"))
            }
        }

        ThemedButton {
            width: parent.width
            variant: "secondary"
            glyph: Theme.icons.copy
            text: qsTr("Copy for Claude")
            tooltip: qsTr("Copy a command to paste into Claude Code")
            onClicked: {
                EditorState.mcp.copyClaudeCommand()
                Toasts.success(qsTr("Copied for Claude"))
            }
        }

        ThemedButton {
            width: parent.width
            variant: "ghost"
            glyph: Theme.icons.copy
            text: qsTr("Copy a how-to for the agent")
            tooltip: qsTr("A short list of what the agent can do here — paste it into the chat")
            onClicked: {
                EditorState.mcp.copyAgentGuide()
                Toasts.success(qsTr("Copied how-to"))
            }
        }

        ThemedButton {
            variant: "ghost"
            glyph: root.detailsOpen ? Theme.icons.chevronDown : Theme.icons.chevronRight
            text: qsTr("More options")
            onClicked: root.detailsOpen = !root.detailsOpen
        }

        Column {
            width: parent.width
            spacing: Theme.spacingMd
            visible: root.detailsOpen

            ThemedButton {
                width: parent.width
                variant: "ghost"
                glyph: Theme.icons.copy
                text: qsTr("Copy one-time setup")
                tooltip: qsTr("Add this once to the assistant’s config. Access still has to be turned on here.")
                onClicked: {
                    EditorState.mcp.copyStdioSnippet()
                    Toasts.success(qsTr("Copied one-time setup"))
                }
            }
        }
    }
}
