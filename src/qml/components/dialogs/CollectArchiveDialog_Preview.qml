import QtQuick
import Drift

Item {
    implicitWidth: 960
    implicitHeight: 640

    readonly property var toolWindow: dlg

    CollectArchiveDialog {
        id: dlg
        folder: "file:///mnt/NAS/Archives/Episode3"
        onlyUsedMedia: true
        includeDerived: true
        trimMedia: true
        trimHandleSeconds: 2.0
        estimate: ({
            fileCount: 24,
            totalBytes: 1845493760,
            missingCount: 1,
            trimmableCount: 8
        })
    }
}
