import QtQuick
import QtQuick.Controls.Basic
import Drift

ThemedDialog {
    id: root

    // Combo and tag fields live in the section components. These aliases keep
    // syncComboIndices() and buildSettings() addressing them by the same names.
    property alias frameRateCombo: videoSection.frameRateCombo
    property alias gifFrameRateCombo: gifSection.gifFrameRateCombo
    property alias videoCodecCombo: videoSection.videoCodecCombo
    property alias audioCodecCombo: videoSection.audioCodecCombo
    property alias audioBitrateCombo: videoSection.audioBitrateCombo
    property alias presetCombo: videoSection.presetCombo
    property alias audioOnlyCodecCombo: audioSection.audioOnlyCodecCombo
    property alias audioOnlyBitrateCombo: audioSection.audioOnlyBitrateCombo
    property alias tagTitleField: audioSection.tagTitleField
    property alias tagArtistField: audioSection.tagArtistField
    property alias tagAlbumField: audioSection.tagAlbumField
    property alias tagCommentField: audioSection.tagCommentField

    title: qsTr("Export")
    acceptText: qsTr("Export")
    preferredWidth: Theme.dialogWidthLg

    property string exportMode: "video" // "video" | "audio" | "gif" | "lossless"
    property string keyframeCutMode: "previous"
    property var losslessPlan: ({})
    property var smartRenderPlan: ({})
    property string scaleId: "source"
    property int targetHeight: 0
    property int videoBitrateKbps: 12000
    property string videoCodecId: "h264"
    property string rateControl: "crf"
    property int crf: 18
    property string videoPreset: "medium"
    property string audioCodecId: "aac"
    property int audioBitrateKbps: 192
    property bool advancedOpen: false
    property bool exportWorkAreaOnly: false
    property bool useBakes: true
    property bool smartRender: true
    property bool normalizeLoudness: false
    property real targetLufs: -14.0
    property bool embedChapters: true
    property var staleBakes: []
    // The timeline to render: "" is the main one. The open timeline's work area and the main
    // timeline's bakes only apply to those timelines.
    property string sequenceId: ""
    property var timelineChoices: []
    readonly property bool exportsOpenTimeline: sequenceId === EditorState.activeSequenceId
    readonly property bool exportsMainTimeline: sequenceId === ""

    // Export frame rate. fpsNum 0 means "follow the project fps". Rational so the
    // NTSC rates (30000/1001 and friends) survive the round-trip.
    property string frameRateId: "project"
    property int fpsNum: 0
    property int fpsDen: 1
    property var frameRateOptions: []
    readonly property bool frameRateCustom: frameRateId === "custom"

    // Bitrate combo: preset kbps values, or "custom"
    property string audioBitrateChoice: "192"
    readonly property var audioBitratePresets: [96, 128, 160, 192, 256, 320]
    readonly property var audioBitrateModel: [
        { label: qsTr("96 kbps"), value: "96" },
        { label: qsTr("128 kbps"), value: "128" },
        { label: qsTr("160 kbps"), value: "160" },
        { label: qsTr("192 kbps"), value: "192" },
        { label: qsTr("256 kbps"), value: "256" },
        { label: qsTr("320 kbps"), value: "320" },
        { label: qsTr("Custom"), value: "custom" }
    ]

    property var videoCodecs: []
    property var audioCodecs: []
    property var scaleOptions: []
    property var currentVideoCodec: ({})
    property var currentAudioCodec: ({})

    readonly property bool videoLossless: !!(currentVideoCodec && currentVideoCodec.lossless)
    readonly property bool videoHasAlpha: !!(currentVideoCodec && currentVideoCodec.hasAlpha)
    readonly property bool videoSupportsCrf: !!(currentVideoCodec && currentVideoCodec.supportsCrf)
    readonly property bool videoSupportsBitrate: !!(currentVideoCodec && currentVideoCodec.supportsBitrate)
    readonly property bool videoSupportsPreset: !!(currentVideoCodec && currentVideoCodec.supportsPreset)
    readonly property var videoPresetList: (currentVideoCodec && currentVideoCodec.presets) ? currentVideoCodec.presets : []
    readonly property bool audioLossless: !!(currentAudioCodec && currentAudioCodec.lossless)
    readonly property bool isAudioOnly: exportMode === "audio"
    readonly property bool isGifExport: exportMode === "gif"
    readonly property bool isLosslessExport: exportMode === "lossless"
    readonly property bool videoCodecSmartRenderCapable: exportMode === "video"
        && (videoCodecId.indexOf("h264") === 0 || videoCodecId.indexOf("h265") === 0
            || videoCodecId.indexOf("hevc") === 0 || videoCodecId === "prores")
    readonly property int currentBatchCount: {
        void(EditorState.regions)
        void(EditorState.bookmarks)
        void(EditorState.selectionRevision)
        void(EditorState.scenes.list)
        return EditorState.batchSourceCount(batchSourceMode)
    }
    showAccept: !isLosslessExport || (batchRenderRegions && currentBatchCount > 0) || !!(losslessPlan && losslessPlan.eligible)

    function refreshLosslessPlan() {
        losslessPlan = EditorState.analyzeLosslessStreamCopy(buildSettings())
    }

    function refreshSmartRenderPlan() {
        if (!videoCodecSmartRenderCapable) {
            smartRenderPlan = ({})
            return
        }
        smartRenderPlan = EditorState.analyzeSmartRenderPlan(buildSettings())
    }

    onExportWorkAreaOnlyChanged: {
        if (isLosslessExport)
            refreshLosslessPlan()
        else if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }
    onExportModeChanged: {
        if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }
    onVideoCodecIdChanged: {
        if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }
    onTargetHeightChanged: {
        if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }
    onFpsNumChanged: {
        if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }
    onFpsDenChanged: {
        if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }
    onSmartRenderChanged: {
        if (root.opened && exportMode === "video")
            refreshSmartRenderPlan()
    }

    function codecById(list, id) {
        for (var i = 0; i < list.length; ++i) {
            if (list[i].id === id)
                return list[i]
        }
        return null
    }

    function firstAvailableId(list, preferred) {
        var pref = codecById(list, preferred)
        if (pref && pref.available)
            return preferred
        for (var i = 0; i < list.length; ++i) {
            if (list[i].available)
                return list[i].id
        }
        return preferred
    }

    // Catalog from the engine plus a Custom… escape hatch for rates not listed.
    readonly property var frameRateModel: {
        var list = []
        for (var i = 0; i < frameRateOptions.length; ++i)
            list.push(frameRateOptions[i])
        list.push({ id: "custom", label: qsTr("Custom…"), fpsNum: 0, fpsDen: 1 })
        return list
    }

    // Picks the catalog entry matching num/den, else "custom" for a hand-typed rate.
    function frameRateIdFor(num, den) {
        if (!(num > 0) || !(den > 0))
            return "project"
        for (var i = 0; i < frameRateOptions.length; ++i) {
            var o = frameRateOptions[i]
            if (o.fpsNum === num && o.fpsDen === den)
                return o.id
        }
        return "custom"
    }

    function applyFrameRateChoice(entry) {
        if (!entry)
            return
        frameRateId = entry.id
        if (entry.id === "custom") {
            // Keep whatever rate was showing; only fall back when following the project.
            if (!(fpsNum > 0)) {
                fpsNum = EditorState.projectFile.projectFps()
                fpsDen = 1
            }
        } else {
            fpsNum = entry.fpsNum
            fpsDen = entry.fpsDen
        }
    }

    function syncAudioBitrateChoice() {
        var s = String(audioBitrateKbps)
        for (var i = 0; i < audioBitratePresets.length; ++i) {
            if (audioBitratePresets[i] === audioBitrateKbps) {
                audioBitrateChoice = s
                return
            }
        }
        audioBitrateChoice = "custom"
    }

    function applyAudioBitrateChoice(choice) {
        audioBitrateChoice = choice
        if (choice !== "custom") {
            var n = parseInt(choice, 10)
            if (!isNaN(n))
                audioBitrateKbps = n
        }
    }

    function refreshCodecMeta() {
        currentVideoCodec = codecById(videoCodecs, videoCodecId) || {}
        currentAudioCodec = codecById(audioCodecs, audioCodecId) || {}
        if (videoLossless)
            rateControl = "crf"
        else if (!videoSupportsCrf && videoSupportsBitrate)
            rateControl = "bitrate"
        else if (videoSupportsCrf && rateControl !== "bitrate")
            rateControl = "crf"
    }

    function applyVideoCodecDefaults(codec) {
        if (!codec)
            return
        crf = codec.defaultCrf
        if (codec.defaultPreset)
            videoPreset = codec.defaultPreset
        if (codec.lossless)
            rateControl = "crf"
        else if (!codec.supportsCrf && codec.supportsBitrate)
            rateControl = "bitrate"
        else if (codec.supportsCrf)
            rateControl = "crf"
    }

    function formatWorkAreaTime(seconds) {
        const clamped = Math.max(0, seconds)
        const m = Math.floor(clamped / 60)
        const s = clamped - m * 60
        const whole = Math.floor(s)
        const frac = Math.floor((s - whole) * 100)
        return String(m).padStart(2, "0") + ":" + String(whole).padStart(2, "0") + "."
               + String(frac).padStart(2, "0")
    }

    function applyGifDefaults() {
        if (!(fpsNum > 0) || frameRateId === "project") {
            fpsNum = 15
            fpsDen = 1
            frameRateId = frameRateIdFor(15, 1)
        }
        if (EditorState.workAreaActive)
            exportWorkAreaOnly = true
    }

    function openBatchDialog(sourceMode) {
        openDialog(false)
        batchSourceMode = (sourceMode && sourceMode.length > 0) ? sourceMode : "regions"
        batchRenderRegions = true
        for (let i = 0; i < batchSources.length; ++i) {
            if (batchSources[i].id === batchSourceMode) {
                batchFilenameTemplate = "{Project}_" + batchSources[i].token + "_{Index}.{ext}"
                if (typeof batchSourceCombo !== "undefined")
                    batchSourceCombo.currentIndex = i
                break
            }
        }
        open()
    }

    function openDialog(forceWorkArea) {
        videoCodecs = EditorState.exportVideoCodecs()
        audioCodecs = EditorState.exportAudioCodecs()
        scaleOptions = EditorState.exportScaleOptions()
        frameRateOptions = EditorState.exportFrameRateOptions()
        timelineChoices = EditorState.exportTimelineChoices()
        sequenceId = EditorState.activeSequenceId

        var defaults = EditorState.exportDefaultSettings()
        var remembered = EditorState.lastExportSettings()
        var hasRemembered = EditorState.hasLastExportSettings()
        var src = hasRemembered ? remembered : defaults

        // Always open on Video unless the last export was audio-only, GIF, or Lossless.
        exportMode = hasRemembered && src.streamCopy ? "lossless"
                : hasRemembered && src.gifExport ? "gif"
                : hasRemembered && src.audioOnly ? "audio" : "video"
        keyframeCutMode = (src.keyframeCutMode !== undefined && src.keyframeCutMode !== null && src.keyframeCutMode !== "")
                ? String(src.keyframeCutMode)
                : "previous"
        videoCodecId = firstAvailableId(videoCodecs, src.videoCodecId || defaults.videoCodecId || "h264")
        audioCodecId = firstAvailableId(audioCodecs, src.audioCodecId || defaults.audioCodecId || "aac")
        rateControl = src.rateControl || defaults.rateControl || "crf"
        crf = src.crf
        if (videoCodecId === "h264")
            crf = Math.max(1, crf)
        videoBitrateKbps = src.videoBitrateKbps || defaults.videoBitrateKbps || 12000
        videoPreset = src.videoPreset || defaults.videoPreset || "medium"
        audioBitrateKbps = src.audioBitrateKbps || defaults.audioBitrateKbps || 192

        // Older builds saved x264 CRF 0 with a prohibitively slow preset.
        // Some builds already clamped that value to 1, so migrate both legacy
        // combinations to the fast, usable default encoder and quality.
        if (hasRemembered && src.videoCodecId === "h264"
                && src.rateControl === "crf" && Number(src.crf) <= 1
                && (src.videoPreset === "veryslow" || src.videoPreset === "placebo")) {
            videoCodecId = firstAvailableId(videoCodecs, defaults.videoCodecId)
            applyVideoCodecDefaults(codecById(videoCodecs, videoCodecId))
        }
        syncAudioBitrateChoice()

        var restoredNum = src.fpsNum
        var restoredDen = src.fpsDen
        if (!(restoredNum > 0) || !(restoredDen > 0)) {
            restoredNum = 0
            restoredDen = 1
        }
        fpsNum = restoredNum
        fpsDen = restoredDen
        frameRateId = frameRateIdFor(restoredNum, restoredDen)
        if (exportMode === "gif")
            applyGifDefaults()

        advancedOpen = false
        smartRender = (src.smartRender !== undefined) ? (src.smartRender === true) : true
        normalizeLoudness = (src.normalizeLoudness === true)
        targetLufs = (src.targetLufs !== undefined && src.targetLufs !== null) ? Number(src.targetLufs) : -14.0
        exportWorkAreaOnly = EditorState.workAreaActive
                && (forceWorkArea === true || remembered.exportWorkAreaOnly === true)
        embedChapters = remembered.embedChapters

        var meta = EditorState.projectFile.projectMetadata
        tagTitleField.text = meta.title || EditorState.projectFile.projectName || ""
        tagArtistField.text = meta.author || ""
        tagAlbumField.text = ""
        tagCommentField.text = meta.description || ""

        var restoredScale = false
        if (hasRemembered && src.scaleId && scaleOptions.length > 0) {
            for (var i = 0; i < scaleOptions.length; ++i) {
                if (scaleOptions[i].id === src.scaleId) {
                    scaleId = scaleOptions[i].id
                    targetHeight = scaleOptions[i].targetHeight
                    restoredScale = true
                    break
                }
            }
        }
        if (!restoredScale) {
            if (scaleOptions.length > 0) {
                scaleId = scaleOptions[0].id
                targetHeight = scaleOptions[0].targetHeight
                if (!hasRemembered && scaleOptions[0].videoBitrateKbps)
                    videoBitrateKbps = scaleOptions[0].videoBitrateKbps
            } else {
                scaleId = "source"
                targetHeight = 0
            }
        }

        // Codec catalog defaults only on a fresh dialog — otherwise they wipe the remembered CRF.
        if (!hasRemembered)
            applyVideoCodecDefaults(codecById(videoCodecs, videoCodecId))
        refreshCodecMeta()
        syncComboIndices()
        if (exportMode === "lossless")
            refreshLosslessPlan()
        else if (exportMode === "video")
            refreshSmartRenderPlan()
        open()
    }

    function openAudioOnly() {
        openDialog()
        exportMode = "audio"
        syncComboIndices()
    }

    function syncComboIndices() {
        timelineCombo.currentIndex = Math.max(0, timelineCombo.indexOfValue(sequenceId))
        if (frameRateCombo)
            frameRateCombo.currentIndex = Math.max(0, frameRateCombo.indexOfValue(frameRateId))
        if (gifFrameRateCombo)
            gifFrameRateCombo.currentIndex = Math.max(0, gifFrameRateCombo.indexOfValue(frameRateId))
        if (videoCodecCombo)
            videoCodecCombo.currentIndex = Math.max(0, videoCodecCombo.indexOfValue(videoCodecId))
        if (audioCodecCombo)
            audioCodecCombo.currentIndex = Math.max(0, audioCodecCombo.indexOfValue(audioCodecId))
        if (audioOnlyCodecCombo)
            audioOnlyCodecCombo.currentIndex = Math.max(0, audioOnlyCodecCombo.indexOfValue(audioCodecId))
        if (audioBitrateCombo)
            audioBitrateCombo.currentIndex = Math.max(0, audioBitrateCombo.indexOfValue(audioBitrateChoice))
        if (audioOnlyBitrateCombo)
            audioOnlyBitrateCombo.currentIndex = Math.max(0, audioOnlyBitrateCombo.indexOfValue(audioBitrateChoice))
        if (videoSupportsPreset && videoPresetList.length > 0 && presetCombo) {
            var pi = videoPresetList.indexOf(videoPreset)
            presetCombo.currentIndex = pi >= 0 ? pi : Math.max(0, videoPresetList.indexOf(
                                                                   currentVideoCodec.defaultPreset || ""))
            if (presetCombo.currentIndex >= 0 && presetCombo.currentIndex < videoPresetList.length)
                videoPreset = videoPresetList[presetCombo.currentIndex]
        }
    }

    function buildSettings() {
        var s = {
            "scaleId": scaleId,
            "targetHeight": targetHeight,
            "fpsNum": isAudioOnly ? 0 : fpsNum,
            "fpsDen": isAudioOnly ? 1 : fpsDen,
            "videoCodecId": videoCodecId,
            "rateControl": videoLossless ? "crf" : rateControl,
            "crf": crf,
            "videoBitrateKbps": videoBitrateKbps,
            "videoPreset": videoPreset,
            "audioCodecId": audioCodecId,
            "audioBitrateKbps": audioBitrateKbps,
            "audioOnly": isAudioOnly,
            "gifExport": isGifExport,
            "streamCopy": isLosslessExport,
            "keyframeCutMode": keyframeCutMode,
            "exportWorkAreaOnly": exportWorkAreaOnly && EditorState.workAreaActive && exportsOpenTimeline,
            "bakes": useBakes ? "all" : "none",
            "smartRender": smartRender,
            "losslessFallback": batchLosslessFallback,
            "normalizeLoudness": normalizeLoudness,
            "targetLufs": targetLufs,
            "embedChapters": embedChapters && !isGifExport,
            "sequenceId": sequenceId
        }
        if (s.exportWorkAreaOnly) {
            s.startUs = Math.round(EditorState.workAreaInSeconds * 1000000)
            s.endUs = Math.round(EditorState.workAreaOutSeconds * 1000000)
        }
        if (isAudioOnly) {
            if (tagTitleField.text.length)
                s.metadataTitle = tagTitleField.text
            if (tagArtistField.text.length)
                s.metadataArtist = tagArtistField.text
            if (tagAlbumField.text.length)
                s.metadataAlbum = tagAlbumField.text
            if (tagCommentField.text.length)
                s.metadataComment = tagCommentField.text
        }
        return s
    }

    onAccepted: {
        if (isLosslessExport && !(batchRenderRegions && currentBatchCount > 0)) {
            refreshLosslessPlan()
            if (!(losslessPlan && losslessPlan.eligible))
                return
        }
        if (useBakes && exportsMainTimeline && !isAudioOnly && !isGifExport && !isLosslessExport) {
            const wholeRange = !(exportWorkAreaOnly && EditorState.workAreaActive && exportsOpenTimeline)
            staleBakes = EditorState.bakes.staleBakesIn(
                wholeRange ? 0 : EditorState.workAreaInSeconds,
                wholeRange ? EditorState.durationSeconds : EditorState.workAreaOutSeconds)
            if (staleBakes.length > 0) {
                staleBakesDialog.open()
                return
            }
        }
        startExport("all")
    }

    property bool batchRenderRegions: false
    property string batchSourceMode: "regions" // "regions" | "bookmarks" | "selection" | "scenes"
    property bool batchLosslessFallback: true
    property string batchFilenameTemplate: "{Project}_{Region}_{Index}.{ext}"
    readonly property var batchSources: [
        { id: "regions", name: qsTr("Timeline Regions (%1)").arg(EditorState.batchSourceCount("regions")), token: "{Region}" },
        { id: "bookmarks", name: qsTr("Chapters / Bookmarks (%1)").arg(EditorState.batchSourceCount("bookmarks")), token: "{Chapter}" },
        { id: "selection", name: qsTr("Selected Clips (%1)").arg(EditorState.batchSourceCount("selection")), token: "{Clip}" },
        { id: "scenes", name: qsTr("Detected Scenes (%1)").arg(EditorState.batchSourceCount("scenes")), token: "{Scene}" }
    ]

    function pickOutput(bakeMode) {
        var container = isLosslessExport
                ? ((losslessPlan && losslessPlan.container) ? losslessPlan.container : "mkv")
                : isGifExport ? "gif"
                : isAudioOnly
                  ? EditorState.exportPreferredAudioOnlyContainer(audioCodecId)
                  : EditorState.exportPreferredContainer(videoCodecId, audioCodecId)
        var filters = EditorState.exportSaveFilters(container, isAudioOnly)
        var suffix = EditorState.exportDefaultSuffix(container, isAudioOnly)
        if (batchRenderRegions && currentBatchCount > 0) {
            if (!FileDialogs.supportsDirectoryPicker()) {
                Toasts.warning(qsTr("Folder picker is unavailable on this platform."))
                return ""
            }
            var folder = EditorState.lastExportFolder()
            var startDir = folder.length > 0
                    ? (folder.startsWith("/") ? "file://" : "file:///") + folder.replace(/\\/g, "/")
                    : ""
            var dirUrl = FileDialogs.openDirectory(qsTr("Choose folder for Batch Export"), startDir)
            if (dirUrl != "") {
                const batchSettings = buildSettings()
                batchSettings.bakes = useBakes ? (bakeMode || "all") : "none"
                batchSettings.exportWorkAreaOnly = false
                if (EditorState.batchExport(batchSourceMode, dirUrl, batchFilenameTemplate, [], batchSettings))
                    Toasts.info(qsTr("Batch export started…"))
            } else {
                Toasts.info(qsTr("Batch export cancelled."))
            }
            return ""
        }
        var dialogTitle = isLosslessExport ? qsTr("Lossless Stream Copy Export")
                : isGifExport ? qsTr("Export GIF")
                : isAudioOnly ? qsTr("Export Audio") : qsTr("Export Video")
        // SAF offers no overwrite, so a repeated default name would only ever pick up " (1)".
        var suggestedName = Qt.platform.os === "android"
                ? EditorState.projectFile.projectName + " " + Qt.formatDateTime(new Date(), "yyyyMMdd_HHmmss")
                : EditorState.projectFile.projectName
        return FileDialogs.saveFile(dialogTitle, filters,
                                    suggestedName, suffix,
                                    EditorState.lastExportFolder())
    }

    function startExport(bakeMode) {
        var url = pickOutput(bakeMode)
        if (url != "") {
            const settings = buildSettings()
            settings.bakes = useBakes ? bakeMode : "none"
            EditorState.exportWithSettings(url, settings)
            Toasts.info(qsTr("Export started…"))
        } else {
            Toasts.info(qsTr("Export cancelled."))
        }
    }

    // Queued renders use the editor's frozen copy of the project, so the dialog can close at once.
    function queueExport(target) {
        var url = pickOutput()
        if (url == "")
            return
        const jobId = RenderQueue.addCurrent(url, buildSettings(), target)
        if (jobId === "")
            return
        Toasts.info(target === "farm" ? qsTr("Sent to the render farm")
                    : RenderQueue.autoStart ? qsTr("Added to the render queue")
                    : qsTr("Added to the render queue. Press Start there to render it."))
        root.close()
    }

    function queueChapters(target) {
        const dirUrl = FileDialogs.openDirectory(qsTr("Choose folder for chapter clips"),
                                                 EditorState.lastExportFolder())
        if (!dirUrl || dirUrl.toString().length === 0)
            return
        const res = RenderQueue.addChapterBatch(dirUrl, buildSettings(), target)
        if (res.error && res.error.length > 0) {
            Toasts.warning(res.error)
            return
        }
        Toasts.info(qsTr("Queued %n chapter(s) to the render queue", "", res.queued))
        root.close()
    }

    readonly property bool queueAvailable: Qt.platform.os !== "android" && Qt.platform.os !== "wasm"
    extraButtons: {
        if (!queueAvailable)
            return []
        const buttons = [{ id: "queue", text: qsTr("Add to queue") }]
        if (EditorState.bookmarks.length > 0)
            buttons.push({ id: "queue_chapters", text: qsTr("Queue chapters…") })
        if (RenderFarm.running)
            buttons.push({ id: "farm", text: qsTr("Send to farm") })
        return buttons
    }
    onExtraClicked: (id) => {
        if (id === "queue_chapters")
            queueChapters("local")
        else
            queueExport(id === "farm" ? "farm" : "local")
    }

    ThemedDialog {
        id: staleBakesDialog
        title: qsTr("Some pre-rendered sections are out of date")
        preferredWidth: Theme.dialogWidthSm
        showFooter: false
        acceptOnReturn: false

        contentItem: Column {
            width: parent ? parent.width : Theme.dialogWidthSm
            spacing: Theme.spacingXl

            ThemedLabel {
                width: parent.width
                size: "sm"
                tone: "default"
                text: qsTr("%n pre-rendered section(s) no longer match your edits. Exporting them as is uses the old pictures.", "",
                           root.staleBakes.length)
            }

            Flow {
                width: parent.width
                spacing: Theme.spacingMd

                ThemedButton {
                    variant: "primary"
                    text: qsTr("Re-render first")
                    onClicked: {
                        staleBakesDialog.close()
                        EditorState.bakes.rebakeAllStale()
                        Toasts.info(qsTr("Re-baking. Export again when it finishes."))
                    }
                }
                ThemedButton {
                    text: qsTr("Render them live")
                    onClicked: {
                        staleBakesDialog.close()
                        root.startExport("fresh")
                    }
                }
                ThemedButton {
                    text: qsTr("Export as is")
                    onClicked: {
                        staleBakesDialog.close()
                        root.startExport("all")
                    }
                }
                ThemedButton {
                    variant: "ghost"
                    text: qsTr("Cancel")
                    onClicked: staleBakesDialog.close()
                }
            }
        }
    }

    // With Advanced open this content is ~800px tall against a 560px minimum
    // window height, so it has to scroll: unscrolled, the dialog overflowed the
    // window and took the Export/Cancel buttons off-screen with it.
    contentItem: Flickable {
        id: contentFlick
        width: parent ? parent.width : Theme.dialogWidthLg
        implicitHeight: Math.min(exportColumn.height, root.availableContentHeight)
        contentWidth: width
        contentHeight: exportColumn.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // Bumped by ThemedSlider while a handle is dragged, so the dialog
        // doesn't steal the drag.
        property int dragLocks: 0
        interactive: contentHeight > height && dragLocks === 0
        ScrollBar.vertical: AppScrollBar {
            policy: contentFlick.contentHeight > contentFlick.height && !(Theme.touchInput && Theme.compact)
                    ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
        }

        Column {
            id: exportColumn
            spacing: Theme.spacingXl
            width: contentFlick.width

            ExportDialogModeBar { dialog: root }

            Column {
                width: parent.width
                spacing: Theme.spacingSm
                visible: root.timelineChoices.length > 1

                ThemedLabel {
                    text: qsTr("Timeline")
                }

                ThemedComboBox {
                    id: timelineCombo
                    width: parent.width
                    textRole: "name"
                    valueRole: "id"
                    model: root.timelineChoices
                    onActivated: function (index) {
                        root.sequenceId = root.timelineChoices[index].id
                    }
                }
            }

            ExportDialogWorkAreaCheck {
                dialog: root
                enabled: root.exportsOpenTimeline
            }

            ThemedCheckBox {
                width: parent.width
                visible: !root.isGifExport && EditorState.bookmarks.length > 0
                text: qsTr("Embed %n bookmark(s) as chapters", "", EditorState.bookmarks.length)
                checked: root.embedChapters
                tooltip: qsTr("Write timeline bookmarks into the exported file as container chapters")
                onToggled: root.embedChapters = checked
            }

            Column {
                width: parent.width
                spacing: Theme.spacingSm

                Row {
                    width: parent.width
                    spacing: Theme.spacingSm

                    ThemedCheckBox {
                        text: root.currentBatchCount > 0
                              ? qsTr("Batch export segments (%1)").arg(root.currentBatchCount)
                              : qsTr("Batch export segments")
                        checked: root.batchRenderRegions
                        tooltip: qsTr("Export one file per region, chapter, selected clip, or detected scene using the template below")
                        onToggled: root.batchRenderRegions = checked
                    }

                    ThemedButton {
                        visible: EditorState.workAreaActive
                        text: qsTr("+ Region from Work Area")
                        variant: "text"
                        onClicked: EditorState.addRegionFromWorkArea()
                    }
                }

                Column {
                    width: parent.width
                    visible: root.batchRenderRegions
                    spacing: Theme.spacingXs

                    ThemedComboBox {
                        id: batchSourceCombo
                        width: parent.width
                        model: root.batchSources
                        textRole: "name"
                        currentIndex: {
                            for (let i = 0; i < root.batchSources.length; ++i) {
                                if (root.batchSources[i].id === root.batchSourceMode)
                                    return i
                            }
                            return 0
                        }
                        onActivated: (idx) => {
                            if (idx >= 0 && idx < root.batchSources.length) {
                                root.batchSourceMode = root.batchSources[idx].id
                                if (root.batchFilenameTemplate.indexOf("{Region}") >= 0
                                        || root.batchFilenameTemplate.indexOf("{Chapter}") >= 0
                                        || root.batchFilenameTemplate.indexOf("{Clip}") >= 0
                                        || root.batchFilenameTemplate.indexOf("{Scene}") >= 0) {
                                    root.batchFilenameTemplate = "{Project}_" + root.batchSources[idx].token + "_{Index}.{ext}"
                                }
                            }
                        }
                    }

                    ThemedTextField {
                        width: parent.width
                        text: root.batchFilenameTemplate
                        placeholderText: "{Project}_{Chapter}_{Index}.{ext}"
                        onTextEdited: root.batchFilenameTemplate = text
                    }

                    ThemedCheckBox {
                        width: parent.width
                        visible: root.isLosslessExport
                        text: qsTr("Auto-fallback to Smart Render if a segment cannot stream-copy")
                        checked: root.batchLosslessFallback
                        onToggled: root.batchLosslessFallback = checked
                    }

                    Text {
                        width: parent.width
                        readonly property string previewExt: root.isLosslessExport
                            ? ((root.losslessPlan && root.losslessPlan.container) ? root.losslessPlan.container : "mkv")
                            : root.isGifExport ? "gif"
                            : (root.isAudioOnly
                               ? EditorState.exportDefaultSuffix(EditorState.exportPreferredAudioOnlyContainer(root.audioCodecId), true)
                               : EditorState.exportDefaultSuffix(EditorState.exportPreferredContainer(root.videoCodecId, root.audioCodecId), false))
                        readonly property string sampleLabel: EditorState.batchDefaultLabel(root.batchSourceMode) || qsTr("Segment")
                        text: qsTr("Preview: %1").arg(
                            EditorState.previewBatchRegionFilename(
                                root.batchFilenameTemplate,
                                sampleLabel,
                                1,
                                previewExt))
                        color: Theme.c.foregroundMuted !== undefined ? Theme.c.foregroundMuted : "#A0A0AA"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        elide: Text.ElideRight
                    }
                }
            }

            ThemedCheckBox {
                width: parent.width
                visible: root.exportMode === "video" && EditorState.bakes.bakes.length > 0
                enabled: root.exportsMainTimeline
                text: qsTr("Use pre-rendered sections")
                checked: root.useBakes
                tooltip: qsTr("Read pre-rendered ranges instead of compositing them again")
                onToggled: root.useBakes = checked
            }

            Column {
                width: parent.width
                spacing: Theme.spacingXs
                visible: root.videoCodecSmartRenderCapable

                ThemedCheckBox {
                    width: parent.width
                    text: qsTr("Smart Render — copy untouched GOPs without re-encoding")
                    checked: root.smartRender
                    tooltip: qsTr("Stream-copy untouched interior H.264/HEVC GOPs or ProRes segments and re-encode only partial boundary GOPs and modified spans")
                    onToggled: root.smartRender = checked
                }

                Rectangle {
                    width: parent.width
                    visible: root.smartRender
                    radius: Theme.radiusSm
                    color: Theme.bgElevated
                    border.color: (root.smartRenderPlan && root.smartRenderPlan.eligible)
                                      ? Qt.rgba(34 / 255, 197 / 255, 94 / 255, 0.35)
                                      : Theme.borderSubtle
                    border.width: 1
                    implicitHeight: smartRenderCol.implicitHeight + Theme.spacingSm * 2

                    Column {
                        id: smartRenderCol
                        anchors.fill: parent
                        anchors.margins: Theme.spacingSm
                        spacing: Theme.spacingXs

                        readonly property bool eligible: !!(root.smartRenderPlan && root.smartRenderPlan.eligible)
                        readonly property bool isLongGop: !!(root.smartRenderPlan && root.smartRenderPlan.isLongGop)
                        readonly property real copiedPct: eligible
                            ? Math.max(0, Math.min(100, Number(root.smartRenderPlan.copiedPercent || 0)))
                            : 0
                        readonly property real reencPct: Math.max(0, 100 - copiedPct)

                        Rectangle {
                            width: parent.width
                            height: 6
                            radius: 3
                            color: Qt.rgba(245 / 255, 158 / 255, 11 / 255, 0.65)
                            visible: smartRenderCol.eligible

                            Rectangle {
                                height: parent.height
                                width: Math.round(parent.width * smartRenderCol.copiedPct / 100.0)
                                radius: 3
                                color: "#22C55E"
                            }
                        }

                        Label {
                            width: parent.width
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontSizeSm
                            color: smartRenderCol.eligible ? Theme.textPrimary : Theme.textMuted
                            text: smartRenderCol.eligible
                                ? (smartRenderCol.isLongGop
                                   ? qsTr("%1% stream-copied (%2 GOP(s)) · %3% re-encoded (%4 boundary GOP(s))")
                                         .arg(Math.round(smartRenderCol.copiedPct))
                                         .arg(root.smartRenderPlan.copiedGopCount || 0)
                                         .arg(Math.round(smartRenderCol.reencPct))
                                         .arg(root.smartRenderPlan.reencodedBoundaryGopCount || 0)
                                   : qsTr("%1% ProRes pass-through (%2 segment(s)) · %3% rendered")
                                         .arg(Math.round(smartRenderCol.copiedPct))
                                         .arg(root.smartRenderPlan.copiedSegmentCount || 0)
                                         .arg(Math.round(smartRenderCol.reencPct)))
                                : qsTr("No eligible untouched GOPs — full re-encode will be used")
                        }

                        Label {
                            width: parent.width
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.fontSizeXs
                            color: Theme.textSecondary
                            visible: !!(root.smartRenderPlan && root.smartRenderPlan.usesSoftwareBoundaryEncoder)
                            text: (root.smartRenderPlan && root.smartRenderPlan.warnings
                                   && root.smartRenderPlan.warnings.length > 0)
                                      ? root.smartRenderPlan.warnings[0]
                                      : ""
                        }
                    }
                }
            }

            ThemedButton {
                visible: root.exportMode === "audio"
                text: qsTr("Export Multi-Track & Bus WAV Stems…")
                tooltip: qsTr("Render separate stereo WAV stems for every track, sub-bus, and master")
                onClicked: {
                    if (!FileDialogs.supportsDirectoryPicker()) {
                        Toasts.warning(qsTr("Folder picker is unavailable on this platform."))
                        return
                    }
                    var dirUrl = FileDialogs.openDirectory(qsTr("Choose folder for Audio Stems (.wav)"))
                    if (dirUrl != "") {
                        const res = EditorState.exportAudioStems(
                            dirUrl, true, true, true, root.normalizeLoudness, root.targetLufs)
                        if (res && res.ok)
                            Toasts.success(qsTr("Exported %1 WAV stem(s)").arg(res.count || 0))
                        else
                            Toasts.error((res && res.error) ? res.error : qsTr("Stem export failed"))
                    }
                }
            }

            Column {
                width: parent.width
                visible: !root.isGifExport && !root.isLosslessExport
                spacing: Theme.spacingXs

                ThemedCheckBox {
                    text: qsTr("Normalize loudness (EBU R128: %1 LUFS)").arg(Number(root.targetLufs).toFixed(0))
                    checked: root.normalizeLoudness
                    tooltip: qsTr("Measure timeline loudness and auto-level master gain while protecting True Peak at -1.0 dBTP")
                    onToggled: root.normalizeLoudness = checked
                }

                Row {
                    visible: root.normalizeLoudness
                    spacing: Theme.spacingXs

                    Repeater {
                        model: [
                            { lufs: -14.0, label: qsTr("-14 LUFS (Streaming)") },
                            { lufs: -16.0, label: qsTr("-16 LUFS (Podcast)") },
                            { lufs: -23.0, label: qsTr("-23 LUFS (Broadcast)") }
                        ]
                        delegate: ThemedButton {
                            required property var modelData
                            variant: Math.abs(root.targetLufs - modelData.lufs) < 0.2 ? "primary" : "secondary"
                            text: modelData.label
                            onClicked: root.targetLufs = modelData.lufs
                        }
                    }
                }
            }

            ExportDialogVideoSection {
                id: videoSection
                dialog: root
            }

            ExportDialogLosslessSection {
                id: losslessSection
                dialog: root
            }

            ExportDialogGifSection {
                id: gifSection
                dialog: root
            }

            ExportDialogAudioSection {
                id: audioSection
                dialog: root
            }

            Row {
                width: parent.width
                visible: !root.isLosslessExport || EditorState.formatYouTubeChapters().length > 0
                spacing: Theme.spacingMd

                ThemedComboBox {
                    id: deliveryPresetCombo
                    visible: !root.isLosslessExport
                    width: 240
                    implicitHeight: Theme.controlHeightSm
                    readonly property var presets: EditorState.deliveryPresets()
                    model: {
                        var items = [qsTr("Delivery Preset…")]
                        for (var i = 0; i < presets.length; ++i)
                            items.push(presets[i].name)
                        return items
                    }
                    onActivated: {
                        if (currentIndex <= 0)
                            return
                        const p = presets[currentIndex - 1]
                        if (!p)
                            return
                        root.exportMode = p.audioOnly ? "audio" : "video"
                        root.videoCodecId = p.videoCodecId || root.videoCodecId
                        root.audioCodecId = p.audioCodecId || root.audioCodecId
                        root.targetHeight = p.targetHeight !== undefined ? p.targetHeight : 0
                        root.scaleId = root.targetHeight > 0 ? String(root.targetHeight) : "source"
                        root.crf = p.crf !== undefined ? p.crf : root.crf
                        root.rateControl = p.rateControl || "crf"
                        root.audioBitrateKbps = p.audioBitrateKbps || root.audioBitrateKbps
                        root.normalizeLoudness = !!p.normalizeLoudness
                        root.targetLufs = p.targetLufs !== undefined ? p.targetLufs : -14.0
                        root.syncComboIndices()
                    }
                }

                ThemedButton {
                    visible: EditorState.formatYouTubeChapters().length > 0
                    variant: "secondary"
                    text: qsTr("Copy YouTube Chapters")
                    onClicked: EditorState.copyYouTubeChaptersToClipboard()
                }
            }

            Row {
                width: parent.width
                spacing: Theme.spacingMd

                ThemedButton {
                    variant: "secondary"
                    text: qsTr("Queue Single Output…")
                    enabled: !EditorState.renderQueueRunning
                    onClicked: {
                        var container = root.isLosslessExport
                                ? ((root.losslessPlan && root.losslessPlan.container) ? root.losslessPlan.container : "mkv")
                                : root.isGifExport ? "gif"
                                : root.isAudioOnly
                                  ? EditorState.exportPreferredAudioOnlyContainer(root.audioCodecId)
                                  : EditorState.exportPreferredContainer(root.videoCodecId, root.audioCodecId)
                        var filters = EditorState.exportSaveFilters(container, root.isAudioOnly)
                        var suffix = EditorState.exportDefaultSuffix(container, root.isAudioOnly)
                        var url = FileDialogs.saveFile(qsTr("Queue Render Output"), filters,
                                                     EditorState.projectFile.projectName, suffix,
                                                     EditorState.lastExportFolder())
                        if (url != "") {
                            const s = root.buildSettings()
                            s.bakes = root.useBakes ? "all" : "none"
                            EditorState.enqueueRenderJob(EditorState.projectFile.projectName, url, s, "")
                        }
                    }
                }

                ThemedButton {
                    visible: root.batchRenderRegions && root.currentBatchCount > 0
                    variant: "secondary"
                    text: qsTr("Queue Batch (%1)…").arg(root.currentBatchCount)
                    enabled: !EditorState.renderQueueRunning
                    onClicked: {
                        var folder = EditorState.lastExportFolder()
                        var startDir = folder.length > 0
                                ? (folder.startsWith("/") ? "file://" : "file:///") + folder.replace(/\\/g, "/")
                                : ""
                        var dirUrl = FileDialogs.openDirectory(qsTr("Choose folder for Queued Batch"), startDir)
                        if (dirUrl != "") {
                            const s = root.buildSettings()
                            s.bakes = root.useBakes ? "all" : "none"
                            EditorState.enqueueBatch(root.batchSourceMode, dirUrl, root.batchFilenameTemplate, [], s)
                        }
                    }
                }

                ThemedButton {
                    visible: EditorState.renderQueue.length > 0
                    variant: "primary"
                    text: qsTr("Run Queue (%1)").arg(EditorState.renderQueue.length)
                    enabled: !EditorState.renderQueueRunning
                    onClicked: {
                        if (EditorState.startRenderQueue())
                            root.close()
                    }
                }

                ThemedButton {
                    visible: EditorState.renderQueue.length > 0 && !EditorState.renderQueueRunning
                    variant: "ghost"
                    text: qsTr("Clear Queue")
                    onClicked: EditorState.clearRenderQueue()
                }
            }

            Column {
                width: parent.width
                visible: EditorState.renderQueue.length > 0
                spacing: Theme.spacingXs

                Repeater {
                    model: EditorState.renderQueue
                    delegate: Rectangle {
                        required property var modelData
                        width: parent.width
                        height: 28
                        radius: Theme.radiusSm
                        color: Theme.bgElevated
                        border.color: Theme.borderSubtle
                        border.width: 1

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingXs
                            spacing: Theme.spacingSm

                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.max(0, parent.width - statusTxt.width - rmBtn.width - Theme.spacingMd * 2)
                                text: modelData.label + " → " + modelData.outputPath.substring(modelData.outputPath.lastIndexOf("/") + 1)
                                color: Theme.c.themedLabel.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeXs
                                elide: Text.ElideMiddle
                            }

                            Text {
                                id: statusTxt
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.status
                                color: Theme.c.foregroundMuted !== undefined ? Theme.c.foregroundMuted : "#A0A0AA"
                                font.family: Theme.monoFontFamily
                                font.pixelSize: Theme.fontSizeXs
                            }

                            IconButton {
                                id: rmBtn
                                anchors.verticalCenter: parent.verticalCenter
                                glyph: Theme.icons.x
                                variant: "ghost"
                                enabled: modelData.status !== "running"
                                tooltip: qsTr("Remove from queue")
                                onClicked: EditorState.removeRenderJob(modelData.id)
                            }
                        }
                    }
                }
            }

            ExportDialogSizeEstimate {
                width: parent.width
                dialog: root
            }
        }
    }
}
