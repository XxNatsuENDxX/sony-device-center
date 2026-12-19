import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Shapes

ApplicationWindow {
    id: window
    width: 1180
    height: 800
    minimumWidth: 980
    minimumHeight: 620
    visible: true
    title: "Sony Device Center — " + window.effectiveDeviceName
    color: systemTheme.micaActive ? "transparent" : window.bg
    font.family: window.roundedFont

    property real modalBlur: (ldacInfoDialog.visible || pairPromptDialog.visible) ? 0.78 : 0.0
    Behavior on modalBlur { NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }

    footer: Rectangle {
        id: statusFooter
        color: window.surfaceLow
        height: statusText.implicitHeight + 22
        Behavior on color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
        Behavior on height { NumberAnimation { duration: 220; easing.type: Easing.OutQuint } }
        layer.enabled: window.modalBlur > 0.01
        layer.effect: MultiEffect {
            blurEnabled: true
            blur: window.modalBlur
            blurMax: 32
            autoPaddingEnabled: false
        }
        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: window.line
        }
        Text {
            id: statusText
            anchors.fill: parent
            anchors.margins: 11
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: {
                if (nativeLdac.useIntegratedEngine) {
                    return nativeLdac.lastError.length ? window.danger : window.txtDim
                }
                return controller.lastError.length ? window.danger : window.txtDim
            }
            Behavior on color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
            text: {
                if (nativeLdac.useIntegratedEngine) {
                    if (nativeLdac.lastError.length) return nativeLdac.lastError
                    if (controller.connected) return window.tr("footer_connection") + ": " + window.localizeConnectionState(controller.connectionState)
                    if (nativeLdac.connecting || controller.busy) return nativeLdac.stateText.length ? window.localizeEngineState(nativeLdac.stateText) : window.tr("working")
                    return nativeLdac.stateText.length ? window.localizeEngineState(nativeLdac.stateText) : (window.tr("footer_connection") + ": " + window.localizeConnectionState(controller.connectionState))
                }
                return controller.lastError.length ? controller.lastError :
                    controller.busy ? window.tr("working") : window.tr("footer_connection") + ": " + window.localizeConnectionState(controller.connectionState)
            }
        }
    }

    property int navIndex: 0
    readonly property var visibleNavItems: {
        var items = [{ idx: 0, key: "nav_overview", glyph: window.icons.headphones }]
        if (!controller.connected || controller.hasAnc || controller.hasAmbient) {
            items.push({ idx: 1, key: "nav_noise_control", glyph: window.icons.anc })
        }
        if (!controller.connected || controller.hasEqualizer || controller.hasUltMode || controller.hasExtraBass) {
            items.push({ idx: 2, key: "nav_equalizer", glyph: window.icons.sliders })
        }
        if (!controller.connected || controller.hasAnyAudioFeature) {
            items.push({ idx: 3, key: "nav_audio_features", glyph: window.icons.sparkle })
        }
        if (!controller.connected || controller.hasLdac || nativeLdac.winUsbInstalled) {
            items.push({ idx: 4, key: "nav_audio_engine", glyph: window.icons.ldacWave })
        }
        items.push({ idx: 5, key: "nav_device_switcher", glyph: window.icons.swap })
        items.push({ idx: 6, key: "nav_system_tray",     glyph: window.icons.tray })
        items.push({ idx: 7, key: "nav_settings",        glyph: window.icons.settings })
        return items
    }
    readonly property int visibleNavRowIndex: {
        for (var i = 0; i < visibleNavItems.length; ++i) {
            if (visibleNavItems[i].idx === navIndex) return i
        }
        return 0
    }
    function ensureValidNavIndex() {
        for (var i = 0; i < visibleNavItems.length; ++i) {
            if (visibleNavItems[i].idx === navIndex) return
        }
        navIndex = 0
    }
    function batteryTintFor(pct, charging) {
        if (pct < 0) return window.txtFaint
        if (charging || pct >= 50) return window.success
        if (pct > 20) return window.ambientWarm
        return window.danger
    }
    Connections {
        target: controller
        function onCapabilitiesChanged() { window.ensureValidNavIndex() }
        function onStateChanged() { window.ensureValidNavIndex() }
    }
    onNavIndexChanged: {
        if (navIndex === 4) {
            nativeLdac.refreshAdaptersAndAudio()
        } else if (navIndex === 5) {
            controller.refreshDiscoveredDevices()
        }
    }

    function syncWindowVisibility() {
        sonyScanner.setMainWindowVisible(window.visible && window.visibility !== Window.Minimized)
    }

    function inferHeroPathForName(name, fallbackPath) {
        var lower = (name || "").toLowerCase()
        if (lower.indexOf("ult") !== -1) return "resources/devices/ult-wear.png"
        if (lower.indexOf("wf") !== -1 && lower.indexOf("xm6") !== -1) return "resources/devices/wf-1000xm6.png"
        if (lower.indexOf("wf") !== -1 && lower.indexOf("xm5") !== -1) return "resources/devices/wf-1000xm5.png"
        if (lower.indexOf("wf") !== -1 && lower.indexOf("xm4") !== -1) return "resources/devices/wf-1000xm4.png"
        if (lower.indexOf("wf") !== -1 && lower.indexOf("xm3") !== -1) return "resources/devices/wf-1000xm3.png"
        if (lower.indexOf("wf-1000x") !== -1 || lower.indexOf("wf1000x") !== -1) return "resources/devices/wf-1000x.png"
        if (lower.indexOf("c700") !== -1) return "resources/devices/wf-c700n.png"
        if (lower.indexOf("wi") !== -1 && lower.indexOf("xm2") !== -1) return "resources/devices/wi-1000xm2.png"
        if (lower.indexOf("wi-1000x") !== -1 || lower.indexOf("wi1000x") !== -1) return "resources/devices/wi-1000x.png"
        if (lower.indexOf("xm6") !== -1) return "resources/devices/wh-1000xm6.png"
        if (lower.indexOf("xm5") !== -1) return "resources/devices/wh-1000xm5.png"
        if (lower.indexOf("xm4") !== -1) return "resources/devices/wh-1000xm4.png"
        if (lower.indexOf("xm3") !== -1) return "resources/devices/wh-1000xm3.png"
        if (lower.indexOf("xm2") !== -1) return "resources/devices/wh-1000xm2.png"
        if (lower.indexOf("mdr-1000x") !== -1 || lower.indexOf("mdr1000x") !== -1) return "resources/devices/mdr-1000x.png"
        if (lower.indexOf("ch720") !== -1) return "resources/devices/wh-ch720n.png"
        if (lower.indexOf("ch520") !== -1) return "resources/devices/wh-ch520.png"
        if (lower.indexOf("linkbuds") !== -1) return "resources/devices/linkbuds-s.png"
        if (lower.indexOf("xb910") !== -1) return "resources/devices/wh-xb910n.png"
        if (lower.indexOf("xb900") !== -1 || lower.indexOf("xb700") !== -1) return "resources/devices/wh-xb900n.png"
        if (lower.indexOf("xb950") !== -1) return "resources/devices/mdr-xb950bt.png"
        return fallbackPath || "resources/devices/wh-1000xm5.png"
    }

    readonly property var effectiveSavedDevice: {
        if (controller.pairedDevices.length > 0)
            return controller.pairedDevices[0]
        var list = nativeLdac.discoveredDevices
        for (var i = 0; i < list.length; ++i) {
            if (list[i].paired && list[i].address && list[i].address.length > 0)
                return { address: list[i].address, name: list[i].name || "" }
        }
        if (nativeLdac.targetDeviceAddress.length > 0)
            return { address: nativeLdac.targetDeviceAddress, name: controller.deviceName }
        return null
    }

    readonly property string effectiveDeviceName: {
        if (controller.connected && controller.deviceName.length > 0 && controller.deviceName !== "Unknown")
            return controller.deviceName
        if (sonyScanner.hasPendingDevice && sonyScanner.pendingDeviceName.length > 0)
            return sonyScanner.pendingDeviceName
        if (effectiveSavedDevice && effectiveSavedDevice.name && effectiveSavedDevice.name !== "Unknown")
            return effectiveSavedDevice.name
        if (controller.deviceName.length > 0 && controller.deviceName !== "Unknown")
            return controller.deviceName
        return window.tr("default_device_name")
    }

    readonly property string effectiveHeroImagePath: controller.connected
        ? controller.heroImagePath
        : inferHeroPathForName(effectiveDeviceName, controller.heroImagePath)

    readonly property string effectiveCodec: {
        if (nativeLdac.useIntegratedEngine && nativeLdac.streaming && nativeLdac.activeCodecName.length > 0)
            return nativeLdac.activeCodecName
        return (controller.connected && controller.codec.length > 0 && controller.codec !== "Unknown")
            ? controller.codec : ""
    }

    readonly property string resolvedArtworkSource: artworkManager.artworkUrl.length > 0
        ? artworkManager.artworkUrl
        : ("../" + effectiveHeroImagePath)

    function syncArtwork() {
        var addr = controller.connected
            ? controller.deviceAddress
            : (effectiveSavedDevice && effectiveSavedDevice.address ? effectiveSavedDevice.address : "")
        var modelName = (controller.connected && controller.hardwareModelName.length > 0)
            ? controller.hardwareModelName
            : effectiveDeviceName
        var detColor = controller.connected ? controller.deviceColor : "default"
        artworkManager.resolveForDevice(addr, modelName, detColor, effectiveHeroImagePath)
    }

    onEffectiveDeviceNameChanged: syncArtwork()
    onEffectiveHeroImagePathChanged: syncArtwork()

    Connections {
        target: controller
        function onStateChanged() { window.syncArtwork() }
    }

    Component.onCompleted: {
        systemTheme.attachWindow(window)
        syncArtwork()
        syncWindowVisibility()
    }
    onVisibleChanged: syncWindowVisibility()
    onVisibilityChanged: syncWindowVisibility()

    function bringToFront() {
        showNormal()
        raise()
        requestActivate()
    }

    onClosing: function(close) {
        if (trayManager.shouldMinimizeOnClose) {
            close.accepted = false
            window.hide()
        }
    }

    TrayPopup {
        id: trayPopup
        onOpenMainWindow: window.bringToFront()
    }

    Connections {
        target: trayManager
        function onTrayPopupRequested() { trayPopup.toggleAtTray() }
        function onOpenWindowRequested() {
            trayPopup.closeAnimated()
            window.bringToFront()
        }
        function onNotificationClicked() {
            window.bringToFront()
            if (sonyScanner.hasPendingDevice) {
                pairPromptDialog.open()
            } else {
                window.navIndex = 5
            }
        }
    }

    // Reactive i18n helper
    function tr(key) {
        var _ = controller.currentLanguage
        return controller.t(key)
    }

    function localizeEqPreset(rawName) {
        var k = (rawName || "").trim()
        if (k === "Off") return tr("eq_preset_off")
        if (k === "Bass Boost") return tr("eq_preset_bass_boost")
        if (k === "Treble Boost") return tr("eq_preset_treble_boost")
        if (k === "Vocal") return tr("eq_preset_vocal")
        if (k === "Bright") return tr("eq_preset_bright")
        if (k === "Excited") return tr("eq_preset_excited")
        if (k === "Mellow") return tr("eq_preset_mellow")
        if (k === "Relaxed") return tr("eq_preset_relaxed")
        if (k === "Speech") return tr("eq_preset_speech")
        if (k === "Custom") return tr("eq_preset_custom")
        if (k === "Unknown" || k.length === 0) return tr("unknown")
        return rawName
    }

    function localizeConnectionState(rawState) {
        var s = (rawState || "").trim()
        if (s === "Connected") return tr("connected")
        if (s === "Disconnected") return tr("disconnected")
        if (s === "Connecting") return tr("connecting_state")
        if (s === "Reconnecting") return tr("reconnecting_state")
        return s.length > 0 ? s : tr("disconnected")
    }

    function localizeEngineState(rawState) {
        var s = (rawState || "").trim()
        if (s === "Stopped") return tr("engine_status_stopped")
        if (s === "HCI Ready") return tr("engine_status_hci_ready")
        if (s.indexOf("HCI Ready (") === 0) return tr("engine_status_hci_ready") + " " + s.substring(9)
        if (s.indexOf("Scanning Classic") === 0) return tr("engine_status_scanning")
        if (s.indexOf("Scan complete") === 0) return tr("engine_status_scan_complete")
        if (s.indexOf("Starting BTstack") === 0) return tr("engine_status_starting")
        if (s === "No WinUSB Adapter") return tr("engine_status_no_adapter")
        if (s.indexOf("Streaming ") === 0) return tr("engine_status_streaming") + s.substring(9)
        if (s.indexOf("Switching A2DP codec to ") === 0) return tr("engine_status_switching") + " · " + s.substring(24)
        if (s.indexOf("Connecting A2DP") === 0) return tr("engine_status_connecting")
        return s
    }

    // ==========================================================
    // DESIGN TOKENS · Material You (Android 17 Expressive)
    // Driven live by Windows Accent Color + Dark/Light + WinUI Mica
    // ==========================================================
    readonly property color bg:                   systemTheme.bg
    readonly property color surface:              systemTheme.micaActive
                                                    ? Qt.rgba(systemTheme.surface.r, systemTheme.surface.g, systemTheme.surface.b, systemTheme.darkMode ? 0.68 : 0.78)
                                                    : systemTheme.surface
    readonly property color surfaceLow:           systemTheme.micaActive
                                                    ? Qt.rgba(systemTheme.surfaceLow.r, systemTheme.surfaceLow.g, systemTheme.surfaceLow.b, systemTheme.darkMode ? 0.52 : 0.66)
                                                    : systemTheme.surfaceLow
    readonly property color surfaceHi:            systemTheme.micaActive
                                                    ? Qt.rgba(systemTheme.surfaceHi.r, systemTheme.surfaceHi.g, systemTheme.surfaceHi.b, systemTheme.darkMode ? 0.80 : 0.88)
                                                    : systemTheme.surfaceHi
    readonly property color surfaceHighest:       systemTheme.micaActive
                                                    ? Qt.rgba(systemTheme.surfaceHighest.r, systemTheme.surfaceHighest.g, systemTheme.surfaceHighest.b, systemTheme.darkMode ? 0.88 : 0.94)
                                                    : systemTheme.surfaceHighest
    readonly property color surfaceSunk:          systemTheme.micaActive
                                                    ? Qt.rgba(systemTheme.surfaceSunk.r, systemTheme.surfaceSunk.g, systemTheme.surfaceSunk.b, systemTheme.darkMode ? 0.55 : 0.72)
                                                    : systemTheme.surfaceSunk
    readonly property color line:                 systemTheme.outlineVariant
    readonly property color lineHi:               systemTheme.outline

    readonly property color accent:                systemTheme.primary
    readonly property color accentSoft:            systemTheme.primary
    readonly property color primaryInk:            systemTheme.primaryInk
    readonly property color primaryContainer:      systemTheme.primaryContainer
    readonly property color primaryContainerInk:   systemTheme.primaryContainerInk
    readonly property color secondaryContainer:    systemTheme.secondaryContainer
    readonly property color secondaryContainerInk: systemTheme.secondaryContainerInk
    readonly property color tertiary:              systemTheme.tertiary
    readonly property color tertiaryContainer:     systemTheme.tertiaryContainer
    readonly property color tertiaryContainerInk:  systemTheme.tertiaryContainerInk
    readonly property color ambientWarm:           systemTheme.ambientWarm
    readonly property color ancTint:               systemTheme.darkMode ? "#58A6FF" : "#2563EB"
    readonly property color offTint:               systemTheme.darkMode ? "#94A3B8" : "#64748B"
    readonly property color success:               systemTheme.success
    readonly property color danger:                systemTheme.danger

    readonly property color txt:                   systemTheme.surfaceInk
    readonly property color txtDim:                systemTheme.surfaceVariantInk
    readonly property color txtFaint:              systemTheme.txtFaint

    readonly property string roundedFont: {
        var wanted = ["Nunito", "Quicksand", "Fredoka", "Rubik", "Varela Round",
                      "Arial Rounded MT Bold", "Segoe UI Variable Display", "Segoe UI"]
        var installed = Qt.fontFamilies()
        for (var i = 0; i < wanted.length; ++i)
            if (installed.indexOf(wanted[i]) !== -1)
                return wanted[i]
        return "sans-serif"
    }

    // Mono face for the wordmark. Resolved against the installed families
    // rather than set through font.families: that property makes the engine
    // abort loading the component on Qt 6.11, and silently — no error text.
    readonly property string monoFamily: {
        var wanted = ["JetBrains Mono", "JetBrainsMono Nerd Font", "Cascadia Code",
                      "SF Mono", "Consolas", "DejaVu Sans Mono", "Liberation Mono"]
        var installed = Qt.fontFamilies()
        for (var i = 0; i < wanted.length; ++i)
            if (installed.indexOf(wanted[i]) !== -1)
                return wanted[i]
        return "monospace"
    }

    // Motion constants — one place to retune the whole app's feel.
    readonly property int   tFast:  140
    readonly property int   tBase:  200
    readonly property int   tSlow:  340

    // ==========================================================
    // REUSABLE PIECES
    // ==========================================================

    // Stroked SVG glyph. One string may hold several subpaths.
    component Glyph: Item {
        id: glyph
        property string path: ""
        property real size: 18
        property color color: window.txtDim
        property real weight: 1.8
        implicitWidth: size
        implicitHeight: size

        Shape {
            anchors.fill: parent
            antialiasing: true
            ShapePath {
                strokeColor: glyph.color
                // Path.scale scales geometry only — strokeWidth is already in
                // item pixels, so pre-multiplying it just makes icons look faint.
                strokeWidth: glyph.weight
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                scale: Qt.size(glyph.size / 24, glyph.size / 24)
                PathSvg { path: glyph.path }
            }
        }
        Behavior on color { ColorAnimation { duration: window.tFast } }
    }

    // Icon library. Named, not scattered as magic strings.
    readonly property var icons: ({
        headphones:   "M4 17v-4a8 8 0 0 1 16 0v4 M3.5 15h3.2v6H3.5z M17.3 15h3.2v6h-3.2z",
        shield:       "M12 3l7.5 3v6.2c0 4.6-3.2 7.6-7.5 9-4.3-1.4-7.5-4.4-7.5-9V6z",
        anc:          "M12 3l7.5 3v6.2c0 4.6-3.2 7.6-7.5 9-4.3-1.4-7.5-4.4-7.5-9V6z M8.5 12h7 M12 8.5v7",
        ambient:      "M12 12a1.8 1.8 0 1 0 0 .01z M8.2 8.4a5.4 5.4 0 0 0 0 7.2 M15.8 8.4a5.4 5.4 0 0 1 0 7.2 M5 5.4a9.6 9.6 0 0 0 0 13.2 M19 5.4a9.6 9.6 0 0 1 0 13.2",
        ldacWave:     "M3.5 12v-1 M7 15V9 M10.5 19V5 M14 16V8 M17.5 18V6 M21 13v-2",
        mic:          "M12 3.5a3 3 0 0 1 3 3v5.2a3 3 0 0 1-6 0V6.5a3 3 0 0 1 3-3z M5 11a7 7 0 0 0 14 0 M12 18.2V21",
        speakChat:    "M4 5.5a2 2 0 0 1 2-2h12a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H9l-4.5 4v-4H6a2 2 0 0 1-2-2z M8.5 8.5h7 M8.5 11.5h4.5",
        adaptiveVol:  "M4 10v4h4l5 4V6l-5 4H4z M16.5 8.8a4.5 4.5 0 0 1 0 6.4 M19.2 6.2a8 8 0 0 1 0 11.6",
        timerOff:     "M12 20.5a8 8 0 1 0 0-16 8 8 0 0 0 0 16z M12 8.5v4.2l2.8 1.8 M9 2.8h6 M12 2.8v1.7",
        multipoint:   "M3.5 6.5h10v7h-10z M6.5 15.5h4 M15.5 11h5v9h-5z M17.5 17.5h1",
        signalQuality:"M4 19v-3 M8.5 19v-6 M13 19v-9 M17.5 19V6 M20.5 7l-3-2v4",
        wearSensor:   "M12 10.5a3 3 0 1 0 0-6 3 3 0 0 0 0 6z M6 20v-2a6 6 0 0 1 12 0v2 M3.5 13v3.5 M20.5 13v3.5",
        unpair:       "M9.5 14.5l-2 2a3.2 3.2 0 0 1-4.5-4.5l2-2 M14.5 9.5l2-2a3.2 3.2 0 0 1 4.5 4.5l-2 2 M4 4l16 16",
        battery:      "M3 8a2 2 0 0 1 2-2h12a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z M21 10.5v3 M7 9.5v5 M10.5 9.5v5 M14 9.5v5",
        minimizeTray: "M4 5h16a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2z M12 8.5v6 M9 11.5l3 3 3-3",
        sliders:      "M6 21v-6.4 M6 11.2V3 M12 21v-9.6 M12 8V3 M18 21v-4 M18 13.6V3 M3.6 13h4.8 M9.6 10h4.8 M15.6 15h4.8",
        sparkle:      "M11 3l1.7 4.9L17.6 9.6 12.7 11.3 11 16.2 9.3 11.3 4.4 9.6 9.3 7.9z M18 15.4l.75 2.1 2.1.75-2.1.75-.75 2.1-.75-2.1-2.1-.75 2.1-.75z",
        swap:         "M4 8.5h13l-3.4-3.4 M20 15.5H7l3.4 3.4",
        power:        "M12 3.5v8 M6.6 6.6a7.6 7.6 0 1 0 10.8 0",
        bolt:         "M13.2 2.5L4.8 13.4h6.3l-1.3 8.1 8.4-10.9h-6.3z",
        bluetooth:    "M7.5 7.5L16.5 13.4 12 17V3.6l4.5 3.6-9 6",
        chevron:      "M5 9l7 7 7-7",
        settings:     "M12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6z M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z",
        globe:        "M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20z M2 12h20 M12 2a15.3 15.3 0 0 1 4 10 15.3 15.3 0 0 1-4 10 15.3 15.3 0 0 1-4-10 15.3 15.3 0 0 1 4-10z",
        github:       "M9 19c-5 1.5-5-2.5-7-3m14 6v-3.87a3.37 3.37 0 0 0-.94-2.61c3.14-.35 6.44-1.54 6.44-7A5.44 5.44 0 0 0 20 4.77 5.07 5.07 0 0 0 19.91 1S18.73.65 16 2.48a13.38 13.38 0 0 0-7 0C6.27.65 5.09 1 5.09 1A5.07 5.07 0 0 0 5 4.77a5.44 5.44 0 0 0-1.5 3.78c0 5.42 3.3 6.61 6.44 7A3.37 3.37 0 0 0 9 18.13V22",
        heart:        "M20.84 4.61a5.5 5.5 0 0 0-7.78 0L12 5.67l-1.06-1.06a5.5 5.5 0 0 0-7.78 7.78l1.06 1.06L12 21.23l7.78-7.78 1.06-1.06a5.5 5.5 0 0 0 0-7.78z",
        info:         "M12 22a10 10 0 1 0 0-20 10 10 0 0 0 0 20z M12 16v-4 M12 8h.01",
        externalLink: "M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6 M15 3h6v6 M10 14L21 3",
        tray:         "M4 5h16a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2z M2 14h6l2 2h4l2-2h6",
        logFile:      "M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z M14 2v6h6 M8 13h8 M8 17h5"
    })

    // ==========================================================
    // BRAND
    // Geometry is a transcription of assets/mark.svg on its own
    // 24-unit grid, so the in-app mark and the shipped app icon are
    // the same drawing at every size. Edit the SVG and this together.
    // ==========================================================

    // Redesigned Material You Expressive mark: symmetric over-ear headband +
    // rounded earcup capsules + inner cushion highlights + centered acoustic waves.
    component BrandMark: Item {
        id: brandMark
        property real size: 24
        property color color: window.accent
        property color cushionColor: window.primaryContainerInk
        property color waveColor: window.tertiary
        readonly property real u: size / 24
        implicitWidth: size
        implicitHeight: size

        Shape {
            anchors.fill: parent
            antialiasing: true

            ShapePath {
                strokeColor: brandMark.color
                strokeWidth: Math.max(1.2, 2.35 * brandMark.u)
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                scale: Qt.size(brandMark.u, brandMark.u)
                PathSvg { path: "M4.6 13.5 A7.4 7.4 0 0 1 19.4 13.5" }
            }
        }

        // Left earcup + contrasting cushion core
        Rectangle {
            x: 2.6 * brandMark.u
            y: 12.4 * brandMark.u
            width: 4.0 * brandMark.u
            height: 6.4 * brandMark.u
            radius: width * 0.5
            color: brandMark.color
            antialiasing: true

            Rectangle {
                anchors.centerIn: parent
                width: 1.7 * brandMark.u
                height: 3.8 * brandMark.u
                radius: width * 0.5
                color: brandMark.cushionColor
                antialiasing: true
            }
        }

        // Right earcup + contrasting cushion core
        Rectangle {
            x: 17.4 * brandMark.u
            y: 12.4 * brandMark.u
            width: 4.0 * brandMark.u
            height: 6.4 * brandMark.u
            radius: width * 0.5
            color: brandMark.color
            antialiasing: true

            Rectangle {
                anchors.centerIn: parent
                width: 1.7 * brandMark.u
                height: 3.8 * brandMark.u
                radius: width * 0.5
                color: brandMark.cushionColor
                antialiasing: true
            }
        }

        // Centered expressive acoustic wave bars driven by Material You tertiary color
        Rectangle {
            x: 8.85 * brandMark.u
            y: 13.8 * brandMark.u
            width: 1.5 * brandMark.u
            height: 3.2 * brandMark.u
            radius: width * 0.5
            color: brandMark.waveColor
            antialiasing: true
        }
        Rectangle {
            x: 11.25 * brandMark.u
            y: 12.8 * brandMark.u
            width: 1.5 * brandMark.u
            height: 5.2 * brandMark.u
            radius: width * 0.5
            color: brandMark.waveColor
            antialiasing: true
        }
        Rectangle {
            x: 13.65 * brandMark.u
            y: 13.8 * brandMark.u
            width: 1.5 * brandMark.u
            height: 3.2 * brandMark.u
            radius: width * 0.5
            color: brandMark.waveColor
            antialiasing: true
        }

        Behavior on color { ColorAnimation { duration: window.tFast } }
        Behavior on cushionColor { ColorAnimation { duration: window.tFast } }
        Behavior on waveColor { ColorAnimation { duration: window.tFast } }
    }

    // Material You adaptive squircle tile wrapping BrandMark.
    component BrandTile: Rectangle {
        id: brandTile
        radius: width * 0.30
        border.width: Math.max(1, width * 0.032)
        border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? 0.55 : 0.45)
        gradient: Gradient {
            GradientStop { position: 0.0; color: window.primaryContainer }
            GradientStop { position: 1.0; color: window.secondaryContainer }
        }

        BrandMark {
            anchors.centerIn: parent
            size: brandTile.width * 0.74
            color: window.accent
            cushionColor: window.primaryContainerInk
            waveColor: window.tertiary
        }

        // Subtle Material You top sheen.
        Rectangle {
            anchors.fill: parent
            anchors.margins: brandTile.border.width
            radius: Math.max(2, parent.radius - brandTile.border.width)
            gradient: Gradient {
                GradientStop { position: 0.0;  color: Qt.rgba(1, 1, 1, systemTheme.darkMode ? 0.12 : 0.26) }
                GradientStop { position: 0.55; color: Qt.rgba(1, 1, 1, 0.0) }
            }
        }
    }

    // Consistent circular Sony ULT badge used across Overview and Equalizer.
    component UltBadge: Item {
        id: ultBadge
        property real size: 44
        property bool active: false

        implicitWidth: size
        implicitHeight: size
        Layout.preferredWidth: size
        Layout.preferredHeight: size

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: width / 2
            color: "transparent"
            border.width: 2
            border.color: window.tertiary
            opacity: ultBadge.active ? 0.72 : 0.0
            scale: ultBadge.active ? 1.0 : 0.90
            Behavior on opacity { NumberAnimation { duration: window.tBase } }
            Behavior on scale { NumberAnimation { duration: window.tSlow; easing.type: Easing.OutBack } }
        }

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: window.surfaceSunk
            border.width: 1
            border.color: ultBadge.active ? window.tertiary : window.line
            clip: true

            Image {
                anchors.fill: parent
                source: "qrc:/resources/brand/ult-logo.svg"
                sourceSize.width: Math.round(ultBadge.size * 2)
                sourceSize.height: Math.round(ultBadge.size * 2)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
                opacity: ultBadge.active ? 1.0 : 0.80
                Behavior on opacity { NumberAnimation { duration: window.tFast } }
            }
        }
    }

    // Circular Material You ULT mode selector (Off / ULT 1 / ULT 2).
    component UltCircleButton: Button {
        id: ultBtn
        property real diameter: 52
        property string topText: ""
        property string bottomText: ""
        property color tint: window.accent
        property bool active: false

        implicitWidth: diameter
        implicitHeight: diameter
        Layout.preferredWidth: diameter
        Layout.preferredHeight: diameter
        padding: 4
        hoverEnabled: true
        scale: pressed ? 0.91 : (hovered ? 1.07 : 1.0)

        Behavior on scale {
            NumberAnimation { duration: 220; easing.type: Easing.OutBack; easing.overshoot: 2.0 }
        }

        background: Rectangle {
            radius: width / 2
            color: ultBtn.active
                 ? Qt.rgba(ultBtn.tint.r, ultBtn.tint.g, ultBtn.tint.b, systemTheme.darkMode ? 0.36 : 0.24)
                 : (ultBtn.hovered ? window.surfaceHi : window.surfaceHighest)
            border.width: ultBtn.active ? 2.5 : 1.5
            border.color: ultBtn.active ? ultBtn.tint : (ultBtn.hovered ? window.accent : window.lineHi)

            Behavior on color { ColorAnimation { duration: window.tBase } }
            Behavior on border.color { ColorAnimation { duration: window.tBase } }

            Rectangle {
                anchors.fill: parent
                anchors.margins: -4
                radius: width / 2
                color: "transparent"
                border.width: 1.5
                border.color: ultBtn.tint
                opacity: ultBtn.active ? 0.45 : 0.0
                scale: ultBtn.active ? 1.0 : 0.90
                Behavior on opacity { NumberAnimation { duration: window.tSlow } }
                Behavior on scale { NumberAnimation { duration: window.tSlow; easing.type: Easing.OutBack } }
            }
        }

        contentItem: Item {
            ColumnLayout {
                anchors.centerIn: parent
                width: ultBtn.diameter - 10
                spacing: ultBtn.bottomText.length > 0 ? -2 : 0

                Text {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: ultBtn.diameter - 10
                    textFormat: Text.PlainText
                    text: ultBtn.topText.length > 0 ? ultBtn.topText : ultBtn.text
                    color: window.txt
                    font.pixelSize: ultBtn.bottomText.length > 0 ? 9 : 11
                    minimumPixelSize: 8
                    fontSizeMode: ultBtn.bottomText.length > 0 ? Text.FixedSize : Text.HorizontalFit
                    font.weight: Font.Bold
                    font.letterSpacing: ultBtn.bottomText.length > 0 ? 0.8 : 0.0
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    Behavior on color { ColorAnimation { duration: window.tFast } }
                }

                Text {
                    visible: ultBtn.bottomText.length > 0
                    Layout.alignment: Qt.AlignHCenter
                    textFormat: Text.PlainText
                    text: ultBtn.bottomText
                    color: ultBtn.active ? ultBtn.tint : window.txt
                    font.pixelSize: 15
                    font.weight: Font.Bold
                    horizontalAlignment: Text.AlignHCenter
                    Behavior on color { ColorAnimation { duration: window.tFast } }
                }
            }
        }
    }

    // Sony-inspired DSEE acoustic badge used in Overview header, Audio Features, and Tray.
    component DseeBadge: Rectangle {
        id: dseeBadge
        property bool active: true
        property bool compact: false
        property string dseeType: "DSEE"
        readonly property string suffixText: {
            var s = (dseeType || "").toUpperCase().trim()
            if (s === "DSEE EXTREME") return "EXTREME"
            if (s === "DSEE HX") return "HX"
            if (s === "DSEE ULTIMATE") return "ULT"
            return ""
        }
        implicitWidth: compact ? (suffixText.length > 0 ? 78 : 44) : 44
        implicitHeight: compact ? 20 : 24
        radius: 5
        color: active
            ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? 0.24 : 0.16)
            : window.surfaceSunk
        border.width: 1
        border.color: active
            ? Qt.rgba(window.accentSoft.r, window.accentSoft.g, window.accentSoft.b, 0.72)
            : window.line

        Row {
            anchors.centerIn: parent
            spacing: 4
            Item {
                anchors.verticalCenter: parent.verticalCenter
                width: dseeText.implicitWidth
                height: dseeBadge.compact ? 14 : 16
                Text {
                    id: dseeText
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: -1
                    textFormat: Text.PlainText
                    verticalAlignment: Text.AlignVCenter
                    text: "DSEE"
                    color: dseeBadge.active ? window.accentSoft : window.txtFaint
                    font.family: "Arial Black"
                    font.pixelSize: dseeBadge.compact ? 9 : 10
                    font.weight: Font.Black
                    font.letterSpacing: 0.8
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    width: dseeText.implicitWidth
                    height: 1.5
                    radius: 0.75
                    color: dseeBadge.active ? window.accent : window.txtFaint
                    opacity: dseeBadge.active ? 0.9 : 0.4
                }
            }
            Text {
                visible: dseeBadge.compact && dseeBadge.suffixText.length > 0
                anchors.verticalCenter: parent.verticalCenter
                verticalAlignment: Text.AlignVCenter
                textFormat: Text.PlainText
                text: dseeBadge.suffixText
                color: dseeBadge.active ? window.txt : window.txtFaint
                font.pixelSize: 7
                font.weight: Font.Bold
                font.letterSpacing: 0.3
            }
        }
    }

    // Material You elevated tonal card — clean surface without heavy dark gradients.
    component Card: Rectangle {
        id: card
        property bool active: false
        property bool hovered: false
        radius: 26
        border.width: 1
        border.color: active ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? 0.58 : 0.50)
                    : hovered ? window.lineHi : window.line
        color: active ? window.surfaceHi : (hovered ? window.surfaceHi : window.surface)
        Behavior on color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
        Behavior on border.color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
        Behavior on opacity { NumberAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
    }

    // Soft radial bloom. Atmosphere only — never carries information.
    component Bloom: Shape {
        id: bloom
        property color tint: window.accent
        property real strength: 0.22
        Behavior on tint { ColorAnimation { duration: window.tSlow; easing.type: Easing.OutCubic } }
        Behavior on strength { NumberAnimation { duration: window.tSlow; easing.type: Easing.OutCubic } }
        antialiasing: true
        ShapePath {
            strokeWidth: -1
            fillGradient: RadialGradient {
                centerX: bloom.width / 2
                centerY: bloom.height / 2
                centerRadius: bloom.width / 2
                focalX: centerX
                focalY: centerY
                GradientStop { position: 0.0; color: Qt.rgba(bloom.tint.r, bloom.tint.g, bloom.tint.b, bloom.strength) }
                GradientStop { position: 0.55; color: Qt.rgba(bloom.tint.r, bloom.tint.g, bloom.tint.b, bloom.strength * 0.35) }
                GradientStop { position: 1.0; color: Qt.rgba(bloom.tint.r, bloom.tint.g, bloom.tint.b, 0.0) }
            }
            startX: 0; startY: 0
            PathLine { x: bloom.width; y: 0 }
            PathLine { x: bloom.width; y: bloom.height }
            PathLine { x: 0; y: bloom.height }
        }
    }

    // Small uppercase label. Letter-spacing is what makes it read as deliberate.
    component Eyebrow: Text {
        textFormat: Text.PlainText
        color: window.txtFaint
        font.pixelSize: 10
        font.bold: true
        font.letterSpacing: 1.4
        font.capitalization: Font.AllUppercase
    }

    // The pill button. Press physics live here so every button feels identical.
    component PillButton: Button {
        id: pill
        property color tint: window.accent
        property bool active: false
        property bool prominent: false
        property string glyphPath: ""
        property bool compact: false
        property real fixedWidth: 0

        implicitHeight: compact ? 40 : 48
        // Padding is declared, not inherited, so implicitWidth can be derived
        // from it. Otherwise the control sizes contentItem to availableWidth,
        // the row is wider than it needs, and the slack lands on the right.
        topPadding: 0
        bottomPadding: 0
        leftPadding: compact ? 16 : 20
        rightPadding: leftPadding
        implicitWidth: fixedWidth > 0 ? fixedWidth : (pillRow.implicitWidth + leftPadding + rightPadding)
        hoverEnabled: true
        scale: pressed ? 0.955 : (hovered ? 1.035 : 1.0)

        Behavior on scale {
            NumberAnimation { duration: 220; easing.type: Easing.OutQuint }
        }

        background: Rectangle {
            radius: pill.pressed ? height * 0.34 : height / 2
            color: pill.prominent ? (pill.hovered ? Qt.lighter(pill.tint, 1.12) : pill.tint)
                 : pill.active ? Qt.rgba(pill.tint.r, pill.tint.g, pill.tint.b, systemTheme.darkMode ? 0.36 : 0.24)
                 : pill.hovered ? window.surfaceHi : window.surfaceHighest
            border.width: pill.prominent ? 0 : (pill.active ? 2 : 1.5)
            border.color: pill.prominent ? "transparent"
                        : pill.active ? pill.tint
                        : pill.hovered ? window.accent : window.lineHi

            Behavior on radius { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
            Behavior on color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
            Behavior on border.color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }

            // Halo ring — the difference between "on" and "on, and you felt it".
            Rectangle {
                anchors.fill: parent
                anchors.margins: -4
                radius: parent.radius + 4
                color: "transparent"
                border.width: 1.5
                border.color: pill.tint
                opacity: (pill.active || pill.prominent) ? 0.42 : 0
                scale: (pill.active || pill.prominent) ? 1.0 : 0.94
                Behavior on opacity { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 280; easing.type: Easing.OutQuint } }
            }
        }

        contentItem: RowLayout {
            id: pillRow
            // The glyph box is 24 units wide but most paths don't fill it, so
            // the optical gap is always a few px wider than this number.
            spacing: pill.compact ? 7 : 8
            Glyph {
                visible: pill.glyphPath !== ""
                path: pill.glyphPath
                size: pill.compact ? 17 : 20
                weight: 2.0
                color: pill.prominent ? window.primaryInk
                     : (pill.active ? pill.tint : window.txt)
            }
            Text {
                Layout.fillWidth: pill.fixedWidth > 0
                textFormat: Text.PlainText
                text: pill.text
                color: pill.prominent ? window.primaryInk : window.txt
                font.pixelSize: pill.compact ? 12 : 13
                font.weight: (pill.active || pill.prominent) ? Font.Bold : Font.DemiBold
                wrapMode: pill.fixedWidth > 0 ? Text.WordWrap : Text.NoWrap
                maximumLineCount: 2
                horizontalAlignment: Text.AlignHCenter
                elide: pill.fixedWidth > 0 ? Text.ElideRight : Text.ElideNone
                Behavior on color { ColorAnimation { duration: window.tFast } }
            }
        }
    }

    // Material 3 Expressive switch with expanding circular thumb.
    component NeoSwitch: Switch {
        id: sw
        property bool confirmedChecked: false
        checked: confirmedChecked
        onConfirmedCheckedChanged: sw.checked = Qt.binding(function() { return sw.confirmedChecked })
        Connections {
            target: controller
            function onStateChanged() { sw.checked = Qt.binding(function() { return sw.confirmedChecked }) }
        }
        Connections {
            target: nativeLdac
            function onStateChanged() { sw.checked = Qt.binding(function() { return sw.confirmedChecked }) }
        }
        implicitWidth: 52
        implicitHeight: 32
        hoverEnabled: true

        indicator: Rectangle {
            implicitWidth: 52
            implicitHeight: 32
            radius: height / 2
            color: sw.checked ? window.accent : window.surfaceSunk
            border.width: 2
            border.color: sw.checked ? window.accent : (sw.hovered ? window.lineHi : window.line)
            Behavior on color { ColorAnimation { duration: window.tBase } }
            Behavior on border.color { ColorAnimation { duration: window.tBase } }

            Rectangle {
                readonly property real thumbSize: sw.pressed ? 26 : (sw.checked ? 24 : 16)
                width: thumbSize
                height: thumbSize
                radius: width / 2
                anchors.verticalCenter: parent.verticalCenter
                x: sw.checked ? (parent.width - width - 4) : 6
                color: sw.checked ? window.primaryInk : window.txtDim
                Behavior on width { NumberAnimation { duration: 200; easing.type: Easing.OutBack } }
                Behavior on x { NumberAnimation { duration: 240; easing.type: Easing.OutBack; easing.overshoot: 1.4 } }
                Behavior on color { ColorAnimation { duration: window.tBase } }
            }
        }
        contentItem: Item {}
    }

    // Material 3 Expressive horizontal slider with thick rounded track and pill handle.
    // Smoothly drags while held and commits the value only when released.
    component NeoSlider: Slider {
        id: sl
        property real confirmedValue: 0
        property bool _dirty: false
        signal committed(real committedValue)
        snapMode: stepSize > 0 ? Slider.SnapAlways : Slider.NoSnap
        value: confirmedValue
        onConfirmedValueChanged: {
            if (!sl.pressed) {
                sl._dirty = false
                sl.value = Qt.binding(function() { return sl.confirmedValue })
            }
        }
        Connections {
            target: controller
            function onStateChanged() {
                if (!sl.pressed) {
                    sl._dirty = false
                    sl.value = Qt.binding(function() { return sl.confirmedValue })
                }
            }
        }
        onMoved: {
            _dirty = true
            if (!pressed) {
                _dirty = false
                committed(value)
            }
        }
        onPressedChanged: {
            if (!pressed && _dirty) {
                _dirty = false
                committed(value)
            }
        }
        implicitHeight: 32
        hoverEnabled: true

        background: Rectangle {
            x: sl.leftPadding
            y: sl.topPadding + sl.availableHeight / 2 - height / 2
            width: sl.availableWidth
            height: 12
            radius: 6
            color: window.surfaceSunk
            border.width: 1
            border.color: window.line

            Rectangle {
                width: Math.max(height, sl.visualPosition * parent.width)
                height: parent.height
                radius: 6
                Behavior on width {
                    enabled: !sl.pressed
                    NumberAnimation { duration: 240; easing.type: Easing.OutQuint }
                }
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: window.accent }
                    GradientStop { position: 1.0; color: window.tertiary }
                }
            }
        }

        handle: Rectangle {
            x: sl.leftPadding + sl.visualPosition * (sl.availableWidth - width)
            y: sl.topPadding + sl.availableHeight / 2 - height / 2
            width: sl.pressed ? 10 : 8
            height: 26
            radius: width / 2
            color: window.accent
            border.width: 2
            border.color: window.primaryInk
            scale: sl.pressed ? 1.10 : (sl.hovered ? 1.05 : 1.0)
            Behavior on x {
                enabled: !sl.pressed
                NumberAnimation { duration: 240; easing.type: Easing.OutQuint }
            }
            Behavior on width { NumberAnimation { duration: window.tFast } }
            Behavior on scale {
                NumberAnimation { duration: 180; easing.type: Easing.OutBack; easing.overshoot: 2.2 }
            }
        }
    }

    // Material 3 Expressive vertical EQ band slider. Fills outward from the zero line.
    // Smoothly drags while held and commits the value only when released.
    component BandSlider: ColumnLayout {
        id: band
        property string label: ""
        property real value: 0
        property real from: -10
        property real to: 10
        property real stepSize: 1
        property bool signedValues: true
        readonly property real zeroPosition: (0 - from) / (to - from)
        readonly property real displayValue: vs.pressed ? vs.value : value
        signal moved(real v)
        signal committed(real v)

        onValueChanged: {
            if (!vs.pressed) {
                vs._dirty = false
                vs.value = Qt.binding(function() { return band.value })
            }
        }

        spacing: 10

        Text {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            Layout.minimumWidth: 28
            horizontalAlignment: Text.AlignHCenter
            text: (band.signedValues && Math.round(band.displayValue) > 0 ? "+" : "") + Math.round(band.displayValue)
            color: Math.round(band.displayValue) === 0 ? window.txtFaint : window.accentSoft
            font.pixelSize: 12
            font.weight: Font.DemiBold
            Behavior on color { ColorAnimation { duration: window.tFast } }
        }

        Slider {
            id: vs
            property bool _dirty: false
            Layout.alignment: Qt.AlignHCenter
            Layout.fillHeight: true
            orientation: Qt.Vertical
            from: band.from
            to: band.to
            stepSize: band.stepSize
            snapMode: stepSize > 0 ? Slider.SnapAlways : Slider.NoSnap
            value: band.value
            Connections {
                target: controller
                function onStateChanged() {
                    if (!vs.pressed) {
                        vs._dirty = false
                        vs.value = Qt.binding(function() { return band.value })
                    }
                }
            }
            implicitWidth: 36
            hoverEnabled: true
            onMoved: {
                band.moved(value)
                _dirty = true
                if (!pressed) {
                    _dirty = false
                    band.committed(value)
                }
            }
            onPressedChanged: {
                if (!pressed && _dirty) {
                    _dirty = false
                    band.committed(value)
                }
            }

            background: Rectangle {
                x: vs.leftPadding + vs.availableWidth / 2 - width / 2
                y: vs.topPadding
                width: 10
                height: vs.availableHeight
                radius: 5
                color: window.surfaceSunk
                border.width: 1
                border.color: window.line

                // The zero line. Small detail, big legibility win.
                Rectangle {
                    width: 18
                    height: 1.5
                    radius: 1
                    x: -4
                    y: parent.height * (1 - band.zeroPosition)
                    color: window.lineHi
                }

                Rectangle {
                    readonly property real p: 1 - vs.visualPosition
                    width: parent.width
                    y: parent.height * (1 - Math.max(band.zeroPosition, p))
                    height: parent.height * Math.abs(p - band.zeroPosition)
                    radius: 5
                    Behavior on y {
                        enabled: !vs.pressed
                        NumberAnimation { duration: 280; easing.type: Easing.OutQuint }
                    }
                    Behavior on height {
                        enabled: !vs.pressed
                        NumberAnimation { duration: 280; easing.type: Easing.OutQuint }
                    }
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: window.tertiary }
                        GradientStop { position: 1.0; color: window.accent }
                    }
                }
            }

            handle: Rectangle {
                x: vs.leftPadding + vs.availableWidth / 2 - width / 2
                y: vs.topPadding + vs.visualPosition * (vs.availableHeight - height)
                width: 24
                height: vs.pressed ? 10 : 8
                radius: height / 2
                color: window.accent
                border.width: 2
                border.color: window.primaryInk
                scale: vs.pressed ? 1.12 : (vs.hovered ? 1.05 : 1.0)
                Behavior on y {
                    enabled: !vs.pressed
                    NumberAnimation { duration: 280; easing.type: Easing.OutQuint }
                }
                Behavior on height { NumberAnimation { duration: window.tFast } }
                Behavior on scale {
                    NumberAnimation { duration: 180; easing.type: Easing.OutBack; easing.overshoot: 2.2 }
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            text: band.label
            color: window.txtFaint
            font.pixelSize: 10
            font.letterSpacing: 0.6
        }
    }

    // Every view enters the same way. Consistency is the whole point.
    component ViewPage: Item {
        id: page
        default property alias pageData: inner.data

        Item {
            id: inner
            width: parent.width
            height: parent.height
            opacity: 0
        }

        ParallelAnimation {
            id: entrance
            NumberAnimation { target: inner; property: "opacity"; from: 0; to: 1; duration: 200; easing.type: Easing.OutCubic }
            NumberAnimation { target: inner; property: "y"; from: 8; to: 0; duration: 260; easing.type: Easing.OutQuint }
        }

        onVisibleChanged: if (visible) entrance.restart()
        Component.onCompleted: if (visible) entrance.restart()
    }

    // ==========================================================
    // ATMOSPHERE
    // ==========================================================
    Bloom {
        width: 760; height: 760
        x: 140; y: -360
        tint: window.accent
        strength: systemTheme.micaActive ? 0.06 : 0.14
    }
    Bloom {
        width: 640; height: 640
        x: window.width - 380
        y: window.height - 340
        tint: window.tertiary
        strength: systemTheme.micaActive ? 0.05 : 0.11
    }

    // ==========================================================
    // EXTENDED TITLE BAR OVERLAY (Windows 11 ExtendTitleBar)
    // ==========================================================
    Item {
        id: customTitleBar
        visible: systemTheme.extendedTitleBar
        z: 30
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: systemTheme.titleBarHeight
        layer.enabled: window.modalBlur > 0.01
        layer.effect: MultiEffect {
            blurEnabled: true
            blur: window.modalBlur
            blurMax: 32
            autoPaddingEnabled: false
        }

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // Sidebar-aligned title lockup
            Item {
                Layout.preferredWidth: 262
                Layout.fillHeight: true

                RowLayout {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: 18
                    spacing: 9

                    BrandTile {
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                    }

                    Text {
                        textFormat: Text.PlainText
                        text: "Sony Device Center"
                        color: window.txt
                        font.pixelSize: 12
                        font.weight: Font.Bold
                        font.letterSpacing: 0.2
                    }
                }
            }

            // Draggable empty center (Windows handles HTCAPTION drag/double-click/snap)
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
            }

            // WinUI Caption Buttons (Minimize / Maximize-Restore / Close)
            RowLayout {
                Layout.preferredWidth: 146
                Layout.fillHeight: true
                Layout.rightMargin: 6
                spacing: 4

                Button {
                    id: minCaptionBtn
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 28
                    hoverEnabled: true
                    scale: pressed ? 0.90 : (hovered ? 1.06 : 1.0)
                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
                    onClicked: window.showMinimized()
                    background: Rectangle {
                        radius: 14
                        color: minCaptionBtn.pressed ? window.surfaceHighest
                             : (minCaptionBtn.hovered ? window.surfaceHi : "transparent")
                        Behavior on color { ColorAnimation { duration: window.tFast } }
                    }
                    contentItem: Item {
                        Rectangle {
                            anchors.centerIn: parent
                            width: 12
                            height: 2
                            radius: 1
                            color: window.txt
                        }
                    }
                }

                Button {
                    id: maxCaptionBtn
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 28
                    hoverEnabled: true
                    scale: pressed ? 0.90 : (hovered ? 1.06 : 1.0)
                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
                    onClicked: {
                        if (window.visibility === Window.Maximized) {
                            window.showNormal()
                        } else {
                            window.showMaximized()
                        }
                    }
                    background: Rectangle {
                        radius: 14
                        color: maxCaptionBtn.pressed ? window.surfaceHighest
                             : (maxCaptionBtn.hovered ? window.surfaceHi : "transparent")
                        Behavior on color { ColorAnimation { duration: window.tFast } }
                    }
                    contentItem: Item {
                        Rectangle {
                            visible: window.visibility !== Window.Maximized
                            anchors.centerIn: parent
                            width: 10
                            height: 10
                            radius: 2
                            color: "transparent"
                            border.width: 1.5
                            border.color: window.txt
                        }
                        Item {
                            visible: window.visibility === Window.Maximized
                            anchors.centerIn: parent
                            width: 11
                            height: 11
                            Rectangle {
                                x: 3; y: 0
                                width: 8; height: 8; radius: 1.5
                                color: "transparent"
                                border.width: 1.4
                                border.color: window.txt
                            }
                            Rectangle {
                                x: 0; y: 3
                                width: 8; height: 8; radius: 1.5
                                color: window.surfaceLow
                                border.width: 1.4
                                border.color: window.txt
                            }
                        }
                    }
                }

                Button {
                    id: closeCaptionBtn
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 28
                    hoverEnabled: true
                    scale: pressed ? 0.90 : (hovered ? 1.06 : 1.0)
                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
                    onClicked: window.close()
                    background: Rectangle {
                        radius: 14
                        color: closeCaptionBtn.pressed ? "#C42B1C"
                             : (closeCaptionBtn.hovered ? "#E81123" : "transparent")
                        Behavior on color { ColorAnimation { duration: window.tFast } }
                    }
                    contentItem: Item {
                        Canvas {
                            anchors.centerIn: parent
                            width: 10
                            height: 10
                            property color glyphColor: (closeCaptionBtn.hovered || closeCaptionBtn.pressed) ? "#FFFFFF" : window.txt
                            Behavior on glyphColor { ColorAnimation { duration: window.tFast; easing.type: Easing.OutCubic } }
                            onGlyphColorChanged: requestPaint()
                            onPaint: {
                                var ctx = getContext("2d")
                                ctx.reset()
                                ctx.strokeStyle = Qt.rgba(glyphColor.r, glyphColor.g, glyphColor.b, 1.0)
                                ctx.lineWidth = 1.6
                                ctx.lineCap = "round"
                                ctx.beginPath()
                                ctx.moveTo(1, 1)
                                ctx.lineTo(9, 9)
                                ctx.moveTo(9, 1)
                                ctx.lineTo(1, 9)
                                ctx.stroke()
                            }
                        }
                    }
                }
            }
        }
    }

    // ==========================================================
    // SHELL
    // ==========================================================
    RowLayout {
        id: shellRoot
        anchors.fill: parent
        spacing: 0
        layer.enabled: window.modalBlur > 0.01
        layer.effect: MultiEffect {
            blurEnabled: true
            blur: window.modalBlur
            blurMax: 32
            autoPaddingEnabled: false
        }

        // ------------------------------------------------------
        // SIDEBAR
        // ------------------------------------------------------
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 262
            color: window.surfaceLow

            Rectangle {
                anchors.right: parent.right
                width: 1
                height: parent.height
                color: window.line
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 20
                anchors.bottomMargin: 16
                anchors.topMargin: systemTheme.extendedTitleBar ? (systemTheme.titleBarHeight + 6) : 18
                spacing: 16

                // Brand. Two lines, set to the height of the mark — the same
                // lockup the site and the brand assets use.
                RowLayout {
                    spacing: 12
                    BrandTile {
                        Layout.preferredWidth: 40
                        Layout.preferredHeight: 40
                    }
                    ColumnLayout {
                        spacing: 2
                        Text {
                            textFormat: Text.PlainText
                            text: "DEVICE"
                            color: window.txtDim
                            font.family: window.monoFamily
                            font.pixelSize: 12
                            font.letterSpacing: 1.7
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: "Center"
                            color: window.accentSoft
                            font.pixelSize: 17
                            font.weight: Font.DemiBold
                            font.letterSpacing: -0.3
                        }
                    }
                }

                // Dynamic device badge: compact name + status on Overview; expands smoothly with
                // circular headphone avatar and battery progress bar on all other tabs.
                Card {
                    id: sidebarDeviceCard
                    readonly property bool showMiniDetails: window.navIndex !== 0
                    readonly property real clampedBattery: (controller.connected && controller.batteryLevel >= 0)
                        ? Math.max(0, Math.min(100, controller.batteryLevel))
                        : 0
                    readonly property color batteryTint: !controller.connected
                        ? window.txtFaint
                        : ((controller.isCharging || clampedBattery >= 50)
                            ? window.success
                            : (clampedBattery > 20 ? window.ambientWarm : window.danger))

                    Layout.fillWidth: true
                    Layout.preferredHeight: showMiniDetails ? 88 : 62
                    active: controller.connected

                    Behavior on Layout.preferredHeight {
                        NumberAnimation { duration: 300; easing.type: Easing.OutQuint }
                    }

                    Item {
                        anchors.fill: parent
                        clip: true

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            anchors.topMargin: 10
                            anchors.bottomMargin: 10
                            spacing: sidebarDeviceCard.showMiniDetails ? 12 : 0

                            Behavior on spacing {
                                NumberAnimation { duration: 300; easing.type: Easing.OutQuint }
                            }

                            Item {
                                Layout.preferredWidth: sidebarDeviceCard.showMiniDetails ? 48 : 0
                                Layout.preferredHeight: 48
                                Layout.alignment: Qt.AlignVCenter
                                opacity: sidebarDeviceCard.showMiniDetails ? 1.0 : 0.0
                                scale: sidebarDeviceCard.showMiniDetails ? 1.0 : 0.65
                                clip: true

                                Behavior on Layout.preferredWidth {
                                    NumberAnimation { duration: 300; easing.type: Easing.OutQuint }
                                }
                                Behavior on opacity {
                                    NumberAnimation { duration: 240; easing.type: Easing.OutCubic }
                                }
                                Behavior on scale {
                                    NumberAnimation { duration: 300; easing.type: Easing.OutQuint }
                                }

                                Rectangle {
                                    width: 48
                                    height: 48
                                    radius: 24
                                    anchors.centerIn: parent
                                    color: systemTheme.heroStageFill
                                    border.width: 1.5
                                    border.color: controller.connected
                                        ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.55)
                                        : systemTheme.heroStageBorder
                                    clip: true

                                    Behavior on border.color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }

                                    Image {
                                        anchors.fill: parent
                                        anchors.margins: 4
                                        source: window.resolvedArtworkSource
                                        sourceSize.width: 96
                                        sourceSize.height: 96
                                        cache: false
                                        fillMode: Image.PreserveAspectFit
                                        smooth: true
                                        mipmap: true
                                        opacity: controller.connected ? 1.0 : 0.72
                                        Behavior on opacity { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                spacing: 3

                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    text: window.effectiveDeviceName
                                    color: window.txt
                                    font.pixelSize: 13
                                    font.weight: Font.Bold
                                    elide: Text.ElideRight
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    Rectangle {
                                        Layout.preferredWidth: 6
                                        Layout.preferredHeight: 6
                                        radius: 3
                                        color: controller.connected ? window.success : window.danger

                                        SequentialAnimation on opacity {
                                            running: controller.connected
                                            loops: Animation.Infinite
                                            NumberAnimation { to: 0.3; duration: 1100; easing.type: Easing.InOutQuad }
                                            NumberAnimation { to: 1.0; duration: 1100; easing.type: Easing.InOutQuad }
                                        }
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: controller.connected ? window.tr("connected") : window.tr("disconnected")
                                        color: controller.connected ? window.txtDim : window.txtFaint
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }

                                    Rectangle {
                                        visible: window.effectiveCodec.length > 0
                                        Layout.maximumWidth: 96
                                        implicitWidth: sidebarCodecTxt.implicitWidth + 10
                                        implicitHeight: 17
                                        radius: 6
                                        color: window.effectiveCodec === "LDAC"
                                            ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.16)
                                            : window.surfaceSunk
                                        border.width: 1
                                        border.color: window.effectiveCodec === "LDAC" ? window.success : window.line

                                        Text {
                                            id: sidebarCodecTxt
                                            anchors.centerIn: parent
                                            width: Math.min(implicitWidth, parent.width - 8)
                                            textFormat: Text.PlainText
                                            text: window.effectiveCodec + ((controller.connected && controller.dseeActive) ? " · DSEE" : "")
                                            color: window.effectiveCodec === "LDAC" ? window.success : window.txtDim
                                            font.pixelSize: 9
                                            font.weight: Font.Bold
                                            elide: Text.ElideRight
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                    }
                                }

                                Item {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: sidebarDeviceCard.showMiniDetails ? 18 : 0
                                    Layout.topMargin: sidebarDeviceCard.showMiniDetails ? 4 : 0
                                    opacity: sidebarDeviceCard.showMiniDetails ? 1.0 : 0.0
                                    clip: true

                                    Behavior on Layout.preferredHeight {
                                        NumberAnimation { duration: 300; easing.type: Easing.OutQuint }
                                    }
                                    Behavior on Layout.topMargin {
                                        NumberAnimation { duration: 300; easing.type: Easing.OutQuint }
                                    }
                                    Behavior on opacity {
                                        NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
                                    }

                                    RowLayout {
                                        anchors.fill: parent
                                        spacing: 7

                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 6
                                            Layout.alignment: Qt.AlignVCenter
                                            radius: 3
                                            color: window.surfaceSunk
                                            border.width: 1
                                            border.color: window.line
                                            clip: true

                                            Rectangle {
                                                anchors.left: parent.left
                                                anchors.leftMargin: 1
                                                anchors.verticalCenter: parent.verticalCenter
                                                height: parent.height - 2
                                                radius: height / 2
                                                width: Math.max(0, (parent.width - 2) * (sidebarDeviceCard.clampedBattery / 100.0))
                                                color: sidebarDeviceCard.batteryTint

                                                Behavior on width {
                                                    NumberAnimation { duration: 420; easing.type: Easing.OutQuint }
                                                }
                                                Behavior on color {
                                                    ColorAnimation { duration: 240; easing.type: Easing.OutCubic }
                                                }
                                            }
                                        }

                                        Glyph {
                                            visible: controller.connected && controller.isCharging
                                            Layout.alignment: Qt.AlignVCenter
                                            path: window.icons.bolt
                                            size: 11
                                            color: window.success
                                            weight: 2.0
                                        }

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.alignment: Qt.AlignVCenter
                                            Layout.maximumWidth: 112
                                            elide: Text.ElideRight
                                            text: {
                                                if (!controller.connected) return "—"
                                                if (controller.isTwsBattery) {
                                                    var s = (controller.batteryLeft >= 0 ? (window.tr("batt_left_short") + " " + controller.batteryLeft + "%") : (window.tr("batt_left_short") + " —"))
                                                          + " · "
                                                          + (controller.batteryRight >= 0 ? (window.tr("batt_right_short") + " " + controller.batteryRight + "%") : (window.tr("batt_right_short") + " —"))
                                                    if (controller.effectiveBatteryCase >= 0) {
                                                        s += " · " + window.tr("batt_case_short") + " " + controller.effectiveBatteryCase + "%"
                                                    }
                                                    return s
                                                }
                                                return controller.batteryLevel >= 0 ? (controller.batteryLevel + "%") : "—"
                                            }
                                            color: controller.connected ? window.txtDim : window.txtFaint
                                            font.pixelSize: 10
                                            font.weight: Font.Bold
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Scrollable navigation with a Material You full-pill tonal indicator
                Item {
                    id: navScrollHost
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 84

                    Flickable {
                        id: navFlickable
                        anchors.fill: parent
                        clip: true
                        contentWidth: width
                        contentHeight: navContent.height
                        boundsBehavior: Flickable.StopAtBounds
                        interactive: contentHeight > height
                        flickableDirection: Flickable.VerticalFlick

                        function clampContentY() {
                            var maxY = Math.max(0, contentHeight - height)
                            if (contentY > maxY) contentY = maxY
                            else if (contentY < 0) contentY = 0
                        }
                        onHeightChanged: clampContentY()
                        onContentHeightChanged: clampContentY()

                        ScrollBar.vertical: ScrollBar {
                            id: navScrollBar
                            width: 4
                            policy: navFlickable.contentHeight > navFlickable.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
                            background: Item {}
                            contentItem: Rectangle {
                                implicitWidth: 4
                                radius: 2
                                color: (navScrollBar.pressed || navScrollBar.hovered) ? window.accentSoft : window.lineHi
                                opacity: navScrollBar.active ? 0.92 : 0.45
                                Behavior on opacity { NumberAnimation { duration: window.tFast } }
                            }
                        }

                        Item {
                            id: navContent
                            width: navFlickable.width - (navFlickable.contentHeight > navFlickable.height ? 8 : 0)
                            height: Math.max(1, window.visibleNavItems.length) * 38 + Math.max(0, window.visibleNavItems.length - 1) * 4

                            // The indicator floats; items don't each carry their own.
                            Rectangle {
                                width: parent.width
                                height: 38
                                radius: 19
                                y: window.visibleNavRowIndex * 42
                                color: window.secondaryContainer
                                border.width: 1
                                border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? 0.30 : 0.25)

                                Behavior on y {
                                    SpringAnimation { spring: 5.2; damping: 0.38; epsilon: 0.15 }
                                }
                            }

                            Repeater {
                                model: window.visibleNavItems

                                delegate: Item {
                                    id: navItem
                                    required property int index
                                    required property var modelData
                                    readonly property bool current: window.navIndex === modelData.idx

                                    width: parent.width
                                    height: 38
                                    y: navItem.index * 42
                                    scale: navTap.pressed ? 0.965 : ((navHover.hovered && !navItem.current) ? 1.015 : 1.0)
                                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: 19
                                        color: (navHover.hovered && !navItem.current) ? window.surfaceHi : "transparent"
                                        Behavior on color { ColorAnimation { duration: window.tFast } }
                                    }

                                    HoverHandler { id: navHover; cursorShape: Qt.PointingHandCursor }

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 14
                                        anchors.rightMargin: 14
                                        spacing: 12

                                        Glyph {
                                            path: navItem.modelData.glyph
                                            size: 18
                                            color: navItem.current ? window.secondaryContainerInk
                                                 : navHover.hovered ? window.txt : window.txtDim
                                        }

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: window.tr(navItem.modelData.key)
                                            color: navItem.current ? window.secondaryContainerInk
                                                 : navHover.hovered ? window.txt : window.txtDim
                                            font.pixelSize: 13
                                            font.weight: navItem.current ? Font.DemiBold : Font.Normal
                                            elide: Text.ElideRight
                                            Behavior on color { ColorAnimation { duration: window.tFast } }
                                        }
                                    }

                                    TapHandler { id: navTap; onTapped: window.navIndex = navItem.modelData.idx }
                                }
                            }
                        }
                    }

                    NumberAnimation {
                        id: navAutoScrollAnim
                        target: navFlickable
                        property: "contentY"
                        duration: 280
                        easing.type: Easing.OutQuint
                    }

                    Connections {
                        target: window
                        function onVisibleNavRowIndexChanged() {
                            var maxY = Math.max(0, navFlickable.contentHeight - navFlickable.height)
                            if (maxY <= 0) return
                            var itemTop = window.visibleNavRowIndex * 42
                            var itemBottom = itemTop + 38
                            var targetY = navFlickable.contentY
                            if (itemTop < navFlickable.contentY) {
                                targetY = Math.max(0, itemTop)
                            } else if (itemBottom > navFlickable.contentY + navFlickable.height) {
                                targetY = Math.min(maxY, itemBottom - navFlickable.height)
                            } else {
                                return
                            }
                            navAutoScrollAnim.to = targetY
                            navAutoScrollAnim.restart()
                        }
                    }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 14
                        opacity: (navFlickable.contentHeight > navFlickable.height && navFlickable.contentY > 2) ? 1.0 : 0.0
                        visible: opacity > 0.01
                        Behavior on opacity { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                        gradient: Gradient {
                            GradientStop { position: 0.0; color: window.surfaceLow }
                            GradientStop { position: 1.0; color: "transparent" }
                        }
                    }

                    Rectangle {
                        anchors.bottom: parent.bottom
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 14
                        opacity: (navFlickable.contentHeight > navFlickable.height && (navFlickable.contentY + navFlickable.height) < (navFlickable.contentHeight - 2)) ? 1.0 : 0.0
                        visible: opacity > 0.01
                        Behavior on opacity { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
                        gradient: Gradient {
                            GradientStop { position: 0.0; color: "transparent" }
                            GradientStop { position: 1.0; color: window.surfaceLow }
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    // Persistent Enable LDAC toggle + clickable info launcher above SDK Core
                    Rectangle {
                        id: ldacSidebarTile
                        visible: nativeLdac.available && (!controller.connected || controller.hasLdac || nativeLdac.winUsbInstalled)
                        Layout.fillWidth: true
                        Layout.preferredHeight: 52
                        radius: 13
                        color: nativeLdac.winUsbInstalled
                            ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? (ldacInfoHover.hovered ? 0.24 : 0.16) : (ldacInfoHover.hovered ? 0.18 : 0.12))
                            : (ldacInfoHover.hovered ? window.surfaceHi : window.surfaceSunk)
                        border.width: 1
                        border.color: nativeLdac.winUsbInstalled
                            ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.55)
                            : (ldacInfoHover.hovered ? window.lineHi : window.line)
                        scale: ldacInfoTap.pressed ? 0.975 : 1.0
                        Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
                        Behavior on color { ColorAnimation { duration: window.tFast } }
                        Behavior on border.color { ColorAnimation { duration: window.tFast } }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 10
                            spacing: 8

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                HoverHandler {
                                    id: ldacInfoHover
                                    cursorShape: Qt.PointingHandCursor
                                }
                                TapHandler {
                                    id: ldacInfoTap
                                    onTapped: ldacInfoDialog.open()
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    spacing: 8

                                    Glyph {
                                        path: window.icons.ldacWave
                                        size: 16
                                        color: nativeLdac.driverBusy ? window.ambientWarm
                                             : (nativeLdac.winUsbInstalled ? window.accentSoft : window.txtDim)
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: (controller.connected && !controller.hasLdac)
                                                ? window.tr("winusb_engine_toggle_title")
                                                : window.tr("ldac_toggle_title")
                                            color: window.txt
                                            font.pixelSize: 11
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: nativeLdac.driverBusy
                                                ? (nativeLdac.driverStatus.length > 0 ? nativeLdac.driverStatus : window.tr("winusb_installing"))
                                                : window.tr("ldac_toggle_more_info")
                                            color: nativeLdac.driverBusy ? window.ambientWarm
                                                 : (ldacInfoHover.hovered ? window.accentSoft : window.txtFaint)
                                            font.pixelSize: 10
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }

                            NeoSwitch {
                                scale: 0.84
                                transformOrigin: Item.Right
                                enabled: !nativeLdac.driverBusy && (nativeLdac.hasBluetoothUsbAdapter || nativeLdac.winUsbInstalled)
                                confirmedChecked: nativeLdac.winUsbInstalled
                                onToggled: nativeLdac.toggleWinUsbDriver(checked)
                            }
                        }
                    }

                    // Transport / daemon status
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        radius: 12
                        color: window.surfaceSunk
                        border.width: 1
                        border.color: window.line

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 13
                            anchors.rightMargin: 13
                            spacing: 9

                            Glyph { path: window.icons.bluetooth; size: 15; color: window.success }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Text {
                                    textFormat: Text.PlainText
                                    text: "SDK Core"
                                    color: window.txtDim
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    text: nativeLdac.winUsbInstalled ? "BTstack WinUSB · V2" : "IPC · RFCOMM V2"
                                    color: window.txtFaint
                                    font.pixelSize: 10
                                }
                            }

                            Rectangle {
                                Layout.preferredWidth: 7
                                Layout.preferredHeight: 7
                                radius: 3.5
                                color: window.success
                            }
                        }
                    }
                }
            }
        }

        // ------------------------------------------------------
        // CONTENT
        // ------------------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: systemTheme.extendedTitleBar ? (systemTheme.titleBarHeight - 8) : 0
            spacing: 0

            // Compact in-app Connect / Reconnect banner when a Sony device is detected while browsing other tabs
            Card {
                visible: window.navIndex !== 0 && window.navIndex !== 5 && (sonyScanner.hasPendingDevice || sonyScanner.pairingBusy || sonyScanner.pairingError.length > 0)
                Layout.fillWidth: true
                Layout.leftMargin: 36
                Layout.rightMargin: 36
                Layout.topMargin: 20
                Layout.preferredHeight: topBannerRow.implicitHeight + 24
                active: sonyScanner.hasPendingDevice

                RowLayout {
                    id: topBannerRow
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    Glyph {
                        path: window.icons.bluetooth
                        size: 18
                        color: window.accentSoft
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Text {
                            textFormat: Text.PlainText
                            text: (sonyScanner.pendingDevicePaired
                                ? window.tr("scanner_nearby_title_reconnect")
                                : window.tr("scanner_nearby_title"))
                                + (sonyScanner.pendingDeviceName.length > 0 ? " — " + sonyScanner.pendingDeviceName : "")
                            color: window.txt
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                        }

                        Text {
                            textFormat: Text.PlainText
                            text: sonyScanner.pairingError.length > 0
                                ? sonyScanner.pairingError
                                : (sonyScanner.pairingStatus.length > 0
                                    ? sonyScanner.pairingStatus
                                    : sonyScanner.pendingDeviceAddress + " · " + (sonyScanner.pendingDevicePaired ? window.tr("scanner_badge_paired") : window.tr("scanner_badge_new")))
                            color: sonyScanner.pairingError.length > 0 ? window.danger : window.txtDim
                            font.pixelSize: 11
                        }
                    }

                    PillButton {
                        compact: true
                        active: true
                        tint: window.success
                        glyphPath: window.icons.bluetooth
                        visible: sonyScanner.hasPendingDevice
                        enabled: !sonyScanner.pairingBusy
                        text: sonyScanner.pairingBusy
                            ? window.tr("scanner_scanning")
                            : (sonyScanner.pendingDevicePaired ? window.tr("scanner_btn_reconnect") : window.tr("scanner_btn_pair"))
                        onClicked: sonyScanner.pairPendingDevice()
                    }

                    PillButton {
                        compact: true
                        visible: sonyScanner.hasPendingDevice && !sonyScanner.pairingBusy
                        text: window.tr("scanner_btn_dismiss")
                        onClicked: sonyScanner.dismissPendingDevice()
                    }
                }
            }

            StackLayout {
                enabled: !controller.busy
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: window.navIndex

            // ==================================================
            // 1 · OVERVIEW
            // ==================================================
            ViewPage {
                ColumnLayout {
                    property real pageMargin: window.height < 720 ? 22 : 36
                    Behavior on pageMargin { NumberAnimation { duration: 280; easing.type: Easing.OutQuint } }
                    anchors.fill: parent
                    anchors.margins: pageMargin
                    spacing: window.height < 720 ? 14 : 22
                    Behavior on spacing { NumberAnimation { duration: 280; easing.type: Easing.OutQuint } }

                    // Header
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 120
                            spacing: 5
                            Eyebrow {
                                text: controller.connected ? window.tr("overview_connected_eyebrow") : window.tr("overview_offline_eyebrow")
                                color: controller.connected ? window.success : window.accent
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: window.effectiveDeviceName
                                color: window.txt
                                font.pixelSize: window.height < 720 ? 26 : 30
                                font.weight: Font.Bold
                                font.letterSpacing: -0.5
                                elide: Text.ElideRight
                                Behavior on font.pixelSize { NumberAnimation { duration: 240; easing.type: Easing.OutQuint } }
                            }
                        }

                        // Compact status chips (fixed widths so dynamic text never resizes boxes)
                        Repeater {
                            model: [
                                { k: window.tr("chip_codec"), kind: "codec",   w: 168, v: window.effectiveCodec.length > 0 ? window.effectiveCodec : window.tr("unknown") },
                                { k: window.tr("battery"),    kind: "battery", w: 108, v: controller.batteryLevel >= 0 ? controller.batteryLevel + "%" : window.tr("unknown") },
                                { k: window.tr("chip_mode"),  kind: "mode",    w: 132, v: controller.noiseControlMode === "unknown" ? window.tr("unknown") : controller.noiseControlMode === "cancelling" ? window.tr("noise_cancelling")
                                              : controller.noiseControlMode === "ambient" ? window.tr("ambient_short") : window.tr("noise_control_off") }
                            ]

                            delegate: Rectangle {
                                id: statChip
                                required property var modelData
                                visible: (statChip.modelData.kind === "mode")
                                      ? (!controller.connected || controller.hasAnc || controller.hasAmbient)
                                      : (statChip.modelData.kind === "codec")
                                        ? (!controller.connected || controller.hasCodecInfo || window.effectiveCodec.length > 0)
                                        : (!controller.connected || controller.hasBattery || controller.batteryLevel >= 0 || controller.isTwsBattery)
                                implicitWidth: statChip.modelData.w
                                implicitHeight: 60
                                radius: 20
                                color: chipHover.hovered ? window.surfaceHighest : window.surfaceHi
                                border.width: 1.5
                                border.color: window.lineHi
                                scale: chipHover.hovered ? 1.025 : 1.0
                                HoverHandler { id: chipHover }
                                Behavior on scale { NumberAnimation { duration: 200; easing.type: Easing.OutQuint } }
                                Behavior on color { ColorAnimation { duration: window.tBase } }
                                Behavior on border.color { ColorAnimation { duration: window.tBase } }

                                ColumnLayout {
                                    id: chipCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 3
                                    Eyebrow {
                                        Layout.alignment: Qt.AlignHCenter
                                        text: statChip.modelData.k
                                        color: window.txtDim
                                    }
                                    Row {
                                        Layout.alignment: Qt.AlignHCenter
                                        height: 20
                                        spacing: 7
                                        Text {
                                            id: statChipValText
                                            anchors.verticalCenter: parent.verticalCenter
                                            verticalAlignment: Text.AlignVCenter
                                            width: (statChip.modelData.kind === "codec" && controller.connected && controller.dseeActive)
                                                ? Math.min(implicitWidth, statChip.width - 84)
                                                : Math.min(implicitWidth, statChip.width - 20)
                                            textFormat: Text.PlainText
                                            text: statChip.modelData.v
                                            color: window.txt
                                            font.pixelSize: 13
                                            font.weight: Font.Bold
                                            wrapMode: Text.WordWrap
                                            maximumLineCount: 2
                                            elide: Text.ElideRight
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                        DseeBadge {
                                            anchors.verticalCenter: parent.verticalCenter
                                            visible: statChip.modelData.kind === "codec" && controller.connected && controller.dseeActive
                                            compact: true
                                            active: true
                                            dseeType: controller.dseeType
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Hero
                    Card {
                        id: overviewHeroCard
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 28
                        clip: true

                        readonly property var savedSonyDevice: window.effectiveSavedDevice
                        readonly property bool compactHorizontal: width >= 580 && height < 560
                        readonly property int heroStageSize: compactHorizontal
                            ? Math.min(256, Math.max(196, Math.round(Math.min(height - 44, width * 0.36))))
                            : Math.min(288, Math.max(228, Math.round(height - 296)))

                        Item {
                            id: overviewHeroGrid
                            readonly property bool horizontal: overviewHeroCard.compactHorizontal
                            readonly property real stageSize: overviewHeroCard.heroStageSize
                            readonly property real controlsW: horizontal
                                ? Math.min(440, Math.max(300, width - stageSize - 80))
                                : Math.min(width - 48, 560)
                            readonly property real controlsH: overviewControlsCol.implicitHeight
                            readonly property real totalRowW: stageSize + 28 + controlsW
                            readonly property real totalColH: stageSize + 4 + controlsH
                            anchors.fill: parent
                            state: overviewHeroGrid.horizontal ? "horizontal" : "vertical"

                            states: [
                                State {
                                    name: "vertical"
                                    PropertyChanges {
                                        target: heroStage
                                        width: overviewHeroGrid.stageSize
                                        height: overviewHeroGrid.stageSize
                                        x: Math.round((overviewHeroGrid.width - overviewHeroGrid.stageSize) / 2)
                                        y: Math.round(Math.max(12, (overviewHeroGrid.height - overviewHeroGrid.totalColH) / 2))
                                    }
                                    PropertyChanges {
                                        target: overviewControlsCol
                                        width: overviewHeroGrid.controlsW
                                        x: Math.round((overviewHeroGrid.width - overviewHeroGrid.controlsW) / 2)
                                        y: Math.round(Math.max(12, (overviewHeroGrid.height - overviewHeroGrid.totalColH) / 2) + overviewHeroGrid.stageSize + 4)
                                    }
                                },
                                State {
                                    name: "horizontal"
                                    PropertyChanges {
                                        target: heroStage
                                        width: overviewHeroGrid.stageSize
                                        height: overviewHeroGrid.stageSize
                                        x: Math.round((overviewHeroGrid.width - overviewHeroGrid.totalRowW) / 2)
                                        y: Math.round((overviewHeroGrid.height - overviewHeroGrid.stageSize) / 2)
                                    }
                                    PropertyChanges {
                                        target: overviewControlsCol
                                        width: overviewHeroGrid.controlsW
                                        x: Math.round((overviewHeroGrid.width - overviewHeroGrid.totalRowW) / 2 + overviewHeroGrid.stageSize + 28)
                                        y: Math.round(Math.max(12, (overviewHeroGrid.height - overviewHeroGrid.controlsH) / 2))
                                    }
                                }
                            ]

                            transitions: Transition {
                                ParallelAnimation {
                                    NumberAnimation {
                                        targets: [heroStage, overviewControlsCol]
                                        properties: "x,y,width,height"
                                        duration: 280
                                        easing.type: Easing.OutQuint
                                    }
                                }
                            }

                            // The aura belongs to the product, not the card.
                            // Centering it here keeps the rings off the labels.
                            Item {
                                id: heroStage
                                width: overviewHeroGrid.stageSize
                                height: overviewHeroGrid.stageSize

                                Bloom {
                                    anchors.centerIn: parent
                                    z: -2
                                    width: Math.round(heroStage.width * 1.56)
                                    height: width
                                    tint: controller.noiseControlMode === "cancelling" ? window.accent
                                        : controller.noiseControlMode === "ambient" ? window.ambientWarm
                                        : systemTheme.heroStageGlow
                                    strength: controller.noiseControlMode === "off" ? 0.14 : 0.24
                                }

                                // Adaptive circular contrast pedestal calculated from headphone artwork luminance & chroma.
                                Rectangle {
                                    id: heroContrastStage
                                    anchors.centerIn: parent
                                    z: -1
                                    width: Math.max(160, heroStage.width - 12)
                                    height: width
                                    radius: width / 2
                                    border.width: 1.5
                                    border.color: controller.noiseControlMode === "cancelling"
                                        ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.80)
                                        : controller.noiseControlMode === "ambient"
                                            ? Qt.rgba(window.ambientWarm.r, window.ambientWarm.g, window.ambientWarm.b, 0.80)
                                            : systemTheme.heroStageBorder
                                    gradient: Gradient {
                                        GradientStop { position: 0.0; color: systemTheme.heroStageInnerHighlight }
                                        GradientStop { position: 1.0; color: systemTheme.heroStageFill }
                                    }
                                    Behavior on border.color { ColorAnimation { duration: window.tBase } }
                                }

                                // Concentric rings. ANC pulls inward, Ambient opens outward.
                                Repeater {
                                    model: 3
                                    delegate: Rectangle {
                                        id: auraRing
                                        required property int index
                                        readonly property bool inward: controller.noiseControlMode === "cancelling"
                                        readonly property bool live: controller.connected
                                            && (controller.hasAnc || controller.hasAmbient)
                                            && (controller.noiseControlMode === "cancelling" || controller.noiseControlMode === "ambient")

                                        anchors.centerIn: parent
                                        z: -1
                                        width: Math.round(heroStage.width * 0.86) + index * Math.round(heroStage.width * 0.14)
                                        height: width
                                        radius: width / 2
                                        color: "transparent"
                                        border.width: 1
                                        border.color: inward ? window.accent : window.ambientWarm
                                        opacity: 0
                                        visible: live

                                        SequentialAnimation {
                                            running: auraRing.live
                                            loops: Animation.Infinite
                                            PauseAnimation { duration: auraRing.index * 700 }
                                            ParallelAnimation {
                                                NumberAnimation {
                                                    target: auraRing; property: "opacity"
                                                    from: 0.0; to: 0.28
                                                    duration: 900; easing.type: Easing.OutQuad
                                                }
                                                NumberAnimation {
                                                    target: auraRing; property: "scale"
                                                    from: auraRing.inward ? 1.12 : 0.90
                                                    to: 1.0
                                                    duration: 900; easing.type: Easing.OutQuad
                                                }
                                            }
                                            ParallelAnimation {
                                                NumberAnimation {
                                                    target: auraRing; property: "opacity"
                                                    to: 0.0
                                                    duration: 1200; easing.type: Easing.InQuad
                                                }
                                                NumberAnimation {
                                                    target: auraRing; property: "scale"
                                                    to: auraRing.inward ? 0.88 : 1.14
                                                    duration: 1200; easing.type: Easing.InQuad
                                                }
                                            }
                                            PauseAnimation { duration: 400 }
                                        }
                                    }
                                }

                                Image {
                                    anchors.fill: heroContrastStage
                                    anchors.margins: Math.round(heroContrastStage.width * 0.13)
                                    fillMode: Image.PreserveAspectFit
                                    source: window.resolvedArtworkSource
                                    cache: false
                                    opacity: controller.connected ? 1.0 : 0.90
                                    scale: heroHover.hovered ? 1.06 : 1.0
                                    smooth: true
                                    mipmap: true

                                    Behavior on scale { NumberAnimation { duration: 320; easing.type: Easing.OutCubic } }
                                    Behavior on opacity { NumberAnimation { duration: window.tSlow } }

                                    HoverHandler { id: heroHover }
                                }

                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 6
                                    height: 22
                                    width: downloadingArtworkTxt.implicitWidth + 18
                                    radius: 11
                                    color: window.surfaceHi
                                    border.width: 1
                                    border.color: window.accent
                                    opacity: artworkManager.downloading ? 0.94 : 0.0
                                    visible: opacity > 0.02
                                    Behavior on opacity { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

                                    Text {
                                        id: downloadingArtworkTxt
                                        anchors.centerIn: parent
                                        textFormat: Text.PlainText
                                        text: window.tr("artwork_downloading")
                                        color: window.txtDim
                                        font.pixelSize: 10
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }

                            ColumnLayout {
                                id: overviewControlsCol
                                width: overviewHeroGrid.controlsW
                                spacing: overviewHeroGrid.horizontal ? 2 : 4

                            Text {
                                visible: !controller.connected || controller.hasAnc || controller.hasAmbient
                                textFormat: Text.PlainText
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 0 : 6
                                text: controller.noiseControlMode === "unknown" ? window.tr("unknown")
                                    : controller.noiseControlMode === "cancelling" ? window.tr("noise_cancelling")
                                    : controller.noiseControlMode === "ambient" ? window.tr("ambient_sound")
                                    : window.tr("nc_processing_off")
                                color: window.txt
                                font.pixelSize: 19
                                font.weight: Font.Bold
                                font.letterSpacing: -0.2
                            }

                            Text {
                                visible: !controller.connected || controller.hasAnc || controller.hasAmbient
                                textFormat: Text.PlainText
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: 2
                                text: controller.noiseControlMode === "unknown" ? window.tr("unknown")
                                    : controller.noiseControlMode === "cancelling" ? window.tr("nc_anc_subtitle")
                                    : controller.noiseControlMode === "ambient" ? window.tr("nc_ambient_level_subtitle").arg(controller.ambientLevel)
                                    : window.tr("nc_off_subtitle")
                                color: window.txtDim
                                font.pixelSize: 12
                            }

                            // TWS Individual Earbud (L/R) + Dynamic Charging Case Battery + Case Persistence Selector
                            ColumnLayout {
                                visible: controller.isTwsBattery
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 6 : 10
                                spacing: 8

                                RowLayout {
                                    Layout.alignment: Qt.AlignHCenter
                                    spacing: 8

                                    // Left & Right earbuds
                                    Repeater {
                                        model: [
                                            { label: window.tr("batt_left_short"),  pct: controller.batteryLeft },
                                            { label: window.tr("batt_right_short"), pct: controller.batteryRight }
                                        ]

                                        delegate: Rectangle {
                                            id: budPill
                                            required property var modelData
                                            readonly property color barTint: window.batteryTintFor(modelData.pct, controller.isCharging)
                                            implicitWidth: 108
                                            implicitHeight: 34
                                            radius: 17
                                            color: window.surfaceSunk
                                            border.width: 1
                                            border.color: modelData.pct >= 0
                                                ? Qt.rgba(barTint.r, barTint.g, barTint.b, 0.45)
                                                : window.line

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 12
                                                anchors.rightMargin: 12
                                                spacing: 7

                                                Text {
                                                    textFormat: Text.PlainText
                                                    text: budPill.modelData.label
                                                    color: window.txtDim
                                                    font.pixelSize: 11
                                                    font.weight: Font.Bold
                                                }

                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 5
                                                    radius: 2.5
                                                    color: window.line
                                                    clip: true

                                                    Rectangle {
                                                        anchors.left: parent.left
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        height: parent.height
                                                        radius: parent.radius
                                                        width: budPill.modelData.pct >= 0
                                                            ? Math.max(4, parent.width * (Math.min(100, budPill.modelData.pct) / 100.0))
                                                            : 0
                                                        color: budPill.barTint
                                                        Behavior on width { NumberAnimation { duration: 360; easing.type: Easing.OutQuint } }
                                                        Behavior on color { ColorAnimation { duration: 220; easing.type: Easing.OutCubic } }
                                                    }
                                                }

                                                Text {
                                                    textFormat: Text.PlainText
                                                    text: budPill.modelData.pct >= 0 ? (budPill.modelData.pct + "%") : "—"
                                                    color: window.txt
                                                    font.pixelSize: 12
                                                    font.weight: Font.Bold
                                                }
                                            }
                                        }
                                    }

                                    // Charging Case (shown smoothly only while detected or remembered)
                                    Item {
                                        readonly property bool showCase: controller.effectiveBatteryCase >= 0
                                        readonly property int targetWidth: twsCaseBadgeTxt.implicitWidth + 68
                                        Layout.preferredWidth: showCase ? Math.max(122, targetWidth) : 0
                                        Layout.preferredHeight: 34
                                        opacity: showCase ? (controller.caseBatteryLive ? 1.0 : 0.80) : 0.0
                                        visible: Layout.preferredWidth > 1
                                        clip: true

                                        Behavior on Layout.preferredWidth { NumberAnimation { duration: 280; easing.type: Easing.OutQuint } }
                                        Behavior on opacity { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }

                                        Rectangle {
                                            anchors.fill: parent
                                            radius: 17
                                            color: window.surfaceSunk
                                            border.width: 1
                                            border.color: controller.caseBatteryLive
                                                ? Qt.rgba(window.batteryTintFor(controller.effectiveBatteryCase, false).r,
                                                          window.batteryTintFor(controller.effectiveBatteryCase, false).g,
                                                          window.batteryTintFor(controller.effectiveBatteryCase, false).b, 0.50)
                                                : window.line

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 12
                                                anchors.rightMargin: 12
                                                spacing: 6

                                                Text {
                                                    textFormat: Text.PlainText
                                                    text: window.tr("batt_case_short")
                                                    color: window.txtDim
                                                    font.pixelSize: 11
                                                    font.weight: Font.Bold
                                                }

                                                Text {
                                                    id: twsCaseBadgeTxt
                                                    textFormat: Text.PlainText
                                                    text: controller.effectiveBatteryCase >= 0
                                                        ? (controller.effectiveBatteryCase + "%"
                                                           + (!controller.caseBatteryLive ? (" · " + window.tr("tws_case_last_short")) : ""))
                                                        : ""
                                                    color: controller.caseBatteryLive ? window.txt : window.txtDim
                                                    font.pixelSize: 12
                                                    font.weight: Font.Bold
                                                }
                                            }
                                        }
                                    }
                                }

                                // User choice: store last case reading vs show only while case is detected/open
                                Rectangle {
                                    Layout.alignment: Qt.AlignHCenter
                                    implicitWidth: casePrefRow.implicitWidth + 16
                                    implicitHeight: 30
                                    radius: 15
                                    color: window.surfaceSunk
                                    border.width: 1
                                    border.color: window.line

                                    RowLayout {
                                        id: casePrefRow
                                        anchors.centerIn: parent
                                        spacing: 6

                                        Text {
                                            textFormat: Text.PlainText
                                            text: window.tr("tws_case_pref_label") + ":"
                                            color: window.txtFaint
                                            font.pixelSize: 10
                                            font.weight: Font.DemiBold
                                        }

                                        Repeater {
                                            model: [
                                                { remember: false, label: window.tr("tws_case_mode_live") },
                                                { remember: true,  label: window.tr("tws_case_mode_remember") }
                                            ]

                                            delegate: Rectangle {
                                                id: casePrefChip
                                                required property var modelData
                                                readonly property bool active: controller.rememberCaseBattery === modelData.remember
                                                implicitWidth: casePrefChipTxt.implicitWidth + 16
                                                implicitHeight: 22
                                                radius: 11
                                                color: active
                                                    ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? 0.30 : 0.20)
                                                    : (casePrefHover.hovered ? window.surfaceHi : "transparent")
                                                border.width: active ? 1 : 0
                                                border.color: window.accent

                                                Behavior on color { ColorAnimation { duration: window.tFast } }

                                                HoverHandler { id: casePrefHover; cursorShape: Qt.PointingHandCursor }
                                                TapHandler { onTapped: controller.setRememberCaseBattery(casePrefChip.modelData.remember) }

                                                Text {
                                                    id: casePrefChipTxt
                                                    anchors.centerIn: parent
                                                    textFormat: Text.PlainText
                                                    text: casePrefChip.modelData.label
                                                    color: casePrefChip.active ? window.txt : window.txtDim
                                                    font.pixelSize: 10
                                                    font.weight: casePrefChip.active ? Font.Bold : Font.Medium
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Simplified Noise Mode Dock: left icon + "Noise Mode" label, right 3 color-coded icon-only buttons
                            Rectangle {
                                id: overviewNoiseDock
                                visible: !controller.connected || controller.hasAnc || controller.hasAmbient
                                readonly property color modeTint: controller.noiseControlMode === "cancelling" ? window.ancTint
                                    : (controller.noiseControlMode === "ambient" ? window.ambientWarm
                                    : (controller.noiseControlMode === "off" ? window.offTint : window.txtDim))
                                readonly property string modeGlyph: controller.noiseControlMode === "ambient" ? window.icons.ambient
                                    : (controller.noiseControlMode === "off" ? window.icons.power : window.icons.anc)

                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 10 : 14
                                Layout.fillWidth: true
                                Layout.maximumWidth: 420
                                implicitHeight: 64
                                radius: 24
                                color: window.surfaceSunk
                                border.width: 1
                                border.color: controller.connected && controller.noiseControlMode !== "unknown"
                                    ? Qt.rgba(modeTint.r, modeTint.g, modeTint.b, 0.45)
                                    : window.line

                                Behavior on border.color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 12
                                    spacing: 10

                                    Rectangle {
                                        Layout.preferredWidth: 40
                                        Layout.preferredHeight: 40
                                        radius: 20
                                        color: Qt.rgba(overviewNoiseDock.modeTint.r, overviewNoiseDock.modeTint.g, overviewNoiseDock.modeTint.b,
                                                       controller.connected ? (systemTheme.darkMode ? 0.24 : 0.14) : 0.08)
                                        border.width: 1
                                        border.color: Qt.rgba(overviewNoiseDock.modeTint.r, overviewNoiseDock.modeTint.g, overviewNoiseDock.modeTint.b,
                                                              controller.connected ? 0.65 : 0.25)
                                        Behavior on color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
                                        Behavior on border.color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }

                                        Glyph {
                                            anchors.centerIn: parent
                                            path: overviewNoiseDock.modeGlyph
                                            size: 18
                                            weight: 2.0
                                            color: overviewNoiseDock.modeTint
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: window.tr("nc_mode_label")
                                            color: window.txt
                                            font.pixelSize: 12
                                            font.weight: Font.Bold
                                            elide: Text.ElideRight
                                        }

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: controller.noiseControlMode === "unknown" ? "—"
                                                : (controller.noiseControlMode === "cancelling" ? window.tr("noise_cancelling")
                                                : (controller.noiseControlMode === "ambient" ? window.tr("ambient_short") : window.tr("noise_control_off")))
                                            color: overviewNoiseDock.modeTint
                                            font.pixelSize: 10
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                            Behavior on color { ColorAnimation { duration: window.tBase; easing.type: Easing.OutCubic } }
                                        }
                                    }

                                    Repeater {
                                        model: [
                                            { mode: "cancelling", glyph: window.icons.anc,     tint: window.ancTint,     tip: window.tr("noise_cancelling") },
                                            { mode: "ambient",    glyph: window.icons.ambient, tint: window.ambientWarm, tip: window.tr("ambient_short") },
                                            { mode: "off",        glyph: window.icons.power,   tint: window.offTint,     tip: window.tr("noise_control_off") }
                                        ]

                                        delegate: Button {
                                            id: modeCircleBtn
                                            required property var modelData
                                            readonly property bool isActive: controller.connected && controller.noiseControlMode === modelData.mode
                                            visible: modelData.mode === "cancelling" ? (!controller.connected || controller.hasAnc)
                                                   : (modelData.mode === "ambient" ? (!controller.connected || controller.hasAmbient) : true)

                                            implicitWidth: 44
                                            implicitHeight: 44
                                            Layout.preferredWidth: 44
                                            Layout.preferredHeight: 44
                                            hoverEnabled: true
                                            scale: pressed ? 0.91 : (hovered ? 1.07 : 1.0)
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 320
                                            ToolTip.text: modelData.tip

                                            Behavior on scale {
                                                NumberAnimation { duration: 210; easing.type: Easing.OutQuint }
                                            }

                                            onClicked: {
                                                if (modelData.mode === "cancelling") {
                                                    controller.setAnc(!isActive)
                                                } else if (modelData.mode === "ambient") {
                                                    controller.setAmbient(controller.ambientLevel, controller.focusOnVoice)
                                                } else {
                                                    controller.setNoiseControlOff()
                                                }
                                            }

                                            background: Rectangle {
                                                radius: 22
                                                color: modeCircleBtn.isActive
                                                     ? Qt.rgba(modeCircleBtn.modelData.tint.r, modeCircleBtn.modelData.tint.g, modeCircleBtn.modelData.tint.b, systemTheme.darkMode ? 0.36 : 0.24)
                                                     : Qt.rgba(modeCircleBtn.modelData.tint.r, modeCircleBtn.modelData.tint.g, modeCircleBtn.modelData.tint.b, modeCircleBtn.hovered
                                                        ? (systemTheme.darkMode ? 0.22 : 0.14)
                                                        : (systemTheme.darkMode ? 0.11 : 0.08))
                                                border.width: modeCircleBtn.isActive ? 2.4 : 1.5
                                                border.color: modeCircleBtn.isActive
                                                            ? modeCircleBtn.modelData.tint
                                                            : Qt.rgba(modeCircleBtn.modelData.tint.r, modeCircleBtn.modelData.tint.g, modeCircleBtn.modelData.tint.b,
                                                                      modeCircleBtn.hovered ? 0.85 : 0.48)

                                                Behavior on color { ColorAnimation { duration: window.tFast; easing.type: Easing.OutCubic } }
                                                Behavior on border.color { ColorAnimation { duration: window.tFast; easing.type: Easing.OutCubic } }

                                                Rectangle {
                                                    anchors.fill: parent
                                                    anchors.margins: -3
                                                    radius: width / 2
                                                    color: "transparent"
                                                    border.width: 1.5
                                                    border.color: modeCircleBtn.modelData.tint
                                                    opacity: modeCircleBtn.isActive ? 0.42 : 0.0
                                                    scale: modeCircleBtn.isActive ? 1.0 : 0.90
                                                    Behavior on opacity { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
                                                    Behavior on scale { NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }
                                                }
                                            }

                                            contentItem: Item {
                                                Glyph {
                                                    anchors.centerIn: parent
                                                    path: modeCircleBtn.modelData.glyph
                                                    size: 19
                                                    weight: 2.0
                                                    color: modeCircleBtn.isActive
                                                         ? modeCircleBtn.modelData.tint
                                                         : Qt.rgba(modeCircleBtn.modelData.tint.r, modeCircleBtn.modelData.tint.g, modeCircleBtn.modelData.tint.b, 0.92)
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Inline transparency controls (level + focus on voice) when Ambient Sound is active
                            Item {
                                id: ambientInlineCollapse
                                readonly property bool expanded: controller.connected && controller.hasAmbient && controller.noiseControlMode === "ambient"
                                Layout.alignment: Qt.AlignHCenter
                                Layout.fillWidth: true
                                Layout.maximumWidth: 380
                                Layout.preferredHeight: expanded ? ambientInlineRow.implicitHeight : 0
                                Layout.topMargin: expanded ? (overviewHeroGrid.horizontal ? 6 : 10) : 0
                                opacity: expanded ? 1.0 : 0.0
                                visible: opacity > 0.01 || Layout.preferredHeight > 0.5
                                clip: true
                                Behavior on Layout.preferredHeight { NumberAnimation { duration: 280; easing.type: Easing.OutQuint } }
                                Behavior on Layout.topMargin { NumberAnimation { duration: 280; easing.type: Easing.OutQuint } }
                                Behavior on opacity { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }

                                RowLayout {
                                    id: ambientInlineRow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    spacing: 10

                                    NeoSlider {
                                        id: overviewAmbientSlider
                                        Layout.fillWidth: true
                                        from: 1; to: 20; stepSize: 1
                                        confirmedValue: controller.ambientLevel
                                        onCommitted: function(v) { controller.setAmbient(Math.round(v), controller.focusOnVoice) }
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        text: Math.round(overviewAmbientSlider.value)
                                        color: window.ambientWarm
                                        font.pixelSize: 12
                                        font.weight: Font.DemiBold
                                        Layout.minimumWidth: 20
                                        horizontalAlignment: Text.AlignHCenter
                                    }

                                    Text {
                                        visible: controller.hasFocusOnVoice
                                        textFormat: Text.PlainText
                                        text: window.tr("focus_on_voice")
                                        color: window.txtDim
                                        font.pixelSize: 11
                                    }

                                    NeoSwitch {
                                        visible: controller.hasFocusOnVoice
                                        confirmedChecked: controller.focusOnVoice
                                        onToggled: controller.setAmbient(controller.ambientLevel, checked)
                                    }
                                }
                            }

                            // Circular ULT POWER SOUND quick toggle + circular badge when ULT WEAR is connected
                            RowLayout {
                                visible: controller.connected && controller.hasUltMode
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 8 : 12
                                spacing: 12

                                UltBadge {
                                    size: 50
                                    active: controller.ultMode !== "off"
                                }

                                UltCircleButton {
                                    diameter: 50
                                    text: window.tr("ult_off")
                                    tint: window.txtDim
                                    active: controller.ultMode === "off"
                                    onClicked: controller.setUltMode("off")
                                }

                                UltCircleButton {
                                    diameter: 50
                                    topText: "ULT"
                                    bottomText: "1"
                                    tint: window.accent
                                    active: controller.ultMode === "ult1"
                                    onClicked: controller.setUltMode("ult1")
                                }

                                UltCircleButton {
                                    diameter: 50
                                    topText: "ULT"
                                    bottomText: "2"
                                    tint: window.tertiary
                                    active: controller.ultMode === "ult2"
                                    onClicked: controller.setUltMode("ult2")
                                }
                            }

                            // EXTRA BASS quick control dock (parallel to ULT POWER SOUND) for compatible XB-series headphones
                            RowLayout {
                                visible: controller.connected && controller.hasExtraBass && !controller.hasUltMode
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 8 : 12
                                spacing: 10

                                // Circular EB badge matching ULT badge aesthetics
                                Rectangle {
                                    Layout.preferredWidth: 46
                                    Layout.preferredHeight: 46
                                    radius: 23
                                    color: controller.extraBass
                                        ? Qt.rgba(window.tertiary.r, window.tertiary.g, window.tertiary.b, systemTheme.darkMode ? 0.28 : 0.18)
                                        : window.surfaceSunk
                                    border.width: controller.extraBass ? 2 : 1.5
                                    border.color: controller.extraBass ? window.tertiary : window.lineHi
                                    Behavior on color { ColorAnimation { duration: window.tBase } }
                                    Behavior on border.color { ColorAnimation { duration: window.tBase } }

                                    Text {
                                        anchors.centerIn: parent
                                        textFormat: Text.PlainText
                                        text: "XB"
                                        color: controller.extraBass ? window.tertiary : window.txtDim
                                        font.pixelSize: 14
                                        font.weight: Font.Black
                                        font.letterSpacing: -0.4
                                    }
                                }

                                Button {
                                    implicitWidth: 38
                                    implicitHeight: 38
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    hoverEnabled: true
                                    enabled: !controller.busy && controller.extraBassLevel > -10
                                    opacity: enabled ? 1.0 : 0.42
                                    scale: pressed ? 0.92 : (hovered ? 1.05 : 1.0)
                                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
                                    onClicked: controller.setExtraBassLevel(Math.max(-10, controller.extraBassLevel - 1))
                                    background: Rectangle {
                                        radius: 19
                                        color: parent.hovered ? window.surfaceHi : window.surfaceSunk
                                        border.width: 1
                                        border.color: parent.hovered ? window.lineHi : window.line
                                    }
                                    contentItem: Text {
                                        textFormat: Text.PlainText
                                        text: "−"
                                        color: window.txt
                                        font.pixelSize: 16
                                        font.weight: Font.Bold
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }

                                PillButton {
                                    fixedWidth: 190
                                    compact: true
                                    text: window.tr("extra_bass_title")
                                        + " · "
                                        + (controller.extraBass
                                            ? ((controller.extraBassLevel > 0 ? "+" : "") + controller.extraBassLevel)
                                            : window.tr("extra_bass_off"))
                                    glyphPath: window.icons.sliders
                                    tint: window.tertiary
                                    active: controller.extraBass
                                    onClicked: controller.setExtraBass(!controller.extraBass)
                                }

                                Button {
                                    implicitWidth: 38
                                    implicitHeight: 38
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    hoverEnabled: true
                                    enabled: !controller.busy && controller.extraBassLevel < 10
                                    opacity: enabled ? 1.0 : 0.42
                                    scale: pressed ? 0.92 : (hovered ? 1.05 : 1.0)
                                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutQuint } }
                                    onClicked: controller.setExtraBassLevel(Math.min(10, controller.extraBassLevel + 1))
                                    background: Rectangle {
                                        radius: 19
                                        color: parent.hovered ? window.surfaceHi : window.surfaceSunk
                                        border.width: 1
                                        border.color: parent.hovered ? window.lineHi : window.line
                                    }
                                    contentItem: Text {
                                        textFormat: Text.PlainText
                                        text: "+"
                                        color: window.txt
                                        font.pixelSize: 16
                                        font.weight: Font.Bold
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }

                            // Equalizer / Sound shortcut
                            PillButton {
                                visible: !controller.connected || controller.hasEqualizer || controller.hasUltMode || controller.hasExtraBass
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 8 : 10
                                fixedWidth: 210
                                compact: true
                                text: (controller.connected && !controller.hasEqualizer && controller.hasExtraBass)
                                    ? window.tr("extra_bass_title")
                                    : ("EQ · " + window.localizeEqPreset(controller.equalizerPresetName))
                                glyphPath: window.icons.sliders
                                onClicked: window.navIndex = 2
                            }

                            // Conditional Connection CTA when offline:
                            // - Pairing mode detected -> Reconnect / Pair & Connect
                            // - Saved headphones exist -> Connect button
                            // - Otherwise -> Scan & Connect (or BTstack startup/retry state)
                            RowLayout {
                                visible: !controller.connected
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: overviewHeroGrid.horizontal ? 6 : 8
                                spacing: 10

                                PillButton {
                                    visible: sonyScanner.hasPendingDevice
                                    compact: true
                                    active: true
                                    prominent: true
                                    tint: window.success
                                    glyphPath: window.icons.bluetooth
                                    enabled: !sonyScanner.pairingBusy
                                    text: sonyScanner.pairingBusy
                                        ? window.tr("scanner_scanning")
                                        : (sonyScanner.pendingDevicePaired
                                            ? window.tr("scanner_btn_reconnect")
                                            : window.tr("scanner_btn_pair"))
                                        + (sonyScanner.pendingDeviceName.length > 0 ? " · " + sonyScanner.pendingDeviceName : "")
                                    onClicked: sonyScanner.pairPendingDevice()
                                }

                                PillButton {
                                    visible: sonyScanner.hasPendingDevice && !sonyScanner.pairingBusy
                                    compact: true
                                    text: window.tr("scanner_btn_dismiss")
                                    onClicked: sonyScanner.dismissPendingDevice()
                                }

                                PillButton {
                                    visible: !sonyScanner.hasPendingDevice && overviewHeroCard.savedSonyDevice !== null
                                    compact: true
                                    active: true
                                    prominent: true
                                    tint: window.accent
                                    glyphPath: window.icons.bluetooth
                                    enabled: !controller.busy && !sonyScanner.pairingBusy
                                    text: window.tr("connect") + (overviewHeroCard.savedSonyDevice && overviewHeroCard.savedSonyDevice.name
                                        ? " · " + overviewHeroCard.savedSonyDevice.name
                                        : "")
                                    onClicked: {
                                        var dev = overviewHeroCard.savedSonyDevice
                                        if (!dev || !dev.address) return
                                        if (nativeLdac.useIntegratedEngine) {
                                            if (!nativeLdac.hciReady) {
                                                if (nativeLdac.lastError.length > 0 && nativeLdac.engineRunning) {
                                                    nativeLdac.stopEngine()
                                                }
                                                if (!nativeLdac.engineRunning) {
                                                    nativeLdac.startEngine()
                                                }
                                                return
                                            }
                                            sonyScanner.pairDevice(dev.address, dev.name || "")
                                        } else {
                                            controller.connectDevice(dev.address, dev.name || "")
                                        }
                                    }
                                }

                                PillButton {
                                    visible: !sonyScanner.hasPendingDevice && overviewHeroCard.savedSonyDevice === null
                                    compact: true
                                    active: true
                                    prominent: true
                                    tint: (nativeLdac.useIntegratedEngine && !nativeLdac.hciReady && nativeLdac.lastError.length > 0)
                                        ? window.danger
                                        : window.accent
                                    glyphPath: window.icons.bluetooth
                                    enabled: !controller.busy
                                        && !sonyScanner.pairingBusy
                                        && !(nativeLdac.useIntegratedEngine && nativeLdac.engineRunning && !nativeLdac.hciReady && nativeLdac.lastError.length === 0)
                                        && !(sonyScanner.scanning || nativeLdac.scanning)
                                    text: {
                                        if (nativeLdac.useIntegratedEngine && !nativeLdac.hciReady) {
                                            if (nativeLdac.lastError.length > 0) return window.tr("overview_retry_bt")
                                            if (nativeLdac.engineRunning) return window.tr("overview_starting_bt")
                                        }
                                        if (sonyScanner.scanning || nativeLdac.scanning) return window.tr("scanner_scanning")
                                        return window.tr("overview_scan_connect")
                                    }
                                    onClicked: {
                                        if (nativeLdac.useIntegratedEngine && !nativeLdac.hciReady) {
                                            if (nativeLdac.engineRunning) nativeLdac.stopEngine()
                                            nativeLdac.startEngine()
                                            return
                                        }
                                        sonyScanner.scanNow()
                                    }
                                }
                            }

                            Text {
                                readonly property string activeError: sonyScanner.pairingError.length > 0
                                    ? sonyScanner.pairingError
                                    : (nativeLdac.useIntegratedEngine ? nativeLdac.lastError : "")
                                readonly property string activeStatus: {
                                    if (activeError.length > 0) return activeError
                                    if (sonyScanner.pairingBusy && sonyScanner.pairingStatus.length > 0) return sonyScanner.pairingStatus
                                    if (nativeLdac.useIntegratedEngine && nativeLdac.engineRunning && !nativeLdac.hciReady && nativeLdac.stateText.length > 0) {
                                        return nativeLdac.stateText
                                    }
                                    if (sonyScanner.scanning || nativeLdac.scanning) return window.tr("overview_pairing_hint")
                                    return ""
                                }
                                visible: !controller.connected && activeStatus.length > 0
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: 4
                                Layout.maximumWidth: 460
                                textFormat: Text.PlainText
                                text: activeStatus
                                color: activeError.length > 0 ? window.danger : window.accentSoft
                                font.pixelSize: 11
                                wrapMode: Text.WordWrap
                                horizontalAlignment: Text.AlignHCenter
                            }
                            }
                        }
                    }
                }
            }

            // ==================================================
            // 2 · NOISE CONTROL
            // ==================================================
            ViewPage {
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 36
                    spacing: 24

                    ColumnLayout {
                        spacing: 5
                        Eyebrow { text: window.tr("nc_eyebrow") }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("nav_noise_control")
                            color: window.txt
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                            font.letterSpacing: -0.6
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("nc_subtitle")
                            color: window.txtDim
                            font.pixelSize: 13
                        }
                    }

                    // Mode cards — big targets, honest states
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 132
                        spacing: 14

                        Repeater {
                            model: [
                                { mode: "cancelling", label: window.tr("noise_cancelling"),  glyph: window.icons.anc,     desc: window.tr("nc_anc_card_desc"),     tint: window.accent },
                                { mode: "ambient",    label: window.tr("ambient_sound"),     glyph: window.icons.ambient, desc: window.tr("nc_ambient_card_desc"), tint: window.ambientWarm },
                                { mode: "off",        label: window.tr("noise_control_off"), glyph: window.icons.power,   desc: window.tr("nc_off_card_desc"),     tint: window.txtDim }
                            ]

                            delegate: Card {
                                id: modeCard
                                required property var modelData
                                readonly property bool current: controller.noiseControlMode === modelData.mode
                                visible: modelData.mode === "cancelling" ? (!controller.connected || controller.hasAnc)
                                       : (modelData.mode === "ambient" ? (!controller.connected || controller.hasAmbient) : true)

                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                active: current
                                hovered: modeHover.hovered
                                scale: modeTap.pressed ? 0.975 : (modeHover.hovered ? 1.012 : 1.0)

                                Behavior on scale {
                                    NumberAnimation { duration: 220; easing.type: Easing.OutBack; easing.overshoot: 1.8 }
                                }

                                HoverHandler { id: modeHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler {
                                    id: modeTap
                                    onTapped: {
                                        if (modeCard.modelData.mode === "cancelling") controller.setAnc(true)
                                        else if (modeCard.modelData.mode === "ambient") controller.setAmbient(controller.ambientLevel, controller.focusOnVoice)
                                        else controller.setNoiseControlOff()
                                    }
                                }

                                ColumnLayout {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 20
                                    anchors.rightMargin: 20
                                    spacing: 12

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 10

                                        Rectangle {
                                            Layout.preferredWidth: 42
                                            Layout.preferredHeight: 42
                                            radius: 13
                                            color: modeCard.current
                                                 ? Qt.rgba(modeCard.modelData.tint.r, modeCard.modelData.tint.g, modeCard.modelData.tint.b, 0.18)
                                                 : window.surfaceSunk
                                            border.width: 1
                                            border.color: modeCard.current
                                                 ? Qt.rgba(modeCard.modelData.tint.r, modeCard.modelData.tint.g, modeCard.modelData.tint.b, 0.5)
                                                 : window.line
                                            Behavior on color { ColorAnimation { duration: window.tBase } }
                                            Behavior on border.color { ColorAnimation { duration: window.tBase } }

                                            Glyph {
                                                anchors.centerIn: parent
                                                path: modeCard.modelData.glyph
                                                size: 21
                                                color: modeCard.current ? modeCard.modelData.tint : window.txtFaint
                                            }
                                        }

                                        Item { Layout.fillWidth: true }

                                        // Active dot, animated in
                                        Rectangle {
                                            Layout.preferredWidth: 9
                                            Layout.preferredHeight: 9
                                            radius: 4.5
                                            color: modeCard.modelData.tint
                                            opacity: modeCard.current ? 1 : 0
                                            scale: modeCard.current ? 1 : 0.4
                                            Behavior on opacity { NumberAnimation { duration: window.tBase } }
                                            Behavior on scale { NumberAnimation { duration: 280; easing.type: Easing.OutBack; easing.overshoot: 3 } }
                                        }
                                    }

                                    ColumnLayout {
                                        spacing: 2
                                        Text {
                                            textFormat: Text.PlainText
                                            text: modeCard.modelData.label
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: modeCard.modelData.desc
                                            color: window.txtFaint
                                            font.pixelSize: 12
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Ambient detail
                    Card {
                        id: ambientCard
                        visible: !controller.connected || controller.hasAmbient
                        Layout.fillWidth: true
                        Layout.preferredHeight: (!controller.connected || controller.hasFocusOnVoice) ? 178 : 118
                        readonly property bool live: controller.noiseControlMode === "ambient"
                        opacity: live ? 1.0 : 0.42
                        enabled: live
                        Behavior on opacity { NumberAnimation { duration: window.tSlow; easing.type: Easing.OutQuad } }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 22
                            spacing: 18

                            RowLayout {
                                Layout.fillWidth: true
                                ColumnLayout {
                                    spacing: 2
                                    Eyebrow { text: window.tr("ambient_short") }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("ambient_sound_level")
                                        color: window.txt
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                    }
                                }
                                Item { Layout.fillWidth: true }
                                Rectangle {
                                    implicitWidth: 56
                                    implicitHeight: 34
                                    radius: 11
                                    color: Qt.rgba(window.ambientWarm.r, window.ambientWarm.g, window.ambientWarm.b, 0.16)
                                    border.width: 1
                                    border.color: Qt.rgba(window.ambientWarm.r, window.ambientWarm.g, window.ambientWarm.b, 0.5)
                                    Text {
                                        textFormat: Text.PlainText
                                        anchors.centerIn: parent
                                        text: Math.round(ambientSlider.value)
                                        color: window.ambientWarm
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }

                            NeoSlider {
                                id: ambientSlider
                                Layout.fillWidth: true
                                from: 1; to: 20; stepSize: 1
                                confirmedValue: controller.ambientLevel
                                onCommitted: function(v) { controller.setAmbient(Math.round(v), voiceSwitch.checked) }
                            }

                            RowLayout {
                                visible: !controller.connected || controller.hasFocusOnVoice
                                Layout.fillWidth: true
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("focus_on_voice")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("focus_on_voice_desc")
                                        color: window.txtFaint
                                        font.pixelSize: 11
                                    }
                                }
                                NeoSwitch {
                                    id: voiceSwitch
                                    confirmedChecked: controller.focusOnVoice
                                    onToggled: controller.setAmbient(controller.ambientLevel, checked)
                                }
                            }
                        }
                    }

                    Item { Layout.fillHeight: true }
                }
            }

            // ==================================================
            // 3 · EQUALIZER
            // ==================================================
            ViewPage {
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 36
                    spacing: 20

                    ColumnLayout {
                        spacing: 5
                        Eyebrow { text: window.tr("eq_eyebrow") }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("nav_equalizer")
                            color: window.txt
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                            font.letterSpacing: -0.6
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: (controller.connected && !controller.hasEqualizer && controller.hasExtraBass)
                                ? window.tr("extra_bass_desc")
                                : (controller.tenBandEqualizer ? window.tr("eq_subtitle_10") : window.tr("eq_subtitle_5"))
                            color: window.txtDim
                            font.pixelSize: 13
                        }
                    }

                    // Circular ULT POWER SOUND selector (ULT WEAR / WH-ULT900N)
                    Card {
                        visible: controller.hasUltMode
                        Layout.fillWidth: true
                        Layout.preferredHeight: 96
                        active: controller.connected && controller.ultMode !== "off"

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 22
                            anchors.rightMargin: 22
                            spacing: 18

                            UltBadge {
                                size: 52
                                active: controller.ultMode !== "off"
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("ult_title")
                                    color: window.txt
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    text: controller.ultMode === "ult1" ? window.tr("ult_1_desc")
                                        : controller.ultMode === "ult2" ? window.tr("ult_2_desc")
                                        : window.tr("ult_subtitle")
                                    color: window.txtFaint
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                }
                            }

                            RowLayout {
                                spacing: 10
                                UltCircleButton {
                                    diameter: 54
                                    text: window.tr("ult_off")
                                    tint: window.txtDim
                                    active: controller.ultMode === "off"
                                    onClicked: controller.setUltMode("off")
                                }
                                UltCircleButton {
                                    diameter: 54
                                    topText: "ULT"
                                    bottomText: "1"
                                    tint: window.accent
                                    active: controller.ultMode === "ult1"
                                    onClicked: controller.setUltMode("ult1")
                                }
                                UltCircleButton {
                                    diameter: 54
                                    topText: "ULT"
                                    bottomText: "2"
                                    tint: window.tertiary
                                    active: controller.ultMode === "ult2"
                                    onClicked: controller.setUltMode("ult2")
                                }
                            }
                        }
                    }

                    // EXTRA BASS selector (WH-XB910N, WH-XB900N, WH-XB700, MDR-XB950N1)
                    Card {
                        visible: controller.hasExtraBass && !controller.hasUltMode
                        Layout.fillWidth: true
                        Layout.preferredHeight: 92
                        active: controller.connected && controller.extraBass

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 22
                            anchors.rightMargin: 22
                            spacing: 18

                            ColumnLayout {
                                Layout.preferredWidth: 210
                                spacing: 2
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("extra_bass_title")
                                    color: window.txt
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    text: window.tr("extra_bass_desc")
                                    color: window.txtFaint
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                }
                            }

                            NeoSlider {
                                id: extraBassSlider
                                Layout.fillWidth: true
                                from: -10; to: 10; stepSize: 1
                                confirmedValue: controller.extraBassLevel
                                onCommitted: function(v) { controller.setExtraBassLevel(Math.round(v)) }
                            }

                            Rectangle {
                                implicitWidth: 52
                                implicitHeight: 34
                                radius: 11
                                color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.16)
                                border.width: 1
                                border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.5)
                                Text {
                                    textFormat: Text.PlainText
                                    anchors.centerIn: parent
                                    text: (Math.round(extraBassSlider.value) > 0 ? "+" : "") + Math.round(extraBassSlider.value)
                                    color: window.accentSoft
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                }
                            }

                            NeoSwitch {
                                confirmedChecked: controller.extraBass
                                onToggled: controller.setExtraBass(checked)
                            }
                        }
                    }

                    // Presets — wrapping flow, not ten crushed columns
                    Flow {
                        visible: !controller.connected || controller.hasEqualizer
                        Layout.fillWidth: true
                        spacing: 8

                        Repeater {
                            model: controller.tenBandEqualizer ? [
                                { id: 0x00, name: window.tr("eq_preset_off") },
                                { id: 0xa0, name: window.tr("eq_preset_custom") }
                            ] : [
                                { id: 0x00, name: window.tr("eq_preset_off") },
                                { id: 0x16, name: window.tr("eq_preset_bass_boost") },
                                { id: 0x15, name: window.tr("eq_preset_treble_boost") },
                                { id: 0x14, name: window.tr("eq_preset_vocal") },
                                { id: 0x10, name: window.tr("eq_preset_bright") },
                                { id: 0x11, name: window.tr("eq_preset_excited") },
                                { id: 0x12, name: window.tr("eq_preset_mellow") },
                                { id: 0x13, name: window.tr("eq_preset_relaxed") },
                                { id: 0x17, name: window.tr("eq_preset_speech") },
                                { id: 0xa0, name: window.tr("eq_preset_custom") }
                            ]

                            delegate: Rectangle {
                                id: chip
                                required property var modelData
                                readonly property bool current: controller.equalizerPreset === modelData.id

                                width: 118
                                height: 40
                                radius: 20
                                color: current ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18)
                                     : chipHover.hovered ? window.surfaceHi : window.surface
                                border.width: 1
                                border.color: current ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.7)
                                            : chipHover.hovered ? window.lineHi : window.line

                                Behavior on color { ColorAnimation { duration: window.tFast } }
                                Behavior on border.color { ColorAnimation { duration: window.tFast } }

                                scale: chipTap.pressed ? 0.94 : (chipHover.hovered ? 1.04 : 1.0)
                                Behavior on scale {
                                    NumberAnimation { duration: 200; easing.type: Easing.OutBack; easing.overshoot: 2.4 }
                                }

                                HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { id: chipTap; onTapped: controller.setEqualizerPreset(chip.modelData.id) }

                                Text {
                                    textFormat: Text.PlainText
                                    id: chipText
                                    anchors.centerIn: parent
                                    width: chip.width - 14
                                    text: chip.modelData.name
                                    color: chip.current ? window.txt : window.txtDim
                                    font.pixelSize: 12
                                    font.weight: chip.current ? Font.DemiBold : Font.Normal
                                    wrapMode: Text.WordWrap
                                    maximumLineCount: 2
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideRight
                                    Behavior on color { ColorAnimation { duration: window.tFast } }
                                }
                            }
                        }
                    }

                    // Equalizer bands
                    Card {
                        visible: !controller.connected || controller.hasEqualizer
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 24
                            spacing: 14

                            RowLayout {
                                Layout.fillWidth: true
                                Eyebrow { text: controller.tenBandEqualizer ? window.tr("eq_10_band") : window.tr("eq_5_band") }
                                Item { Layout.fillWidth: true }
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.localizeEqPreset(controller.equalizerPresetName)
                                    color: window.accentSoft
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }
                            }

                            RowLayout {
                                id: eqBandRow
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                spacing: 4
                                readonly property int bandCount: controller.tenBandEqualizer ? 10 : 5

                                Repeater {
                                    // 10-band center frequencies read off Sony Sound Connect's
                                    // manual EQ for the WH-1000XM6 (standard ISO octave centers).
                                    model: controller.tenBandEqualizer
                                           ? ["31", "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"]
                                           : ["400", "1k", "2.5k", "6.3k", "16k"]

                                    delegate: BandSlider {
                                        id: bandItem
                                        required property int index
                                        required property var modelData

                                        // Pin each band to an equal 1/N share of the width the
                                        // row actually has to fill. This must be derived from the
                                        // row's PARENT width (externally fixed by the card), not
                                        // from eqBandRow.width: the row width is itself the sum of
                                        // these delegates, so binding to it feeds back on itself
                                        // and collapses every band to its 34px implicit width,
                                        // leaving them clustered at the left. A bare
                                        // Layout.fillWidth is not honored for this custom
                                        // ColumnLayout delegate, which is why the share is set
                                        // explicitly.
                                        Layout.preferredWidth: (eqBandRow.parent && eqBandRow.parent.width > 0)
                                            ? Math.max(implicitWidth,
                                                (eqBandRow.parent.width - (eqBandRow.bandCount - 1) * eqBandRow.spacing) / eqBandRow.bandCount)
                                            : implicitWidth
                                        Layout.fillHeight: true

                                        from: controller.tenBandEqualizer ? 0 : -10
                                        to: controller.tenBandEqualizer ? 12 : 10
                                        stepSize: 1
                                        signedValues: !controller.tenBandEqualizer
                                        label: modelData
                                        value: (controller.equalizerBands && controller.equalizerBands[index] !== undefined)
                                               ? controller.equalizerBands[index] : 0

                                        onCommitted: function(v) {
                                            var next = []
                                            for (var i = 0; i < (controller.tenBandEqualizer ? 10 : 5); ++i) {
                                                next.push(i === bandItem.index
                                                    ? Math.round(v)
                                                    : ((controller.equalizerBands && controller.equalizerBands[i] !== undefined)
                                                        ? controller.equalizerBands[i] : 0))
                                            }
                                            controller.setEqualizerCustom(controller.tenBandEqualizer ? 0 : controller.clearBass, next)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Clear Bass
                    Card {
                        visible: controller.hasClearBass && !controller.tenBandEqualizer && (!controller.connected || controller.hasEqualizer)
                        Layout.fillWidth: true
                        Layout.preferredHeight: 96

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 22
                            anchors.rightMargin: 22
                            spacing: 22

                            ColumnLayout {
                                Layout.preferredWidth: 210
                                spacing: 2
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("clear_bass")
                                    color: window.txt
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("clear_bass_desc")
                                    color: window.txtFaint
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                }
                            }

                            NeoSlider {
                                id: clearBassSlider
                                Layout.fillWidth: true
                                from: -10; to: 10; stepSize: 1
                                confirmedValue: controller.clearBass
                                onCommitted: function(v) {
                                    var bands = []
                                    for (var i = 0; i < 5; ++i) {
                                        bands.push((controller.equalizerBands && controller.equalizerBands[i] !== undefined)
                                            ? controller.equalizerBands[i] : 0)
                                    }
                                    controller.setEqualizerCustom(Math.round(v), bands)
                                }
                            }

                            Rectangle {
                                implicitWidth: 56
                                implicitHeight: 34
                                radius: 11
                                color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.16)
                                border.width: 1
                                border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.5)
                                Text {
                                    textFormat: Text.PlainText
                                    anchors.centerIn: parent
                                    text: (Math.round(clearBassSlider.value) > 0 ? "+" : "") + Math.round(clearBassSlider.value)
                                    color: window.accentSoft
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                }
                            }
                        }
                    }
                }
            }

            // ==================================================
            // 4 · AUDIO FEATURES
            // ==================================================
            ViewPage {
                Flickable {
                    anchors.fill: parent
                    contentWidth: width
                    contentHeight: audioFeaturesCol.implicitHeight + 72
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    ColumnLayout {
                        id: audioFeaturesCol
                        width: parent.width - 72
                        x: 36
                        y: 36
                        spacing: 22

                    ColumnLayout {
                        spacing: 5
                        Eyebrow { text: window.tr("af_eyebrow") }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("af_title")
                            color: window.txt
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                            font.letterSpacing: -0.6
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("af_subtitle")
                            color: window.txtDim
                            font.pixelSize: 13
                        }
                    }

                    GridLayout {
                        visible: !controller.connected
                              || controller.hasDsee
                              || controller.hasSpeakToChat
                              || controller.hasAdaptiveVolume
                              || controller.hasAutoPowerOff
                              || controller.hasMultipoint
                              || controller.hasConnectionPriority
                        Layout.fillWidth: true
                        columns: 2
                        rowSpacing: 14
                        columnSpacing: 14

                        Repeater {
                            model: [
                                { key: "dsee",     title: "DSEE Extreme",                   desc: window.tr("af_dsee_desc"),     glyph: window.icons.sparkle },
                                { key: "speak",    title: window.tr("af_speak_title"),    desc: window.tr("af_speak_desc"),    glyph: window.icons.speakChat },
                                { key: "adaptive", title: window.tr("af_adaptive_title"), desc: window.tr("af_adaptive_desc"), glyph: window.icons.adaptiveVol }
                            ]

                            delegate: Card {
                                id: featCard
                                required property var modelData
                                readonly property string featureKey: modelData.key === "speak" ? "speakToChat" : modelData.key === "adaptive" ? "adaptiveVolume" : "dsee"
                                readonly property var availability: controller.featureStatus[featureKey]
                                readonly property bool known: controller.connected && availability && availability.availability === "valid"
                                readonly property bool supported: modelData.key === "dsee" ? controller.hasDsee : modelData.key === "speak" ? controller.hasSpeakToChat : controller.hasAdaptiveVolume
                                visible: !controller.connected || supported
                                enabled: supported && controller.connected
                                readonly property bool on: modelData.key === "dsee" ? controller.dsee
                                                         : modelData.key === "speak" ? controller.speakToChat
                                                         : controller.adaptiveVolume

                                Layout.fillWidth: true
                                Layout.preferredHeight: 112
                                hovered: featHover.hovered
                                active: on
                                HoverHandler { id: featHover }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 20
                                    anchors.rightMargin: 20
                                    spacing: 15

                                    Rectangle {
                                        Layout.preferredWidth: 48
                                        Layout.preferredHeight: 44
                                        radius: 14
                                        color: featCard.on ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18) : window.surfaceSunk
                                        border.width: 1
                                        border.color: featCard.on ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.5) : window.line
                                        Behavior on color { ColorAnimation { duration: window.tBase } }
                                        Behavior on border.color { ColorAnimation { duration: window.tBase } }

                                        Glyph {
                                            visible: featCard.modelData.key !== "dsee"
                                            anchors.centerIn: parent
                                            path: featCard.modelData.glyph
                                            size: 21
                                            color: featCard.on ? window.accentSoft : window.txtFaint
                                        }
                                        DseeBadge {
                                            visible: featCard.modelData.key === "dsee"
                                            anchors.centerIn: parent
                                            compact: true
                                            active: featCard.on
                                            dseeType: "DSEE"
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: featCard.modelData.key === "dsee"
                                                ? (controller.dseeType.length > 0 ? controller.dseeType : featCard.modelData.title)
                                                : featCard.modelData.title
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.WordWrap
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: !featCard.supported ? window.tr("not_supported") : !featCard.known ? window.tr("state_unknown_waiting") : featCard.modelData.desc
                                            color: window.txtFaint
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                        }
                                    }

                                    NeoSwitch {
                                        confirmedChecked: featCard.on
                                        onToggled: {
                                            if (featCard.modelData.key === "dsee") controller.setDsee(checked)
                                            else if (featCard.modelData.key === "speak") controller.setSpeakToChat(checked)
                                            else controller.setAdaptiveVolume(checked)
                                        }
                                    }
                                }
                            }
                        }

                        // Auto power-off — a choice, not a toggle
                        Card {
                            visible: !controller.connected || controller.hasAutoPowerOff
                            Layout.fillWidth: true
                            Layout.preferredHeight: 112
                            enabled: controller.connected
                            hovered: powerHover.hovered
                            HoverHandler { id: powerHover }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 20
                                anchors.rightMargin: 20
                                spacing: 15

                                Rectangle {
                                    Layout.preferredWidth: 44
                                    Layout.preferredHeight: 44
                                    radius: 14
                                    color: window.surfaceSunk
                                    border.width: 1
                                    border.color: window.line
                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.timerOff
                                        size: 21
                                        color: window.txtFaint
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("af_auto_power_off")
                                        color: window.txt
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("af_auto_power_off_desc")
                                        color: window.txtFaint
                                        font.pixelSize: 11
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                ComboBox {
                                    id: powerCombo
                                    implicitWidth: 140
                                    implicitHeight: 38
                                    model: [window.tr("noise_control_off"), window.tr("apo_5m"), window.tr("apo_15m"), window.tr("apo_30m"), window.tr("apo_1h"), window.tr("apo_3h")]
                                    currentIndex: controller.featureStatus.autoPowerOff && controller.featureStatus.autoPowerOff.availability === "valid" ? controller.autoPowerOff : -1
                                    Connections {
                                        target: controller
                                        function onStateChanged() { powerCombo.currentIndex = Qt.binding(function() {
                                            return controller.featureStatus.autoPowerOff && controller.featureStatus.autoPowerOff.availability === "valid" ? controller.autoPowerOff : -1
                                        }) }
                                    }
                                    onActivated: controller.setAutoPowerOff(index)

                                    background: Rectangle {
                                        radius: 11
                                        color: powerCombo.hovered ? window.surfaceHi : window.surfaceSunk
                                        border.width: 1
                                        border.color: powerCombo.hovered ? window.lineHi : window.line
                                        Behavior on color { ColorAnimation { duration: window.tFast } }
                                        Behavior on border.color { ColorAnimation { duration: window.tFast } }
                                    }

                                    contentItem: Text {
                                        textFormat: Text.PlainText
                                        leftPadding: 13
                                        rightPadding: 28
                                        text: powerCombo.displayText
                                        color: window.txt
                                        font.pixelSize: 12
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                    }

                                    indicator: Glyph {
                                        x: powerCombo.width - width - 12
                                        y: powerCombo.height / 2 - height / 2
                                        size: 14
                                        color: window.txtFaint
                                        path: window.icons.chevron
                                        rotation: powerCombo.popup.visible ? 180 : 0
                                        Behavior on rotation { NumberAnimation { duration: window.tBase } }
                                    }

                                    popup: Popup {
                                        y: powerCombo.height + 4
                                        width: powerCombo.width
                                        implicitHeight: Math.min(contentItem.implicitHeight + 12, 260)
                                        padding: 6
                                        transformOrigin: Item.Top
                                        enter: Transition {
                                            ParallelAnimation {
                                                NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
                                                NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: 240; easing.type: Easing.OutQuint }
                                                NumberAnimation { property: "y"; from: powerCombo.height - 2; to: powerCombo.height + 4; duration: 240; easing.type: Easing.OutQuint }
                                            }
                                        }
                                        exit: Transition {
                                            ParallelAnimation {
                                                NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 130; easing.type: Easing.OutCubic }
                                                NumberAnimation { property: "scale"; from: 1.0; to: 0.97; duration: 130; easing.type: Easing.OutCubic }
                                            }
                                        }
                                        background: Rectangle {
                                            radius: 12
                                            color: window.surface
                                            border.width: 1
                                            border.color: window.lineHi
                                        }
                                        contentItem: ListView {
                                            clip: true
                                            implicitHeight: contentHeight
                                            model: powerCombo.popup.visible ? powerCombo.delegateModel : null
                                            currentIndex: powerCombo.highlightedIndex
                                            ScrollIndicator.vertical: ScrollIndicator {}
                                        }
                                    }

                                    delegate: ItemDelegate {
                                        id: powerDel
                                        width: powerCombo.width - 12
                                        implicitHeight: 36
                                        highlighted: powerCombo.highlightedIndex === index
                                        hoverEnabled: true
                                        background: Rectangle {
                                            radius: 8
                                            color: (powerDel.highlighted || powerDel.hovered) ? window.surfaceHi : "transparent"
                                            Behavior on color { ColorAnimation { duration: window.tFast } }
                                        }
                                        contentItem: RowLayout {
                                            spacing: 8
                                            Text {
                                                textFormat: Text.PlainText
                                                Layout.fillWidth: true
                                                text: modelData
                                                color: (index === powerCombo.currentIndex) ? window.accentSoft : window.txt
                                                font.pixelSize: 12
                                                font.weight: (index === powerCombo.currentIndex) ? Font.DemiBold : Font.Normal
                                                verticalAlignment: Text.AlignVCenter
                                            }
                                            Rectangle {
                                                visible: index === powerCombo.currentIndex
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: window.accentSoft
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        // Multipoint Connection Card
                        Card {
                            id: multipointCard
                            visible: controller.hasMultipoint
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            Layout.preferredHeight: 102
                            enabled: controller.connected
                            active: controller.connected && controller.multipoint
                            hovered: mpHover.hovered
                            HoverHandler { id: mpHover }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 20
                                anchors.rightMargin: 20
                                spacing: 15

                                Rectangle {
                                    Layout.preferredWidth: 44
                                    Layout.preferredHeight: 44
                                    radius: 14
                                    color: multipointCard.active ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18) : window.surfaceSunk
                                    border.width: 1
                                    border.color: multipointCard.active ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.5) : window.line
                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.multipoint
                                        size: 21
                                        color: multipointCard.active ? window.accentSoft : window.txtFaint
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("multipoint_title")
                                        color: window.txt
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                        wrapMode: Text.WordWrap
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("multipoint_desc")
                                        color: window.txtFaint
                                        font.pixelSize: 11
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                NeoSwitch {
                                    confirmedChecked: controller.multipoint
                                    onToggled: controller.setMultipoint(checked)
                                }
                            }
                        }

                        // Bluetooth Connection Quality Priority Card
                        Card {
                            id: btQualityCard
                            visible: controller.hasConnectionPriority
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            Layout.preferredHeight: btQualCol.implicitHeight + 36
                            enabled: controller.connected
                            hovered: bqHover.hovered
                            HoverHandler { id: bqHover }

                            ColumnLayout {
                                id: btQualCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 20
                                spacing: 14

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 14

                                    Rectangle {
                                        Layout.preferredWidth: 44
                                        Layout.preferredHeight: 44
                                        radius: 14
                                        color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.16)
                                        border.width: 1
                                        border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.45)
                                        Glyph {
                                            anchors.centerIn: parent
                                            path: window.icons.signalQuality
                                            size: 21
                                            color: window.accentSoft
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: window.tr("bt_quality_title")
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.WordWrap
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: window.tr("bt_quality_desc")
                                            color: window.txtFaint
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10

                                    Repeater {
                                        model: [
                                            { id: "sound_quality",     label: window.tr("bt_quality_sound") },
                                            { id: "stable_connection", label: window.tr("bt_quality_stable") }
                                        ]

                                        delegate: Rectangle {
                                            id: prioBtn
                                            required property var modelData
                                            readonly property bool current: controller.connectionPriority === prioBtn.modelData.id
                                            Layout.fillWidth: true
                                            Layout.preferredWidth: 1
                                            Layout.preferredHeight: 46
                                            radius: 14
                                            color: current
                                                ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, systemTheme.darkMode ? 0.30 : 0.20)
                                                : (prioHover.hovered ? window.surfaceHi : window.surfaceSunk)
                                            border.width: current ? 2 : 1
                                            border.color: current ? window.accent : (prioHover.hovered ? window.lineHi : window.line)
                                            Behavior on color { ColorAnimation { duration: window.tFast } }
                                            Behavior on border.color { ColorAnimation { duration: window.tFast } }

                                            HoverHandler { id: prioHover; cursorShape: Qt.PointingHandCursor }
                                            TapHandler {
                                                onTapped: controller.setConnectionPriority(prioBtn.modelData.id)
                                            }

                                            Text {
                                                anchors.centerIn: parent
                                                width: parent.width - 20
                                                textFormat: Text.PlainText
                                                text: prioBtn.modelData.label
                                                color: prioBtn.current ? window.txt : window.txtDim
                                                font.pixelSize: 12
                                                font.weight: prioBtn.current ? Font.Bold : Font.Medium
                                                wrapMode: Text.WordWrap
                                                maximumLineCount: 2
                                                horizontalAlignment: Text.AlignHCenter
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Wearing Detection & Auto-Pause Card
                    Card {
                        id: wearCard
                        visible: !controller.connected || controller.hasWearSensor
                        Layout.fillWidth: true
                        Layout.preferredHeight: wearCol.implicitHeight + 36
                        active: wearPlayback.autoPauseEnabled || controller.pauseWhenTakenOff

                        ColumnLayout {
                            id: wearCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 18
                            spacing: 14

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14

                                Rectangle {
                                    Layout.preferredWidth: 42
                                    Layout.preferredHeight: 42
                                    radius: 13
                                    color: controller.connected && controller.wearingState === "worn"
                                        ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.16)
                                        : Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.14)
                                    border.width: 1
                                    border.color: controller.connected && controller.wearingState === "worn"
                                        ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.45)
                                        : Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.wearSensor
                                        size: 20
                                        color: controller.connected && controller.wearingState === "worn" ? window.success : window.accentSoft
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3

                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        Text {
                                            textFormat: Text.PlainText
                                            text: window.tr("wear_title")
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                        }

                                        Rectangle {
                                            height: 22
                                            width: 132
                                            radius: 11
                                            color: controller.connected && controller.wearingState === "worn"
                                                ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.16)
                                                : window.surfaceSunk
                                            border.width: 1
                                            border.color: controller.connected && controller.wearingState === "worn"
                                                ? window.success
                                                : window.line

                                            Text {
                                                id: wearStateBadgeTxt
                                                anchors.centerIn: parent
                                                width: parent.width - 12
                                                textFormat: Text.PlainText
                                                text: !controller.connected || controller.wearingState === "unknown"
                                                    ? window.tr("wear_state_unknown")
                                                    : controller.wearingState === "worn" ? window.tr("wear_state_worn")
                                                    : controller.wearingState === "left_off" ? window.tr("wear_state_left_off")
                                                    : controller.wearingState === "right_off" ? window.tr("wear_state_right_off")
                                                    : window.tr("wear_state_off")
                                                color: controller.connected && controller.wearingState === "worn" ? window.success : window.txtDim
                                                font.pixelSize: 11
                                                font.weight: Font.Medium
                                                horizontalAlignment: Text.AlignHCenter
                                                elide: Text.ElideRight
                                            }
                                        }

                                        Rectangle {
                                            visible: wearPlayback.pausedByWearSensor
                                            height: 22
                                            width: pausedWearTxt.implicitWidth + 14
                                            radius: 11
                                            color: Qt.rgba(window.ambientWarm.r, window.ambientWarm.g, window.ambientWarm.b, 0.16)
                                            border.width: 1
                                            border.color: window.ambientWarm

                                            Text {
                                                id: pausedWearTxt
                                                anchors.centerIn: parent
                                                textFormat: Text.PlainText
                                                text: window.tr("wear_paused_badge")
                                                color: window.ambientWarm
                                                font.pixelSize: 11
                                                font.weight: Font.Medium
                                            }
                                        }
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("wear_subtitle")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: window.line
                            }

                            RowLayout {
                                visible: wearPlayback.supported
                                Layout.fillWidth: true
                                spacing: 14

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("wear_autopause_title")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("wear_autopause_desc")
                                        color: window.txtFaint
                                        font.pixelSize: 11
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                NeoSwitch {
                                    confirmedChecked: wearPlayback.autoPauseEnabled
                                    onToggled: wearPlayback.setAutoPauseEnabled(checked)
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                enabled: controller.connected && controller.hasWearSensor
                                opacity: enabled ? 1.0 : 0.55

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("wear_headset_pause_title")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("wear_headset_pause_desc")
                                        color: window.txtFaint
                                        font.pixelSize: 11
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                NeoSwitch {
                                    confirmedChecked: controller.connected && controller.pauseWhenTakenOff
                                    onToggled: controller.setPauseWhenTakenOff(checked)
                                }
                            }
                        }
                    }

                    Card {
                        visible: controller.connected
                              && !controller.hasDsee
                              && !controller.hasSpeakToChat
                              && !controller.hasAdaptiveVolume
                              && !controller.hasAutoPowerOff
                              && !controller.hasMultipoint
                              && !controller.hasConnectionPriority
                              && !controller.hasWearSensor
                        Layout.fillWidth: true
                        Layout.preferredHeight: 92

                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 48
                            textFormat: Text.PlainText
                            text: window.tr("af_none_supported")
                            color: window.txtDim
                            font.pixelSize: 13
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                        }
                    }

                    Item { Layout.preferredHeight: 1 }
                    }
                }
            }

            // ==================================================
            // 5 · AUDIO ENGINE
            // ==================================================
            ViewPage {
                Flickable {
                    anchors.fill: parent
                    contentWidth: width
                    contentHeight: audioEngineCol.implicitHeight + 72
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    ColumnLayout {
                        id: audioEngineCol
                        width: parent.width - 72
                        x: 36
                        y: 36
                        spacing: 18
                        property string manualMacInput: ""

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 16

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 5
                                Eyebrow { text: window.tr("audio_engine_eyebrow") }
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("audio_engine_title")
                                    color: window.txt
                                    font.pixelSize: 28
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: -0.6
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    text: window.tr("audio_engine_subtitle")
                                    color: window.txtDim
                                    font.pixelSize: 13
                                    wrapMode: Text.WordWrap
                                }
                            }

                            PillButton {
                                visible: nativeLdac.available
                                compact: true
                                Layout.alignment: Qt.AlignBottom
                                glyphPath: window.icons.sparkle
                                text: window.tr("refresh")
                                onClicked: nativeLdac.refreshAdaptersAndAudio()
                            }
                        }

                        // Non-Windows fallback note
                        Card {
                            visible: !nativeLdac.available
                            Layout.fillWidth: true
                            Layout.preferredHeight: unavailCol.implicitHeight + 36

                            ColumnLayout {
                                id: unavailCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 20
                                spacing: 8

                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("native_ldac_title")
                                    color: window.txt
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: window.tr("audio_engine_unavailable")
                                    color: window.txtDim
                                    font.pixelSize: 12
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }

                        // Engine Status & USB Adapter Diagnostics Card
                        Card {
                            visible: nativeLdac.available
                            Layout.fillWidth: true
                            Layout.preferredHeight: engineStatusCol.implicitHeight + 36
                            active: nativeLdac.streaming || nativeLdac.hciReady

                            ColumnLayout {
                                id: engineStatusCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 20
                                spacing: 12

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 14

                                    Rectangle {
                                        Layout.preferredWidth: 44
                                        Layout.preferredHeight: 44
                                        radius: 14
                                        color: nativeLdac.streaming
                                            ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.18)
                                            : Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.16)
                                        border.width: 1
                                        border.color: nativeLdac.streaming ? window.success : window.accent

                                        Glyph {
                                            anchors.centerIn: parent
                                            path: window.icons.ldacWave
                                            size: 20
                                            color: nativeLdac.streaming ? window.success : window.accentSoft
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3

                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Text {
                                                textFormat: Text.PlainText
                                                text: window.tr("native_ldac_title")
                                                color: window.txt
                                                font.pixelSize: 15
                                                font.weight: Font.DemiBold
                                            }

                                            Rectangle {
                                                height: 22
                                                width: aeStatusBadge.implicitWidth + 14
                                                radius: 11
                                                color: nativeLdac.streaming
                                                    ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.16)
                                                    : Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.16)
                                                border.width: 1
                                                border.color: nativeLdac.streaming
                                                    ? window.success
                                                    : Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.5)

                                                Text {
                                                    id: aeStatusBadge
                                                    anchors.centerIn: parent
                                                    textFormat: Text.PlainText
                                                    text: nativeLdac.streaming && nativeLdac.activeCodecSummary.length > 0
                                                        ? nativeLdac.activeCodecSummary
                                                        : window.tr("native_ldac_badge")
                                                    color: nativeLdac.streaming ? window.success : window.accentSoft
                                                    font.pixelSize: 10
                                                    font.weight: Font.Medium
                                                }
                                            }
                                        }

                                        Text {
                                            Layout.fillWidth: true
                                            textFormat: Text.PlainText
                                            text: nativeLdac.winUsbInstalled
                                                ? (nativeLdac.winUsbAdapters.length > 0
                                                    ? "WinUSB: " + nativeLdac.winUsbAdapters[0].friendlyName + " (" + nativeLdac.winUsbAdapters[0].vid + ":" + nativeLdac.winUsbAdapters[0].pid + ") · " + window.localizeEngineState(nativeLdac.stateText)
                                                    : window.localizeEngineState(nativeLdac.stateText))
                                                : window.tr("audio_engine_winusb_hint")
                                            color: nativeLdac.winUsbInstalled ? window.txtDim : window.ambientWarm
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                        }
                                    }
                                }

                                Text {
                                    visible: nativeLdac.lastError.length > 0
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: nativeLdac.lastError
                                    color: window.danger
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                }

                                Text {
                                    visible: nativeLdac.driverStatus.length > 0
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: nativeLdac.driverStatus
                                    color: nativeLdac.driverBusy ? window.accentSoft : window.success
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                }

                                Flow {
                                    visible: nativeLdac.winUsbInstalled
                                    Layout.fillWidth: true
                                    spacing: 8

                                    PillButton {
                                        compact: true
                                        active: nativeLdac.engineRunning
                                        tint: nativeLdac.hciReady ? window.success : window.accent
                                        glyphPath: window.icons.power
                                        text: nativeLdac.engineRunning ? window.tr("native_ldac_stop") : window.tr("native_ldac_start")
                                        onClicked: nativeLdac.engineRunning ? nativeLdac.stopEngine() : nativeLdac.startEngine()
                                    }

                                    PillButton {
                                        compact: true
                                        visible: nativeLdac.hciReady
                                        active: nativeLdac.scanning
                                        glyphPath: window.icons.bluetooth
                                        text: nativeLdac.scanning ? window.tr("native_ldac_stop_scan") : window.tr("native_ldac_scan")
                                        onClicked: nativeLdac.scanning ? nativeLdac.stopScan() : nativeLdac.startScan()
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: aeAdaptersCol.implicitHeight + 20
                                    radius: 12
                                    color: window.surfaceSunk
                                    border.width: 1
                                    border.color: window.line

                                    ColumnLayout {
                                        id: aeAdaptersCol
                                        anchors.fill: parent
                                        anchors.margins: 10
                                        spacing: 6

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            Text {
                                                textFormat: Text.PlainText
                                                text: window.tr("audio_engine_adapters_title")
                                                color: window.txtDim
                                                font.pixelSize: 11
                                                font.weight: Font.DemiBold
                                            }
                                            Item { Layout.fillWidth: true }
                                            Text {
                                                textFormat: Text.PlainText
                                                text: nativeLdac.winUsbLocalBundlePresent
                                                    ? window.tr("winusb_pkg_local")
                                                    : (nativeLdac.winUsbDriverReadyOffline
                                                        ? window.tr("winusb_pkg_inbox")
                                                        : window.tr("winusb_pkg_missing"))
                                                color: nativeLdac.winUsbDriverReadyOffline ? window.success : window.ambientWarm
                                                font.pixelSize: 10
                                            }
                                        }

                                        Text {
                                            visible: nativeLdac.bluetoothUsbAdapters.length === 0
                                            Layout.fillWidth: true
                                            textFormat: Text.PlainText
                                            text: window.tr("winusb_no_adapters")
                                            color: window.txtFaint
                                            font.pixelSize: 11
                                            wrapMode: Text.WordWrap
                                        }

                                        Repeater {
                                            model: nativeLdac.bluetoothUsbAdapters
                                            delegate: RowLayout {
                                                id: aeUsbRow
                                                required property var modelData
                                                Layout.fillWidth: true
                                                spacing: 10

                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 1
                                                    Text {
                                                        textFormat: Text.PlainText
                                                        Layout.fillWidth: true
                                                        text: aeUsbRow.modelData.friendlyName + " (" + aeUsbRow.modelData.vid + ":" + aeUsbRow.modelData.pid + ")"
                                                        color: window.txt
                                                        font.pixelSize: 12
                                                        font.weight: Font.Medium
                                                        elide: Text.ElideRight
                                                    }
                                                    Text {
                                                        textFormat: Text.PlainText
                                                        Layout.fillWidth: true
                                                        text: aeUsbRow.modelData.instanceId
                                                        color: window.txtFaint
                                                        font.pixelSize: 10
                                                        elide: Text.ElideMiddle
                                                    }
                                                }

                                                Rectangle {
                                                    height: 24
                                                    width: aeBadgeTxt.implicitWidth + 16
                                                    radius: 12
                                                    color: aeUsbRow.modelData.usingWinUsb
                                                        ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.16)
                                                        : window.surface
                                                    border.width: 1
                                                    border.color: aeUsbRow.modelData.usingWinUsb ? window.success : window.line

                                                    Text {
                                                        id: aeBadgeTxt
                                                        anchors.centerIn: parent
                                                        textFormat: Text.PlainText
                                                        text: aeUsbRow.modelData.usingWinUsb
                                                            ? window.tr("winusb_badge_active")
                                                            : (window.tr("winusb_badge_windows") + " (" + aeUsbRow.modelData.service + ")")
                                                        color: aeUsbRow.modelData.usingWinUsb ? window.success : window.txtDim
                                                        font.pixelSize: 10
                                                        font.weight: Font.DemiBold
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Codec Selection, Quality Mode & WASAPI Output Card
                        Card {
                            visible: nativeLdac.available
                            enabled: nativeLdac.winUsbInstalled
                            opacity: enabled ? 1.0 : 0.55
                            Layout.fillWidth: true
                            Layout.preferredHeight: aeCodecCol.implicitHeight + 36

                            ColumnLayout {
                                id: aeCodecCol
                                readonly property bool modelSupportsLdac: !controller.connected || controller.hasLdac
                                readonly property bool showLdacOptions: modelSupportsLdac
                                    && nativeLdac.preferredCodec !== "aac"
                                    && nativeLdac.preferredCodec !== "sbc"

                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 20
                                spacing: 14

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("native_ldac_codec")
                                        color: window.txt
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        textFormat: Text.PlainText
                                        text: aeCodecCol.modelSupportsLdac
                                            ? window.tr("audio_engine_codec_live_hint")
                                            : window.tr("codec_no_ldac_note")
                                        color: aeCodecCol.modelSupportsLdac ? window.txtFaint : window.ambientWarm
                                        font.pixelSize: 11
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Repeater {
                                        model: [
                                            { code: "auto", label: aeCodecCol.modelSupportsLdac ? window.tr("codec_auto_label") : window.tr("codec_auto_aac_sbc_label") },
                                            { code: "ldac", label: "LDAC" },
                                            { code: "aac",  label: "AAC" },
                                            { code: "sbc",  label: "SBC" }
                                        ]
                                        delegate: PillButton {
                                            required property var modelData
                                            visible: modelData.code !== "ldac" || aeCodecCol.modelSupportsLdac
                                            compact: true
                                            active: nativeLdac.preferredCodec === modelData.code
                                            text: modelData.label
                                            onClicked: nativeLdac.setPreferredCodec(modelData.code)
                                        }
                                    }
                                }

                                Rectangle {
                                    visible: aeCodecCol.showLdacOptions
                                    Layout.fillWidth: true
                                    height: 1
                                    color: window.line
                                }

                                Flow {
                                    visible: aeCodecCol.showLdacOptions
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("native_ldac_quality") + ":"
                                        color: window.txtDim
                                        font.pixelSize: 11
                                        verticalAlignment: Text.AlignVCenter
                                        height: 30
                                    }

                                    Repeater {
                                        model: [
                                            { code: "hq",  label: "HQ 990" },
                                            { code: "sq",  label: "SQ 660" },
                                            { code: "mq",  label: "MQ 330" },
                                            { code: "abr", label: "ABR" }
                                        ]
                                        delegate: PillButton {
                                            required property var modelData
                                            compact: true
                                            active: nativeLdac.qualityMode === modelData.code
                                            text: modelData.label
                                            onClicked: nativeLdac.setQualityMode(modelData.code)
                                        }
                                    }
                                }

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("native_ldac_rate") + ":"
                                        color: window.txtDim
                                        font.pixelSize: 11
                                        verticalAlignment: Text.AlignVCenter
                                        height: 30
                                    }

                                    Repeater {
                                        model: [
                                            { hz: 44100, label: "44.1k" },
                                            { hz: 48000, label: "48k" },
                                            { hz: 88200, label: "88.2k" },
                                            { hz: 96000, label: "96k" }
                                        ]
                                        delegate: PillButton {
                                            required property var modelData
                                            visible: aeCodecCol.showLdacOptions || modelData.hz <= 48000
                                            compact: true
                                            active: nativeLdac.preferredSampleRate === modelData.hz
                                            text: modelData.label
                                            onClicked: nativeLdac.setPreferredSampleRate(modelData.hz)
                                        }
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10
                                    visible: nativeLdac.audioOutputDevices.length > 0

                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("native_ldac_audio_out") + ":"
                                        color: window.txtDim
                                        font.pixelSize: 11
                                    }

                                    ComboBox {
                                        id: audioOutCombo
                                        Layout.fillWidth: true
                                        implicitHeight: 36
                                        model: nativeLdac.audioOutputDevices
                                        textRole: "name"
                                        valueRole: "id"
                                        function deviceLabel(item) {
                                            if (!item) return ""
                                            if (item.isDefaultAuto) {
                                                var base = window.tr("native_ldac_audio_default")
                                                return (item.defaultDeviceName && item.defaultDeviceName.length > 0)
                                                    ? (base + " (" + item.defaultDeviceName + ")")
                                                    : base
                                            }
                                            return item.name || ""
                                        }
                                        currentIndex: {
                                            var devs = nativeLdac.audioOutputDevices
                                            for (var i = 0; i < devs.length; ++i) {
                                                if (devs[i].id === nativeLdac.selectedAudioDeviceId) return i
                                            }
                                            return 0
                                        }
                                        onActivated: {
                                            var item = model[index]
                                            if (item && item.id !== undefined) {
                                                nativeLdac.setSelectedAudioDeviceId(item.id)
                                            }
                                        }
                                        background: Rectangle {
                                            radius: 10
                                            color: audioOutCombo.hovered ? window.surfaceHi : window.surfaceSunk
                                            border.width: 1
                                            border.color: audioOutCombo.hovered ? window.lineHi : window.line
                                            Behavior on color { ColorAnimation { duration: window.tFast } }
                                            Behavior on border.color { ColorAnimation { duration: window.tFast } }
                                        }
                                        contentItem: Text {
                                            textFormat: Text.PlainText
                                            leftPadding: 12
                                            rightPadding: 26
                                            text: audioOutCombo.deviceLabel(audioOutCombo.model[audioOutCombo.currentIndex])
                                            color: window.txt
                                            font.pixelSize: 12
                                            verticalAlignment: Text.AlignVCenter
                                            elide: Text.ElideRight
                                        }
                                        indicator: Glyph {
                                            x: audioOutCombo.width - width - 10
                                            y: audioOutCombo.height / 2 - height / 2
                                            size: 13
                                            color: window.txtFaint
                                            path: window.icons.chevron
                                            rotation: audioOutCombo.popup.visible ? 180 : 0
                                            Behavior on rotation { NumberAnimation { duration: window.tBase } }
                                        }
                                        popup: Popup {
                                            y: audioOutCombo.height + 4
                                            width: audioOutCombo.width
                                            implicitHeight: Math.min(contentItem.implicitHeight + 12, 260)
                                            padding: 6
                                            transformOrigin: Item.Top
                                            enter: Transition {
                                                ParallelAnimation {
                                                    NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
                                                    NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: 240; easing.type: Easing.OutQuint }
                                                    NumberAnimation { property: "y"; from: audioOutCombo.height - 2; to: audioOutCombo.height + 4; duration: 240; easing.type: Easing.OutQuint }
                                                }
                                            }
                                            exit: Transition {
                                                ParallelAnimation {
                                                    NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 130; easing.type: Easing.OutCubic }
                                                    NumberAnimation { property: "scale"; from: 1.0; to: 0.97; duration: 130; easing.type: Easing.OutCubic }
                                                }
                                            }
                                            background: Rectangle {
                                                radius: 12
                                                color: window.surface
                                                border.width: 1
                                                border.color: window.lineHi
                                            }
                                            contentItem: ListView {
                                                clip: true
                                                implicitHeight: contentHeight
                                                model: audioOutCombo.popup.visible ? audioOutCombo.delegateModel : null
                                                currentIndex: audioOutCombo.highlightedIndex
                                                ScrollIndicator.vertical: ScrollIndicator {}
                                            }
                                        }
                                        delegate: ItemDelegate {
                                            id: audioOutDel
                                            width: audioOutCombo.width - 12
                                            implicitHeight: 36
                                            highlighted: audioOutCombo.highlightedIndex === index
                                            hoverEnabled: true
                                            background: Rectangle {
                                                radius: 8
                                                color: (audioOutDel.highlighted || audioOutDel.hovered) ? window.surfaceHi : "transparent"
                                                Behavior on color { ColorAnimation { duration: window.tFast } }
                                            }
                                            contentItem: RowLayout {
                                                spacing: 8
                                                Text {
                                                    textFormat: Text.PlainText
                                                    Layout.fillWidth: true
                                                    text: audioOutCombo.deviceLabel(modelData)
                                                    color: (modelData.id === nativeLdac.selectedAudioDeviceId) ? window.accentSoft : window.txt
                                                    font.pixelSize: 12
                                                    font.weight: (modelData.id === nativeLdac.selectedAudioDeviceId) ? Font.DemiBold : Font.Normal
                                                    verticalAlignment: Text.AlignVCenter
                                                    elide: Text.ElideRight
                                                }
                                                Rectangle {
                                                    visible: modelData.id === nativeLdac.selectedAudioDeviceId
                                                    width: 6
                                                    height: 6
                                                    radius: 3
                                                    color: window.accentSoft
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Target Headset & Direct Stream Controls Card
                        Card {
                            visible: nativeLdac.available && nativeLdac.winUsbInstalled && nativeLdac.hciReady
                            Layout.fillWidth: true
                            Layout.preferredHeight: aeStreamCol.implicitHeight + 36

                            ColumnLayout {
                                id: aeStreamCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 20
                                spacing: 12

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10

                                    TextField {
                                        id: macInputField
                                        Layout.preferredWidth: 190
                                        implicitHeight: 36
                                        placeholderText: "AA:BB:CC:DD:EE:FF"
                                        placeholderTextColor: window.txtFaint
                                        text: audioEngineCol.manualMacInput.length > 0
                                            ? audioEngineCol.manualMacInput
                                            : (nativeLdac.targetDeviceAddress.length > 0
                                                ? nativeLdac.targetDeviceAddress
                                                : controller.deviceAddress)
                                        color: window.txt
                                        font.pixelSize: 12
                                        onTextEdited: audioEngineCol.manualMacInput = text
                                        background: Rectangle {
                                            radius: 10
                                            color: window.surfaceSunk
                                            border.width: 1
                                            border.color: macInputField.activeFocus ? window.accent : window.line
                                        }
                                    }

                                    PillButton {
                                        compact: true
                                        active: nativeLdac.streaming
                                        tint: window.success
                                        glyphPath: window.icons.headphones
                                        text: nativeLdac.streaming ? window.tr("native_ldac_stop_stream") : window.tr("native_ldac_stream")
                                        onClicked: {
                                            if (nativeLdac.streaming) {
                                                nativeLdac.stopStream()
                                                if (controller.connected && nativeLdac.useIntegratedEngine) {
                                                    controller.disconnectDevice()
                                                }
                                            } else {
                                                nativeLdac.connectAndStream(macInputField.text)
                                            }
                                        }
                                    }

                                    Text {
                                        visible: nativeLdac.streaming
                                        textFormat: Text.PlainText
                                        text: window.tr("audio_engine_pkts").arg(nativeLdac.packetsSent)
                                        color: window.success
                                        font.pixelSize: 11
                                    }
                                }

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: nativeLdac.discoveredDevices.length > 0

                                    Repeater {
                                        model: nativeLdac.discoveredDevices
                                        delegate: PillButton {
                                            required property var modelData
                                            compact: true
                                            active: nativeLdac.targetDeviceAddress === modelData.address || audioEngineCol.manualMacInput === modelData.address
                                            text: modelData.name + " (" + modelData.address + ")"
                                            onClicked: {
                                                audioEngineCol.manualMacInput = modelData.address
                                                if (!nativeLdac.streaming ||
                                                    nativeLdac.targetDeviceAddress.toUpperCase() !== modelData.address.toUpperCase()) {
                                                    nativeLdac.connectAndStream(modelData.address)
                                                } else if (!controller.connected && !controller.busy) {
                                                    controller.connectDevice(modelData.address, modelData.name)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Card {
                        visible: controller.connected
                              && !controller.hasDsee
                              && !controller.hasSpeakToChat
                              && !controller.hasAdaptiveVolume
                              && !controller.hasAutoPowerOff
                              && !controller.hasMultipoint
                              && !controller.hasConnectionPriority
                              && !controller.hasWearSensor
                        Layout.fillWidth: true
                        Layout.preferredHeight: 92

                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 48
                            textFormat: Text.PlainText
                            text: window.tr("af_none_supported")
                            color: window.txtDim
                            font.pixelSize: 13
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                        }
                    }

                    Item { Layout.preferredHeight: 1 }
                    }
                }
            }

            // ==================================================
            // 6 · DEVICE SWITCHER
            // ==================================================
            ViewPage {
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 36
                    spacing: 22

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 5
                            Eyebrow { text: window.tr("paired_eyebrow") }
                            Text {
                                textFormat: Text.PlainText
                                text: window.tr("paired_title")
                                color: window.txt
                                font.pixelSize: 28
                                font.weight: Font.DemiBold
                                font.letterSpacing: -0.6
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: window.tr("paired_subtitle")
                                color: window.txtDim
                                font.pixelSize: 13
                            }
                        }

                        RowLayout {
                            Layout.alignment: Qt.AlignBottom
                            spacing: 8

                            PillButton {
                                compact: true
                                active: sonyScanner.scanning
                                glyphPath: window.icons.bluetooth
                                text: sonyScanner.scanning ? window.tr("scanner_scanning") : window.tr("scanner_scan_now")
                                onClicked: sonyScanner.scanNow()
                            }

                            PillButton {
                                compact: true
                                glyphPath: window.icons.swap
                                text: window.tr("refresh")
                                onClicked: controller.refreshDiscoveredDevices()
                            }
                        }
                    }

                    // Active Sony Discovery & Pairing Prompt Card
                    Card {
                        visible: sonyScanner.hasPendingDevice || sonyScanner.pairingBusy || sonyScanner.pairingError.length > 0 || sonyScanner.pairingStatus.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: nearbyPairCol.implicitHeight + 28
                        active: sonyScanner.hasPendingDevice

                        ColumnLayout {
                            id: nearbyPairCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: 16
                            spacing: 8

                            RowLayout {
                                visible: !controller.connected || controller.hasFocusOnVoice
                                Layout.fillWidth: true
                                spacing: 12

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18)
                                    border.width: 1
                                    border.color: window.accent

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.bluetooth
                                        size: 18
                                        color: window.accentSoft
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2

                                    Text {
                                        textFormat: Text.PlainText
                                        text: sonyScanner.pendingDevicePaired
                                            ? window.tr("scanner_nearby_title_reconnect")
                                            : window.tr("scanner_nearby_title")
                                        color: window.accentSoft
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        text: sonyScanner.pendingDeviceName.length > 0
                                            ? sonyScanner.pendingDeviceName + " (" + sonyScanner.pendingDeviceAddress + ")"
                                            : sonyScanner.pairingStatus
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                }

                                PillButton {
                                    visible: sonyScanner.hasPendingDevice
                                    compact: true
                                    active: true
                                    tint: window.success
                                    glyphPath: window.icons.bluetooth
                                    enabled: !sonyScanner.pairingBusy
                                    text: sonyScanner.pairingBusy
                                        ? window.tr("scanner_scanning")
                                        : (sonyScanner.pendingDevicePaired ? window.tr("scanner_btn_reconnect") : window.tr("scanner_btn_pair"))
                                    onClicked: sonyScanner.pairPendingDevice()
                                }

                                PillButton {
                                    visible: sonyScanner.hasPendingDevice && !sonyScanner.pairingBusy
                                    compact: true
                                    text: window.tr("scanner_btn_dismiss")
                                    onClicked: sonyScanner.dismissPendingDevice()
                                }
                            }

                            Text {
                                visible: sonyScanner.pairingStatus.length > 0 && !sonyScanner.pairingBusy
                                textFormat: Text.PlainText
                                text: sonyScanner.pairingStatus
                                color: window.success
                                font.pixelSize: 11
                            }

                            Text {
                                visible: sonyScanner.pairingError.length > 0
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: sonyScanner.pairingError
                                color: window.danger
                                font.pixelSize: 11
                                wrapMode: Text.WordWrap
                            }
                        }
                    }

                    Card {
                        visible: controller.pairedDevices.length === 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: emptyDevsCol.implicitHeight + 48

                        ColumnLayout {
                            id: emptyDevsCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: 24
                            spacing: 12

                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 48
                                Layout.preferredHeight: 48
                                radius: 14
                                color: window.surfaceSunk
                                border.width: 1
                                border.color: window.line

                                Glyph {
                                    anchors.centerIn: parent
                                    path: window.icons.bluetooth
                                    size: 22
                                    color: window.txtDim
                                }
                            }

                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                textFormat: Text.PlainText
                                text: window.tr("no_paired_devices")
                                color: window.txt
                                font.pixelSize: 15
                                font.weight: Font.DemiBold
                            }

                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                textFormat: Text.PlainText
                                text: window.tr("no_paired_devices_desc")
                                color: window.txtDim
                                font.pixelSize: 12
                            }
                        }
                    }

                    ColumnLayout {
                        visible: controller.pairedDevices.length > 0
                        Layout.fillWidth: true
                        spacing: 11

                        Repeater {
                            model: controller.pairedDevices

                            delegate: Card {
                                id: devCard
                                required property var modelData
                                readonly property bool current: controller.connected && (
                                    ((devCard.modelData.address || "").toUpperCase() === controller.deviceAddress.toUpperCase() && controller.deviceAddress.length > 0) ||
                                    (devCard.modelData.name && devCard.modelData.name === controller.deviceName))
                                readonly property bool sysConnected: devCard.modelData.systemConnected === true

                                Layout.fillWidth: true
                                Layout.preferredHeight: 84
                                active: current
                                hovered: devHover.hovered
                                scale: (devHover.hovered && !current) ? 1.006 : 1.0
                                Behavior on scale { NumberAnimation { duration: window.tBase } }

                                HoverHandler { id: devHover }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 20
                                    anchors.rightMargin: 20
                                    spacing: 16

                                    Rectangle {
                                        Layout.preferredWidth: 48
                                        Layout.preferredHeight: 48
                                        radius: 15
                                        color: devCard.current ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18) : window.surfaceSunk
                                        border.width: 1
                                        border.color: devCard.current ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.5) : window.line

                                        Glyph {
                                            anchors.centerIn: parent
                                            path: window.icons.headphones
                                            size: 22
                                            color: devCard.current ? window.accentSoft : window.txtFaint
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        Text {
                                            textFormat: Text.PlainText
                                            text: devCard.modelData.name && devCard.modelData.name.length > 0
                                                ? devCard.modelData.name
                                                : devCard.modelData.address
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                        }
                                        RowLayout {
                                            spacing: 7
                                            Rectangle {
                                                Layout.preferredWidth: 6
                                                Layout.preferredHeight: 6
                                                radius: 3
                                                color: devCard.current ? window.success
                                                     : devCard.sysConnected ? window.ambientWarm : window.txtFaint
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                text: devCard.current ? window.tr("connected")
                                                    : devCard.sysConnected ? window.tr("available") : window.tr("paired")
                                                color: devCard.current ? window.success
                                                     : devCard.sysConnected ? window.ambientWarm : window.txtFaint
                                                font.pixelSize: 11
                                                font.weight: Font.Medium
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                text: "·  " + devCard.modelData.address
                                                color: window.txtFaint
                                                font.pixelSize: 11
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.alignment: Qt.AlignVCenter
                                        spacing: 8

                                        PillButton {
                                            // Fixed width so the action column lines
                                            // up down the list regardless of label.
                                            Layout.preferredWidth: 138
                                            implicitHeight: 40
                                            text: devCard.current ? window.tr("disconnect") : window.tr("connect")
                                            glyphPath: devCard.current ? window.icons.power : window.icons.swap
                                            tint: devCard.current ? window.danger : window.accent
                                            active: devCard.current
                                            enabled: !controller.busy
                                            opacity: enabled ? 1.0 : 0.6
                                            onClicked: {
                                                if (devCard.current) {
                                                    controller.disconnectDevice()
                                                    if (nativeLdac.streaming) {
                                                        nativeLdac.stopStream()
                                                    }
                                                } else if (nativeLdac.useIntegratedEngine && nativeLdac.hciReady) {
                                                    sonyScanner.pairDevice(devCard.modelData.address, devCard.modelData.name)
                                                } else {
                                                    controller.connectDevice(devCard.modelData.address, devCard.modelData.name)
                                                }
                                            }
                                        }

                                        PillButton {
                                            compact: true
                                            implicitHeight: 40
                                            text: window.tr("scanner_btn_unpair")
                                            glyphPath: window.icons.unpair
                                            tint: window.danger
                                            enabled: !controller.busy && !sonyScanner.pairingBusy
                                            opacity: enabled ? 1.0 : 0.6
                                            onClicked: sonyScanner.unpairDevice(devCard.modelData.address, devCard.modelData.name)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Item { Layout.fillHeight: true }
                }
            }

            // ==================================================
            // 6 · SYSTEM TRAY
            // ==================================================
            ViewPage {
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 36
                    spacing: 22

                    ColumnLayout {
                        spacing: 5
                        Eyebrow { text: window.tr("tray_eyebrow") }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("tray_title")
                            color: window.txt
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                            font.letterSpacing: -0.6
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("tray_subtitle")
                            color: window.txtDim
                            font.pixelSize: 13
                        }
                    }

                    Card {
                        visible: !trayManager.trayAvailable
                        Layout.fillWidth: true
                        Layout.preferredHeight: 52

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 10
                            Glyph { path: window.icons.info; size: 17; color: window.ambientWarm }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: window.tr("tray_unavailable")
                                color: window.ambientWarm
                                font.pixelSize: 12
                            }
                        }
                    }

                    // Tray Preferences Card
                    Card {
                        Layout.fillWidth: true
                        Layout.preferredHeight: trayPrefsCol.implicitHeight + 44

                        ColumnLayout {
                            id: trayPrefsCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 22
                            spacing: 16

                            // Row 1: Enable System Tray
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.14)
                                    border.width: 1
                                    border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.tray
                                        size: 18
                                        color: window.accentSoft
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_enable")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_enable_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                    }
                                }

                                NeoSwitch {
                                    confirmedChecked: trayManager.trayEnabled
                                    onToggled: trayManager.setTrayEnabled(checked)
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: window.line
                            }

                            // Row 2: Show Exact Battery % in Tray Icon
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16
                                opacity: trayManager.trayEnabled ? 1.0 : 0.45

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.success.r, window.success.g, window.success.b, 0.14)
                                    border.width: 1
                                    border.color: Qt.rgba(window.success.r, window.success.g, window.success.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.battery
                                        size: 18
                                        color: window.success
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_show_battery")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_show_battery_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                    }
                                }

                                NeoSwitch {
                                    enabled: trayManager.trayEnabled
                                    confirmedChecked: trayManager.trayShowBatteryPercent
                                    onToggled: trayManager.setTrayShowBatteryPercent(checked)
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: window.line
                            }

                            // Row 3: Minimize to Tray on Close
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16
                                opacity: trayManager.trayEnabled ? 1.0 : 0.45

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.ambientWarm.r, window.ambientWarm.g, window.ambientWarm.b, 0.14)
                                    border.width: 1
                                    border.color: Qt.rgba(window.ambientWarm.r, window.ambientWarm.g, window.ambientWarm.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.minimizeTray
                                        size: 18
                                        color: window.ambientWarm
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_close_to_tray")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_close_to_tray_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                    }
                                }

                                NeoSwitch {
                                    enabled: trayManager.trayEnabled
                                    confirmedChecked: trayManager.closeToTray
                                    onToggled: trayManager.setCloseToTray(checked)
                                }
                            }
                        }
                    }

                    // Live Icon Preview & Quick Actions Card
                    Card {
                        Layout.fillWidth: true
                        Layout.preferredHeight: trayPreviewCol.implicitHeight + 44

                        ColumnLayout {
                            id: trayPreviewCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 22
                            spacing: 16

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                // Live Tray Badge Preview
                                Rectangle {
                                    Layout.preferredWidth: 48
                                    Layout.preferredHeight: 48
                                    radius: 12
                                    color: window.surfaceSunk
                                    border.width: 1
                                    border.color: window.lineHi

                                    BrandTile {
                                        anchors.fill: parent
                                        visible: !trayManager.trayShowBatteryPercent
                                    }

                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.margins: 6
                                        spacing: 3
                                        visible: trayManager.trayShowBatteryPercent

                                        Text {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            textFormat: Text.PlainText
                                            text: trayManager.batteryBadgeText
                                            color: controller.connected && trayManager.effectiveBattery >= 0 ? window.txt : window.txtDim
                                            font.pixelSize: trayManager.batteryBadgeText.length >= 3 ? 13 : 16
                                            font.weight: Font.Bold
                                        }

                                        Rectangle {
                                            Layout.fillWidth: true
                                            height: 4
                                            radius: 2
                                            color: window.line

                                            Rectangle {
                                                width: controller.connected && trayManager.effectiveBattery >= 0
                                                    ? Math.max(4, parent.width * (trayManager.effectiveBattery / 100.0))
                                                    : 0
                                                height: parent.height
                                                radius: 2
                                                color: {
                                                    if (!controller.connected || trayManager.effectiveBattery < 0) return window.txtFaint
                                                    if (controller.isCharging || trayManager.effectiveBattery >= 50) return window.success
                                                    if (trayManager.effectiveBattery > 20) return window.ambientWarm
                                                    return window.danger
                                                }
                                            }
                                        }
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("tray_preview_title")
                                        color: window.txt
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: trayManager.tooltipText
                                        color: window.accentSoft
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("tray_preview_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }

                            RowLayout {
                                spacing: 11

                                PillButton {
                                    compact: true
                                    glyphPath: window.icons.tray
                                    text: window.tr("tray_btn_preview")
                                    enabled: trayManager.trayEnabled
                                    opacity: enabled ? 1.0 : 0.45
                                    onClicked: trayManager.requestShowPopup()
                                }

                                PillButton {
                                    compact: true
                                    glyphPath: window.icons.minimizeTray
                                    text: window.tr("tray_btn_minimize")
                                    enabled: trayManager.trayEnabled && trayManager.trayAvailable
                                    opacity: enabled ? 1.0 : 0.45
                                    onClicked: window.hide()
                                }
                            }
                        }
                    }

                    Item { Layout.fillHeight: true }
                }
            }

            // ==================================================
            // 7 · SETTINGS
            // ==================================================
            ViewPage {
                Flickable {
                    anchors.fill: parent
                    contentWidth: width
                    contentHeight: settingsCol.implicitHeight + 72
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    ColumnLayout {
                        id: settingsCol
                        width: parent.width - 72
                        x: 36
                        y: 36
                        spacing: 22

                    ColumnLayout {
                        spacing: 5
                        Eyebrow { text: window.tr("settings_eyebrow") }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("settings_title")
                            color: window.txt
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                            font.letterSpacing: -0.6
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: window.tr("settings_subtitle")
                            color: window.txtDim
                            font.pixelSize: 13
                        }
                    }

                    // Card 0: Appearance · Material You & WinUI Mica
                    Card {
                        Layout.fillWidth: true
                        Layout.preferredHeight: appearanceCol.implicitHeight + 44

                        ColumnLayout {
                            id: appearanceCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 22
                            spacing: 16

                            // Header with live Windows accent swatch + tonal trio preview
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 19
                                    color: systemTheme.seedColor
                                    border.width: 2
                                    border.color: window.lineHi
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("appearance_title")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("appearance_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                // Live tonal seed dots (Seed / Primary / Tertiary)
                                RowLayout {
                                    spacing: 6
                                    Rectangle {
                                        Layout.preferredWidth: 14; Layout.preferredHeight: 14; radius: 7
                                        color: systemTheme.seedColor
                                        border.width: 1; border.color: window.lineHi
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: 14; Layout.preferredHeight: 14; radius: 7
                                        color: window.accent
                                        border.width: 1; border.color: window.lineHi
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: 14; Layout.preferredHeight: 14; radius: 7
                                        color: window.tertiary
                                        border.width: 1; border.color: window.lineHi
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: window.line
                            }

                            // Theme Mode: System / Dark / Light
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("theme_mode_title")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("theme_mode_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                RowLayout {
                                    spacing: 8
                                    PillButton {
                                        compact: true
                                        text: window.tr("theme_system")
                                        active: systemTheme.themeMode === "system"
                                        onClicked: systemTheme.setThemeMode("system")
                                    }
                                    PillButton {
                                        compact: true
                                        text: window.tr("theme_dark")
                                        active: systemTheme.themeMode === "dark"
                                        onClicked: systemTheme.setThemeMode("dark")
                                    }
                                    PillButton {
                                        compact: true
                                        text: window.tr("theme_light")
                                        active: systemTheme.themeMode === "light"
                                        onClicked: systemTheme.setThemeMode("light")
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: window.line
                            }

                            // WinUI Mica Backdrop: Mica / Mica Alt / Off (Windows 11 22H2+) or Windows 10 info note
                            RowLayout {
                                visible: systemTheme.micaSupported
                                Layout.fillWidth: true
                                spacing: 16

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("mica_title")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("mica_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                RowLayout {
                                    spacing: 8
                                    PillButton {
                                        compact: true
                                        text: window.tr("mica_mode_mica")
                                        active: systemTheme.backdropMode === "mica"
                                        onClicked: systemTheme.setBackdropMode("mica")
                                    }
                                    PillButton {
                                        compact: true
                                        text: window.tr("mica_mode_alt")
                                        active: systemTheme.backdropMode === "mica_alt"
                                        onClicked: systemTheme.setBackdropMode("mica_alt")
                                    }
                                    PillButton {
                                        compact: true
                                        text: window.tr("mica_mode_off")
                                        tint: window.txtDim
                                        active: systemTheme.backdropMode === "off"
                                        onClicked: systemTheme.setBackdropMode("off")
                                    }
                                }
                            }

                            ColumnLayout {
                                visible: !systemTheme.micaSupported
                                Layout.fillWidth: true
                                spacing: 2
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("mica_win10_title")
                                    color: window.txt
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    text: window.tr("mica_win10_note")
                                    color: window.txtDim
                                    font.pixelSize: 12
                                    wrapMode: Text.WordWrap
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: window.line
                            }

                            // Accent Color Source: Windows Accent vs Physical Headphone Color
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("accent_source_title")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("accent_source_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                RowLayout {
                                    spacing: 8

                                    Rectangle {
                                        Layout.preferredWidth: 18
                                        Layout.preferredHeight: 18
                                        radius: 9
                                        color: systemTheme.seedColor
                                        border.width: 1.5
                                        border.color: window.lineHi
                                    }

                                    PillButton {
                                        compact: true
                                        text: window.tr("accent_source_windows")
                                        active: systemTheme.accentSource === "windows"
                                        onClicked: systemTheme.setAccentSource("windows")
                                    }
                                    PillButton {
                                        compact: true
                                        text: window.tr("accent_source_headphones")
                                        active: systemTheme.accentSource === "headphones"
                                        onClicked: systemTheme.setAccentSource("headphones")
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: window.line
                            }

                            // Automatic Hardware Color & Artwork Sync (no manual color selector)
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14

                                Rectangle {
                                    Layout.preferredWidth: 26
                                    Layout.preferredHeight: 26
                                    radius: 13
                                    color: artworkManager.hardwareAccentColor
                                    border.width: 1.5
                                    border.color: window.lineHi
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("artwork_color_title")
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("artwork_color_desc")
                                            + (controller.connected && controller.deviceColor !== "default"
                                                ? (" · " + controller.deviceColor.toUpperCase())
                                                : (" · " + window.tr("artwork_color_auto")))
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                PillButton {
                                    compact: true
                                    glyphPath: window.icons.swap
                                    text: window.tr("artwork_refresh_btn")
                                    enabled: !artworkManager.downloading
                                    onClicked: artworkManager.refreshCurrentArtwork()
                                }
                            }
                        }
                    }

                    // Card 1: System & Interface Preferences
                    Card {
                        Layout.fillWidth: true
                        Layout.preferredHeight: sysPrefsCol.implicitHeight + 44

                        ColumnLayout {
                            id: sysPrefsCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 22
                            spacing: 16

                            // Row 1: Init with OS
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.14)
                                    border.width: 1
                                    border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.power
                                        size: 18
                                        color: window.accentSoft
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("init_with_os")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("init_with_os_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                    }
                                }

                                NeoSwitch {
                                    confirmedChecked: controller.autostart
                                    onToggled: controller.setAutostart(checked)
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: window.line
                            }

                            // Row 2: Language Selector
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.14)
                                    border.width: 1
                                    border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.globe
                                        size: 18
                                        color: window.accentSoft
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("language")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("language_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                    }
                                }

                                ComboBox {
                                    id: langCombo
                                    implicitWidth: 168
                                    implicitHeight: 38
                                    model: controller.availableLanguages
                                    textRole: "name"
                                    valueRole: "code"

                                    currentIndex: {
                                        var langs = controller.availableLanguages
                                        for (var i = 0; i < langs.length; ++i) {
                                            if (langs[i].code === controller.currentLanguage) return i
                                        }
                                        return 0
                                    }

                                    onActivated: {
                                        var item = model[index]
                                        if (item && item.code) {
                                            controller.setLanguage(item.code)
                                        }
                                    }

                                    background: Rectangle {
                                        radius: 11
                                        color: langCombo.hovered ? window.surfaceHi : window.surfaceSunk
                                        border.width: 1
                                        border.color: langCombo.hovered ? window.lineHi : window.line
                                        Behavior on color { ColorAnimation { duration: window.tFast } }
                                    }

                                    contentItem: Text {
                                        textFormat: Text.PlainText
                                        leftPadding: 14
                                        rightPadding: 28
                                        text: langCombo.displayText
                                        color: window.txt
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                    }

                                    indicator: Glyph {
                                        x: langCombo.width - width - 12
                                        y: langCombo.height / 2 - height / 2
                                        size: 14
                                        color: window.txtFaint
                                        path: window.icons.chevron
                                        rotation: langCombo.popup.visible ? 180 : 0
                                        Behavior on rotation { NumberAnimation { duration: window.tBase } }
                                    }

                                    popup: Popup {
                                        y: langCombo.height + 4
                                        width: langCombo.width
                                        implicitHeight: Math.min(contentItem.implicitHeight + 12, 260)
                                        padding: 6
                                        transformOrigin: Item.Top
                                        enter: Transition {
                                            ParallelAnimation {
                                                NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 180; easing.type: Easing.OutCubic }
                                                NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: 240; easing.type: Easing.OutQuint }
                                                NumberAnimation { property: "y"; from: langCombo.height - 2; to: langCombo.height + 4; duration: 240; easing.type: Easing.OutQuint }
                                            }
                                        }
                                        exit: Transition {
                                            ParallelAnimation {
                                                NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 130; easing.type: Easing.OutCubic }
                                                NumberAnimation { property: "scale"; from: 1.0; to: 0.97; duration: 130; easing.type: Easing.OutCubic }
                                            }
                                        }
                                        background: Rectangle {
                                            radius: 12
                                            color: window.surface
                                            border.width: 1
                                            border.color: window.lineHi
                                        }
                                        contentItem: ListView {
                                            clip: true
                                            implicitHeight: contentHeight
                                            model: langCombo.popup.visible ? langCombo.delegateModel : null
                                            currentIndex: langCombo.highlightedIndex
                                            ScrollIndicator.vertical: ScrollIndicator {}
                                        }
                                    }

                                    delegate: ItemDelegate {
                                        id: langDel
                                        width: langCombo.width - 12
                                        implicitHeight: 36
                                        highlighted: langCombo.highlightedIndex === index
                                        hoverEnabled: true

                                        background: Rectangle {
                                            radius: 8
                                            color: langDel.highlighted ? window.surfaceHi : (langDel.hovered ? window.surfaceHi : "transparent")
                                            Behavior on color { ColorAnimation { duration: window.tFast } }
                                        }

                                        contentItem: RowLayout {
                                            spacing: 8
                                            Text {
                                                textFormat: Text.PlainText
                                                Layout.fillWidth: true
                                                text: modelData.name
                                                color: (modelData.code === controller.currentLanguage) ? window.accentSoft : window.txt
                                                font.pixelSize: 13
                                                font.weight: (modelData.code === controller.currentLanguage) ? Font.DemiBold : Font.Normal
                                                verticalAlignment: Text.AlignVCenter
                                            }
                                            Rectangle {
                                                visible: modelData.code === controller.currentLanguage
                                                width: 6
                                                height: 6
                                                radius: 3
                                                color: window.accent
                                            }
                                        }
                                    }
                                }
                            }

                            // Row 3: Active Sony Bluetooth Scanner + System Pairing Notifications
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: sonyScanner.autoScanEnabled
                                        ? Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.16)
                                        : window.surfaceSunk
                                    border.width: 1
                                    border.color: sonyScanner.autoScanEnabled ? window.accent : window.line

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.bluetooth
                                        size: 18
                                        color: sonyScanner.autoScanEnabled ? window.accentSoft : window.txtDim
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("scanner_auto_title")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("scanner_auto_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                }

                                PillButton {
                                    compact: true
                                    active: sonyScanner.scanning
                                    text: sonyScanner.scanning ? window.tr("scanner_scanning") : window.tr("scanner_scan_now")
                                    onClicked: sonyScanner.scanNow()
                                }

                                NeoSwitch {
                                    confirmedChecked: sonyScanner.autoScanEnabled
                                    onToggled: sonyScanner.setAutoScanEnabled(checked)
                                }
                            }

                            // Row 4: Diagnostic Log Export (.txt)
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 11
                                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.14)
                                    border.width: 1
                                    border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.35)

                                    Glyph {
                                        anchors.centerIn: parent
                                        path: window.icons.logFile
                                        size: 18
                                        color: window.accentSoft
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.tr("logs_title")
                                        color: window.txt
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.tr("logs_desc")
                                        color: window.txtDim
                                        font.pixelSize: 12
                                        wrapMode: Text.WordWrap
                                    }
                                    Text {
                                        visible: diagnosticLogs.lastExportStatus.length > 0
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: diagnosticLogs.lastExportStatus
                                        color: diagnosticLogs.lastExportError ? window.danger : window.success
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                    }
                                }

                                PillButton {
                                    compact: true
                                    glyphPath: window.icons.logFile
                                    text: window.tr("logs_export_btn")
                                    onClicked: diagnosticLogs.exportLogs()
                                }
                            }
                        }
                    }

                    // Split Cards: About Application & Community/Donate
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 18

                        // Left Card: About App & Version
                        Card {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 184

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 22
                                spacing: 14

                                RowLayout {
                                    spacing: 14
                                    BrandTile {
                                        Layout.preferredWidth: 42
                                        Layout.preferredHeight: 42
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Text {
                                            textFormat: Text.PlainText
                                            text: window.tr("about_app")
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: "Sony Device Center"
                                            color: window.txtDim
                                            font.pixelSize: 12
                                        }
                                    }

                                    Rectangle {
                                        Layout.preferredHeight: 28
                                        Layout.preferredWidth: verLabel.implicitWidth + 20
                                        radius: 14
                                        color: window.surfaceSunk
                                        border.width: 1
                                        border.color: window.lineHi

                                        Text {
                                            textFormat: Text.PlainText
                                            id: verLabel
                                            anchors.centerIn: parent
                                            text: "v" + controller.appVersion
                                            color: window.accentSoft
                                            font.pixelSize: 11
                                            font.weight: Font.DemiBold
                                        }
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 1
                                    color: window.line
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 16

                                    ColumnLayout {
                                        spacing: 2
                                        Eyebrow { text: window.tr("about_protocol_core") }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: "MDR V1 & V2 (C++20)"
                                            color: window.txt
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                        }
                                    }

                                    ColumnLayout {
                                        spacing: 2
                                        Eyebrow { text: window.tr("about_framework") }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: "Qt 6 Quick / QML"
                                            color: window.txt
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                        }
                                    }

                                    ColumnLayout {
                                        spacing: 2
                                        Eyebrow { text: window.tr("about_license") }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: "MIT Open Source"
                                            color: window.txt
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                        }
                                    }
                                }
                            }
                        }

                        // Right Card: GitHub & Donate
                        Card {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 184

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 22
                                spacing: 14

                                RowLayout {
                                    spacing: 14
                                    Rectangle {
                                        Layout.preferredWidth: 42
                                        Layout.preferredHeight: 42
                                        radius: 12
                                        color: Qt.rgba(window.danger.r, window.danger.g, window.danger.b, 0.16)
                                        border.width: 1
                                        border.color: Qt.rgba(window.danger.r, window.danger.g, window.danger.b, 0.45)

                                        Glyph {
                                            anchors.centerIn: parent
                                            path: window.icons.heart
                                            size: 20
                                            color: window.danger
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Text {
                                            textFormat: Text.PlainText
                                            text: window.tr("links_support")
                                            color: window.txt
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                        }
                                        Text {
                                            textFormat: Text.PlainText
                                            text: window.tr("about_github_sponsor")
                                            color: window.txtDim
                                            font.pixelSize: 12
                                        }
                                    }
                                }

                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    text: window.tr("donate_desc")
                                    color: window.txtDim
                                    font.pixelSize: 12
                                    wrapMode: Text.WordWrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }

                                RowLayout {
                                    spacing: 10

                                    PillButton {
                                        compact: true
                                        glyphPath: window.icons.github
                                        text: window.tr("btn_github")
                                        onClicked: controller.openUrl("https://github.com/marconvcm/sony-device-center")
                                    }

                                    PillButton {
                                        compact: true
                                        tint: window.danger
                                        glyphPath: window.icons.heart
                                        text: window.tr("btn_donate")
                                        onClicked: controller.openUrl("https://github.com/sponsors/marconvcm")
                                    }
                                }
                            }
                        }
                    }

                    // Independent-project notice. It lives on the page rather
                    // than inside the About card because it is a trademark
                    // statement, not a detail about the build.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.topMargin: 10
                        Layout.preferredHeight: 1
                        color: window.line
                    }

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: window.tr("disclaimer")
                        color: window.txtFaint
                        font.pixelSize: 12
                        lineHeight: 1.4
                        wrapMode: Text.WordWrap
                    }

                    Card {
                        visible: controller.connected
                              && !controller.hasDsee
                              && !controller.hasSpeakToChat
                              && !controller.hasAdaptiveVolume
                              && !controller.hasAutoPowerOff
                              && !controller.hasMultipoint
                              && !controller.hasConnectionPriority
                              && !controller.hasWearSensor
                        Layout.fillWidth: true
                        Layout.preferredHeight: 92

                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 48
                            textFormat: Text.PlainText
                            text: window.tr("af_none_supported")
                            color: window.txtDim
                            font.pixelSize: 13
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                        }
                    }

                    Item { Layout.preferredHeight: 1 }
                    }
                }
            }
        }
        }
    }

    Popup {
        id: ldacInfoDialog
        anchors.centerIn: parent
        width: Math.min(520, window.width - 72)
        padding: 26
        modal: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        Overlay.modal: Rectangle {
            color: Qt.rgba(0, 0, 0, systemTheme.darkMode ? 0.42 : 0.24)
        }

        enter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 220; easing.type: Easing.OutCubic }
                NumberAnimation { property: "scale"; from: 0.94; to: 1.0; duration: 280; easing.type: Easing.OutQuint }
            }
        }
        exit: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 150; easing.type: Easing.OutCubic }
                NumberAnimation { property: "scale"; from: 1.0; to: 0.96; duration: 150; easing.type: Easing.OutCubic }
            }
        }

        background: Rectangle {
            radius: 28
            color: systemTheme.surface
            border.width: 1.5
            border.color: window.lineHi
        }

        contentItem: ColumnLayout {
            spacing: 16

            RowLayout {
                Layout.fillWidth: true
                spacing: 14

                Rectangle {
                    Layout.preferredWidth: 48
                    Layout.preferredHeight: 48
                    radius: 16
                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18)
                    border.width: 1.5
                    border.color: window.accent

                    Glyph {
                        anchors.centerIn: parent
                        path: window.icons.ldacWave
                        size: 22
                        color: window.accentSoft
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    Eyebrow {
                        text: window.tr("ldac_info_eyebrow")
                        color: window.accentSoft
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: window.tr("ldac_info_title")
                        color: window.txt
                        font.pixelSize: 19
                        font.weight: Font.Bold
                        wrapMode: Text.WordWrap
                    }
                }

                Rectangle {
                    height: 26
                    width: ldacDlgStatusTxt.implicitWidth + 16
                    radius: 13
                    color: nativeLdac.winUsbInstalled
                        ? Qt.rgba(window.success.r, window.success.g, window.success.b, 0.18)
                        : window.surfaceSunk
                    border.width: 1
                    border.color: nativeLdac.winUsbInstalled ? window.success : window.line

                    Text {
                        id: ldacDlgStatusTxt
                        anchors.centerIn: parent
                        textFormat: Text.PlainText
                        text: nativeLdac.winUsbInstalled ? window.tr("winusb_badge_active") : window.tr("winusb_badge_windows")
                        color: nativeLdac.winUsbInstalled ? window.success : window.txtDim
                        font.pixelSize: 10
                        font.weight: Font.Bold
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: window.tr("ldac_info_intro")
                color: window.txtDim
                font.pixelSize: 12
                lineHeight: 1.35
                wrapMode: Text.WordWrap
            }

            Repeater {
                model: [
                    { glyph: window.icons.ldacWave,   title: window.tr("ldac_info_point1_title"), desc: window.tr("ldac_info_point1_desc") },
                    { glyph: window.icons.headphones, title: window.tr("ldac_info_point2_title"), desc: window.tr("ldac_info_point2_desc") },
                    { glyph: window.icons.swap,       title: window.tr("ldac_info_point3_title"), desc: window.tr("ldac_info_point3_desc") }
                ]

                delegate: Rectangle {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredHeight: infoPointRow.implicitHeight + 20
                    radius: 16
                    color: window.surfaceSunk
                    border.width: 1
                    border.color: window.line

                    RowLayout {
                        id: infoPointRow
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: 12
                        spacing: 12

                        Rectangle {
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            Layout.alignment: Qt.AlignTop
                            radius: 10
                            color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.14)
                            border.width: 1
                            border.color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.35)

                            Glyph {
                                anchors.centerIn: parent
                                path: modelData.glyph
                                size: 17
                                color: window.accentSoft
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: modelData.title
                                color: window.txt
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: modelData.desc
                                color: window.txtFaint
                                font.pixelSize: 11
                                lineHeight: 1.3
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }

            Rectangle {
                visible: nativeLdac.primaryUsbAdapterName.length > 0 || nativeLdac.winUsbDriverReadyOffline
                Layout.fillWidth: true
                Layout.preferredHeight: infoPkgRow.implicitHeight + 16
                radius: 12
                color: Qt.rgba(window.success.r, window.success.g, window.success.b, 0.08)
                border.width: 1
                border.color: Qt.rgba(window.success.r, window.success.g, window.success.b, 0.30)

                RowLayout {
                    id: infoPkgRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 10
                    spacing: 8

                    Glyph {
                        path: window.icons.info
                        size: 14
                        color: window.success
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: (nativeLdac.primaryUsbAdapterName.length > 0 ? nativeLdac.primaryUsbAdapterName + " · " : "")
                            + (nativeLdac.winUsbLocalBundlePresent
                                ? window.tr("winusb_pkg_local")
                                : (nativeLdac.winUsbDriverReadyOffline ? window.tr("winusb_pkg_inbox") : window.tr("winusb_pkg_missing")))
                        color: window.txtDim
                        font.pixelSize: 10
                        wrapMode: Text.WordWrap
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                PillButton {
                    compact: true
                    glyphPath: window.icons.ldacWave
                    text: window.tr("ldac_info_btn_engine")
                    onClicked: {
                        ldacInfoDialog.close()
                        window.navIndex = 4
                    }
                }

                Item { Layout.fillWidth: true }

                PillButton {
                    compact: true
                    prominent: true
                    tint: window.accent
                    text: window.tr("ldac_info_btn_close")
                    onClicked: ldacInfoDialog.close()
                }
            }
        }
    }

    Popup {
        id: pairPromptDialog
        anchors.centerIn: parent
        width: 440
        padding: 22
        modal: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        Overlay.modal: Rectangle {
            color: Qt.rgba(0, 0, 0, systemTheme.darkMode ? 0.42 : 0.24)
        }

        enter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 220; easing.type: Easing.OutCubic }
                NumberAnimation { property: "scale"; from: 0.94; to: 1.0; duration: 280; easing.type: Easing.OutQuint }
            }
        }
        exit: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 150; easing.type: Easing.OutCubic }
                NumberAnimation { property: "scale"; from: 1.0; to: 0.96; duration: 150; easing.type: Easing.OutCubic }
            }
        }

        Connections {
            target: sonyScanner
            function onStateChanged() {
                if (pairPromptDialog.visible && !sonyScanner.hasPendingDevice &&
                    !sonyScanner.pairingBusy && sonyScanner.pairingError.length === 0) {
                    pairPromptDialog.close()
                }
            }
        }

        background: Rectangle {
            radius: 18
            color: window.surface
            border.width: 1
            border.color: window.lineHi
        }

        contentItem: ColumnLayout {
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Rectangle {
                    Layout.preferredWidth: 42
                    Layout.preferredHeight: 42
                    radius: 12
                    color: Qt.rgba(window.accent.r, window.accent.g, window.accent.b, 0.18)
                    border.width: 1
                    border.color: window.accent

                    Glyph {
                        anchors.centerIn: parent
                        path: window.icons.bluetooth
                        size: 20
                        color: window.accentSoft
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        textFormat: Text.PlainText
                        text: sonyScanner.pendingDevicePaired
                            ? window.tr("scanner_notif_title_reconnect")
                            : window.tr("scanner_notif_title")
                        color: window.accentSoft
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: sonyScanner.pendingDeviceName
                        color: window.txt
                        font.pixelSize: 17
                        font.weight: Font.Bold
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: sonyScanner.pendingDeviceAddress
                        color: window.txtDim
                        font.pixelSize: 12
                    }
                }
            }

            Text {
                visible: sonyScanner.pairingStatus.length > 0
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: sonyScanner.pairingStatus
                color: window.accentSoft
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            Text {
                visible: sonyScanner.pairingError.length > 0
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: sonyScanner.pairingError
                color: window.danger
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Item { Layout.fillWidth: true }

                PillButton {
                    compact: true
                    enabled: !sonyScanner.pairingBusy
                    text: window.tr("scanner_btn_dismiss")
                    onClicked: {
                        sonyScanner.dismissPendingDevice()
                        pairPromptDialog.close()
                    }
                }

                PillButton {
                    compact: true
                    active: true
                    tint: window.success
                    glyphPath: window.icons.bluetooth
                    enabled: !sonyScanner.pairingBusy && sonyScanner.hasPendingDevice
                    text: sonyScanner.pairingBusy
                        ? window.tr("scanner_scanning")
                        : (sonyScanner.pendingDevicePaired ? window.tr("scanner_btn_reconnect") : window.tr("scanner_btn_pair"))
                    onClicked: sonyScanner.pairPendingDevice()
                }
            }
        }
    }

    // Crisp 1px window border for Windows 10 (where DWM lacks rounded window corners).
    Rectangle {
        anchors.fill: parent
        z: 45
        visible: systemTheme.extendedTitleBar && !systemTheme.roundedCornersSupported && window.visibility !== Window.Maximized
        color: "transparent"
        border.width: 1
        border.color: window.line
    }
}
