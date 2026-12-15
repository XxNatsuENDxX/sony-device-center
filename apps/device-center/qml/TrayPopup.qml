import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

Window {
    id: popup
    signal openMainWindow()

    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    visible: false
    width: 334
    height: card.implicitHeight + 24

    property double lastHiddenMs: 0
    property bool ambientDrawerOpen: false
    property real animProgress: 0.0
    property bool isClosing: false
    readonly property real slideOffset: (1.0 - animProgress) * 16

    function tr(key) {
        var _ = controller.currentLanguage
        return controller.t(key)
    }

    NumberAnimation {
        id: openAnim
        target: popup
        property: "animProgress"
        to: 1.0
        duration: 240
        easing.type: Easing.OutQuint
    }

    NumberAnimation {
        id: closeAnim
        target: popup
        property: "animProgress"
        to: 0.0
        duration: 155
        easing.type: Easing.OutCubic
        onFinished: {
            if (popup.isClosing) {
                popup.isClosing = false
                popup.visible = false
            }
        }
    }

    function openAnimated() {
        closeAnim.stop()
        isClosing = false
        var pt = trayManager.popupPosition(width, height)
        x = pt.x
        y = pt.y
        if (!visible) {
            animProgress = 0.0
            visible = true
        }
        raise()
        requestActivate()
        openAnim.restart()
    }

    function closeAnimated() {
        if (!visible || isClosing) {
            return
        }
        openAnim.stop()
        isClosing = true
        closeAnim.restart()
    }

    function hideImmediate() {
        openAnim.stop()
        closeAnim.stop()
        isClosing = false
        animProgress = 0.0
        hide()
    }

    function toggleAtTray() {
        if (visible && !isClosing) {
            closeAnimated()
            return
        }
        if (isClosing || (Date.now() - lastHiddenMs < 220)) {
            return
        }
        openAnimated()
    }

    onVisibleChanged: {
        if (!visible) {
            lastHiddenMs = Date.now()
            ambientDrawerOpen = false
            isClosing = false
            animProgress = 0.0
        }
    }

    onActiveChanged: {
        if (!active && visible && !isClosing) {
            closeAnimated()
        }
    }

    onHeightChanged: {
        if (visible) {
            var pt = trayManager.popupPosition(width, height)
            x = pt.x
            y = pt.y
        }
    }

    Connections {
        target: controller
        function onStateChanged() {
            if (!controller.connected) {
                popup.ambientDrawerOpen = false
            }
        }
    }

    readonly property color surface:        systemTheme.surface
    readonly property color surfaceHi:      systemTheme.surfaceHi
    readonly property color surfaceHighest: systemTheme.surfaceHighest
    readonly property color surfaceSunk:    systemTheme.surfaceSunk
    readonly property color line:        systemTheme.outlineVariant
    readonly property color lineHi:      systemTheme.outline
    readonly property color accent:      systemTheme.primary
    readonly property color primaryInk:  systemTheme.primaryInk
    readonly property color tertiary:    systemTheme.tertiary
    readonly property color ambientWarm: systemTheme.ambientWarm
    readonly property color success:     systemTheme.success
    readonly property color danger:      systemTheme.danger
    readonly property color txt:         systemTheme.surfaceInk
    readonly property color txtDim:      systemTheme.surfaceVariantInk
    readonly property color txtFaint:    systemTheme.txtFaint

    readonly property color ancTint:       systemTheme.darkMode ? "#58A6FF" : "#2563EB"
    readonly property color offTint:       systemTheme.darkMode ? "#94A3B8" : "#64748B"

    readonly property string effectiveCodec: {
        if (nativeLdac.useIntegratedEngine && nativeLdac.streaming && nativeLdac.activeCodecName.length > 0)
            return nativeLdac.activeCodecName
        return (controller.connected && controller.codec.length > 0 && controller.codec !== "Unknown")
            ? controller.codec : ""
    }

    readonly property color activeModeTint: controller.noiseControlMode === "cancelling" ? ancTint
                                          : controller.noiseControlMode === "ambient" ? ambientWarm
                                          : controller.noiseControlMode === "off" ? offTint
                                          : txtDim
    readonly property string activeModeGlyph: controller.noiseControlMode === "ambient"
        ? "M12 12a1.8 1.8 0 1 0 0 .01z M8.2 8.4a5.4 5.4 0 0 0 0 7.2 M15.8 8.4a5.4 5.4 0 0 1 0 7.2 M5 5.4a9.6 9.6 0 0 0 0 13.2 M19 5.4a9.6 9.6 0 0 1 0 13.2"
        : (controller.noiseControlMode === "off"
            ? "M12 3.5v8 M6.6 6.6a7.6 7.6 0 1 0 10.8 0"
            : "M12 3l7.5 3v6.2c0 4.6-3.2 7.6-7.5 9-4.3-1.4-7.5-4.4-7.5-9V6z M8.5 12h7 M12 8.5v7")
    readonly property string activeModeName: !controller.connected ? "—"
        : (controller.noiseControlMode === "cancelling" ? popup.tr("noise_cancelling")
        : (controller.noiseControlMode === "ambient" ? popup.tr("ambient_short")
        : (controller.noiseControlMode === "off" ? popup.tr("noise_control_off") : "—")))

    readonly property int effBattery: trayManager.effectiveBattery
    readonly property color batteryColor: {
        if (!controller.connected || effBattery < 0) return txtFaint
        if (controller.isCharging || effBattery >= 50) return success
        if (effBattery > 20) return ambientWarm
        return danger
    }

    readonly property string roundedFont: {
        var wanted = ["Nunito", "Quicksand", "Fredoka", "Rubik", "Varela Round",
                      "Arial Rounded MT Bold", "Segoe UI Variable Display", "Segoe UI"]
        var installed = Qt.fontFamilies()
        for (var i = 0; i < wanted.length; ++i)
            if (installed.indexOf(wanted[i]) !== -1)
                return wanted[i]
        return "sans-serif"
    }

    component PopupDseeBadge: Rectangle {
        id: pdb
        property bool active: true
        property string dseeType: "DSEE"
        readonly property string suffixText: {
            var s = (dseeType || "").toUpperCase().trim()
            if (s === "DSEE EXTREME") return "EXTREME"
            if (s === "DSEE HX") return "HX"
            if (s === "DSEE ULTIMATE") return "ULT"
            return ""
        }
        implicitWidth: suffixText.length > 0 ? 74 : 42
        implicitHeight: 18
        radius: 4
        color: active
            ? Qt.rgba(popup.accent.r, popup.accent.g, popup.accent.b, systemTheme.darkMode ? 0.24 : 0.16)
            : popup.surfaceSunk
        border.width: 1
        border.color: active ? popup.accent : popup.line

        Row {
            anchors.centerIn: parent
            spacing: 3
            Item {
                anchors.verticalCenter: parent.verticalCenter
                width: pdbText.implicitWidth
                height: 13
                Text {
                    id: pdbText
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: -1
                    verticalAlignment: Text.AlignVCenter
                    textFormat: Text.PlainText
                    text: "DSEE"
                    color: pdb.active ? popup.accent : popup.txtFaint
                    font.family: "Arial Black"
                    font.pixelSize: 8
                    font.weight: Font.Black
                    font.letterSpacing: 0.8
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    width: pdbText.implicitWidth
                    height: 1
                    radius: 0.5
                    color: pdb.active ? popup.accent : popup.txtFaint
                    opacity: pdb.active ? 0.9 : 0.4
                }
            }
            Text {
                visible: pdb.suffixText.length > 0
                anchors.verticalCenter: parent.verticalCenter
                verticalAlignment: Text.AlignVCenter
                textFormat: Text.PlainText
                text: pdb.suffixText
                color: pdb.active ? popup.txt : popup.txtFaint
                font.pixelSize: 7
                font.weight: Font.Bold
                font.letterSpacing: 0.3
            }
        }
    }

    component PopupGlyph: Item {
        id: pg
        property string path: ""
        property real size: 16
        property color color: popup.txtDim
        property real weight: 1.8
        implicitWidth: size
        implicitHeight: size

        Shape {
            anchors.fill: parent
            antialiasing: true
            ShapePath {
                strokeColor: pg.color
                strokeWidth: pg.weight
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                scale: Qt.size(pg.size / 24, pg.size / 24)
                PathSvg { path: pg.path }
            }
        }
    }

    component IconModeCircle: Button {
        id: imc
        property bool active: false
        property color tint: popup.accent
        property string glyphPath: ""
        property string tipText: ""

        implicitWidth: 40
        implicitHeight: 40
        Layout.preferredWidth: 40
        Layout.preferredHeight: 40
        hoverEnabled: true
        opacity: enabled ? 1.0 : 0.45
        scale: pressed ? 0.91 : (hovered ? 1.07 : 1.0)
        ToolTip.visible: hovered && tipText.length > 0
        ToolTip.delay: 320
        ToolTip.text: tipText

        Behavior on scale {
            NumberAnimation { duration: 210; easing.type: Easing.OutQuint }
        }

        background: Rectangle {
            radius: 20
            color: imc.active
                 ? Qt.rgba(imc.tint.r, imc.tint.g, imc.tint.b, systemTheme.darkMode ? 0.36 : 0.24)
                 : Qt.rgba(imc.tint.r, imc.tint.g, imc.tint.b, imc.hovered && imc.enabled
                    ? (systemTheme.darkMode ? 0.22 : 0.14)
                    : (systemTheme.darkMode ? 0.11 : 0.08))
            border.width: imc.active ? 2.4 : 1.5
            border.color: imc.active ? imc.tint
                        : Qt.rgba(imc.tint.r, imc.tint.g, imc.tint.b, imc.hovered && imc.enabled ? 0.85 : 0.48)

            Behavior on color { ColorAnimation { duration: 180; easing.type: Easing.OutCubic } }
            Behavior on border.color { ColorAnimation { duration: 180; easing.type: Easing.OutCubic } }
        }

        contentItem: Item {
            PopupGlyph {
                anchors.centerIn: parent
                path: imc.glyphPath
                size: 18
                weight: 2.0
                color: imc.active ? imc.tint : Qt.rgba(imc.tint.r, imc.tint.g, imc.tint.b, 0.92)
                Behavior on color { ColorAnimation { duration: 180; easing.type: Easing.OutCubic } }
            }
        }
    }

    component PopupUltCircle: Button {
        id: puc
        property real diameter: 42
        property string topText: ""
        property string bottomText: ""
        property color tint: popup.accent
        property bool active: false

        implicitWidth: diameter
        implicitHeight: diameter
        Layout.preferredWidth: diameter
        Layout.preferredHeight: diameter
        padding: 3
        hoverEnabled: true

        background: Rectangle {
            radius: width / 2
            color: puc.active
                 ? Qt.rgba(puc.tint.r, puc.tint.g, puc.tint.b, systemTheme.darkMode ? 0.36 : 0.24)
                 : (puc.hovered ? popup.surfaceHi : popup.surfaceHighest)
            border.width: puc.active ? 2.5 : 1.5
            border.color: puc.active ? puc.tint : (puc.hovered ? popup.accent : popup.lineHi)
        }

        contentItem: Item {
            ColumnLayout {
                anchors.centerIn: parent
                width: puc.diameter - 8
                spacing: puc.bottomText.length > 0 ? -2 : 0

                Text {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: puc.diameter - 8
                    textFormat: Text.PlainText
                    text: puc.topText.length > 0 ? puc.topText : puc.text
                    color: popup.txt
                    font.family: popup.roundedFont
                    font.pixelSize: puc.bottomText.length > 0 ? 8 : 10
                    minimumPixelSize: 7
                    fontSizeMode: puc.bottomText.length > 0 ? Text.FixedSize : Text.HorizontalFit
                    font.weight: Font.Bold
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
                Text {
                    visible: puc.bottomText.length > 0
                    Layout.alignment: Qt.AlignHCenter
                    textFormat: Text.PlainText
                    text: puc.bottomText
                    color: puc.active ? puc.tint : popup.txt
                    font.family: popup.roundedFont
                    font.pixelSize: 13
                    font.weight: Font.Bold
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }

    Rectangle {
        id: card
        x: 4
        y: 4 + popup.slideOffset
        width: parent.width - 8
        implicitHeight: rootCol.implicitHeight + 28
        radius: 24
        border.width: 1
        border.color: popup.lineHi
        color: popup.surface
        opacity: popup.animProgress
        scale: 0.94 + 0.06 * popup.animProgress
        transformOrigin: Item.Bottom
        focus: true
        Keys.onEscapePressed: popup.closeAnimated()

        ColumnLayout {
            id: rootCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 14
            spacing: 12

            // Device Header: Artwork + Name + Connection State
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Rectangle {
                    Layout.preferredWidth: 52
                    Layout.preferredHeight: 52
                    radius: 26
                    color: systemTheme.heroStageFill
                    border.width: 1.5
                    border.color: systemTheme.heroStageBorder

                    Image {
                        anchors.fill: parent
                        anchors.margins: 4
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        cache: false
                        source: artworkManager.artworkUrl.length > 0 ? artworkManager.artworkUrl : ("qrc:/" + controller.heroImagePath)
                        opacity: controller.connected ? 1.0 : 0.88
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3

                    Text {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: controller.deviceName.length > 0 ? controller.deviceName : popup.tr("tray_no_device")
                        color: popup.txt
                        font.family: popup.roundedFont
                        font.pixelSize: 14
                        font.weight: Font.Bold
                        elide: Text.ElideRight
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        Row {
                            spacing: 6
                            height: 18
                            Rectangle {
                                width: 7
                                height: 7
                                radius: 3.5
                                anchors.verticalCenter: parent.verticalCenter
                                color: controller.connected ? popup.success : popup.danger
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                textFormat: Text.PlainText
                                text: controller.connected ? popup.tr("connected") : popup.tr("disconnected")
                                color: controller.connected ? popup.txtDim : popup.txtFaint
                                font.pixelSize: 11
                            }
                        }
                        Rectangle {
                            visible: popup.effectiveCodec.length > 0
                            implicitWidth: codecBadgeText.implicitWidth + 10
                            implicitHeight: 18
                            radius: 4
                            color: popup.effectiveCodec === "LDAC" ? Qt.rgba(popup.success.r, popup.success.g, popup.success.b, 0.16) : popup.surfaceSunk
                            border.width: 1
                            border.color: popup.effectiveCodec === "LDAC" ? popup.success : popup.line

                            Text {
                                id: codecBadgeText
                                anchors.centerIn: parent
                                textFormat: Text.PlainText
                                text: popup.effectiveCodec
                                color: popup.effectiveCodec === "LDAC" ? popup.success : popup.txtDim
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                            }
                        }
                        PopupDseeBadge {
                            visible: controller.connected && controller.hasDsee && controller.dseeActive
                            active: true
                            dseeType: controller.dseeType
                        }
                        Rectangle {
                            visible: controller.connected && controller.hasWearSensor && controller.wearingState.length > 0 && controller.wearingState !== "unknown"
                            implicitWidth: wearBadgeText.implicitWidth + 10
                            implicitHeight: 18
                            radius: 4
                            color: controller.wearingState === "worn" ? Qt.rgba(popup.success.r, popup.success.g, popup.success.b, 0.16) : popup.surfaceSunk
                            border.width: 1
                            border.color: controller.wearingState === "worn" ? popup.success : popup.line

                            Text {
                                id: wearBadgeText
                                anchors.centerIn: parent
                                textFormat: Text.PlainText
                                text: controller.wearingState === "worn" ? popup.tr("wear_state_worn")
                                    : controller.wearingState === "left_off" ? popup.tr("wear_state_left_off")
                                    : controller.wearingState === "right_off" ? popup.tr("wear_state_right_off")
                                    : popup.tr("wear_state_off")
                                color: controller.wearingState === "worn" ? popup.success : popup.txtDim
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                            }
                        }
                    }
                }
            }

            // Exact Battery Card
            Rectangle {
                visible: !controller.connected || controller.hasBattery || popup.effBattery >= 0 || controller.isTwsBattery
                Layout.fillWidth: true
                implicitHeight: battCol.implicitHeight + 20
                radius: 18
                color: popup.surfaceSunk
                border.width: 1
                border.color: popup.line

                ColumnLayout {
                    id: battCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true

                        Text {
                            textFormat: Text.PlainText
                            text: popup.tr("battery")
                            color: popup.txtDim
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }

                        Item { Layout.fillWidth: true }

                        RowLayout {
                            visible: controller.connected && controller.isCharging
                            spacing: 4
                            PopupGlyph {
                                path: "M13.2 2.5L4.8 13.4h6.3l-1.3 8.1 8.4-10.9h-6.3z"
                                size: 12
                                color: popup.success
                                weight: 2.0
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: popup.tr("charging")
                                color: popup.success
                                font.pixelSize: 11
                                font.weight: Font.Medium
                            }
                        }

                        Text {
                            textFormat: Text.PlainText
                            text: (controller.connected && popup.effBattery >= 0) ? (popup.effBattery + "%") : "--"
                            color: popup.txt
                            font.pixelSize: 18
                            font.weight: Font.Bold
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 6
                        radius: 3
                        color: popup.line

                        Rectangle {
                            width: (controller.connected && popup.effBattery >= 0)
                                ? Math.max(6, parent.width * (popup.effBattery / 100.0))
                                : 0
                            height: parent.height
                            radius: 3
                            color: popup.batteryColor
                            Behavior on width { NumberAnimation { duration: 420; easing.type: Easing.OutQuint } }
                            Behavior on color { ColorAnimation { duration: 220; easing.type: Easing.OutCubic } }
                        }
                    }

                    RowLayout {
                        visible: controller.isTwsBattery
                        Layout.fillWidth: true
                        spacing: 8

                        Rectangle {
                            visible: controller.batteryLeft >= 0
                            Layout.fillWidth: true
                            implicitHeight: 24
                            radius: 12
                            color: popup.surface
                            border.width: 1
                            border.color: popup.line

                            Text {
                                anchors.centerIn: parent
                                textFormat: Text.PlainText
                                text: popup.tr("batt_left_short") + " " + controller.batteryLeft + "%"
                                color: popup.txt
                                font.pixelSize: 11
                                font.weight: Font.Bold
                            }
                        }

                        Rectangle {
                            visible: controller.batteryRight >= 0
                            Layout.fillWidth: true
                            implicitHeight: 24
                            radius: 12
                            color: popup.surface
                            border.width: 1
                            border.color: popup.line

                            Text {
                                anchors.centerIn: parent
                                textFormat: Text.PlainText
                                text: popup.tr("batt_right_short") + " " + controller.batteryRight + "%"
                                color: popup.txt
                                font.pixelSize: 11
                                font.weight: Font.Bold
                            }
                        }

                        Rectangle {
                            visible: controller.effectiveBatteryCase >= 0
                            Layout.fillWidth: true
                            implicitHeight: 24
                            radius: 12
                            color: popup.surface
                            opacity: controller.caseBatteryLive ? 1.0 : 0.78
                            border.width: 1
                            border.color: controller.caseBatteryLive ? popup.lineHi : popup.line

                            Text {
                                anchors.centerIn: parent
                                width: parent.width - 10
                                textFormat: Text.PlainText
                                text: popup.tr("batt_case_short") + " " + controller.effectiveBatteryCase + "%"
                                    + (!controller.caseBatteryLive ? (" · " + popup.tr("tws_case_last_short")) : "")
                                color: controller.caseBatteryLive ? popup.txt : popup.txtDim
                                font.pixelSize: 10
                                font.weight: Font.Bold
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }

            // Simplified Noise Mode Card: left mode badge + color-coded icon-only buttons
            ColumnLayout {
                visible: !controller.connected || controller.hasAnc || controller.hasAmbient
                Layout.fillWidth: true
                spacing: 6

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 58
                    radius: 18
                    color: popup.surfaceSunk
                    border.width: 1
                    border.color: controller.connected && controller.noiseControlMode !== "unknown"
                        ? Qt.rgba(popup.activeModeTint.r, popup.activeModeTint.g, popup.activeModeTint.b, 0.45)
                        : popup.line

                    Behavior on border.color { ColorAnimation { duration: 200; easing.type: Easing.OutCubic } }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 8

                        Rectangle {
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 36
                            radius: 18
                            color: Qt.rgba(popup.activeModeTint.r, popup.activeModeTint.g, popup.activeModeTint.b,
                                           controller.connected ? (systemTheme.darkMode ? 0.24 : 0.14) : 0.08)
                            border.width: 1
                            border.color: Qt.rgba(popup.activeModeTint.r, popup.activeModeTint.g, popup.activeModeTint.b,
                                                  controller.connected ? 0.65 : 0.25)

                            PopupGlyph {
                                anchors.centerIn: parent
                                path: popup.activeModeGlyph
                                size: 17
                                weight: 2.0
                                color: popup.activeModeTint
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            Text {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: popup.tr("nc_mode_label")
                                color: popup.txt
                                font.family: popup.roundedFont
                                font.pixelSize: 12
                                font.weight: Font.Bold
                                elide: Text.ElideRight
                            }

                            Text {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: popup.activeModeName
                                color: popup.activeModeTint
                                font.family: popup.roundedFont
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                        }

                        IconModeCircle {
                            visible: !controller.connected || controller.hasAnc
                            tipText: popup.tr("noise_cancelling")
                            glyphPath: "M12 3l7.5 3v6.2c0 4.6-3.2 7.6-7.5 9-4.3-1.4-7.5-4.4-7.5-9V6z M8.5 12h7 M12 8.5v7"
                            tint: popup.ancTint
                            active: controller.connected && controller.noiseControlMode === "cancelling"
                            enabled: controller.connected && !controller.busy
                            onClicked: controller.setAnc(true)
                        }

                        IconModeCircle {
                            visible: !controller.connected || controller.hasAmbient
                            tipText: popup.tr("ambient_sound")
                            glyphPath: "M12 12a1.8 1.8 0 1 0 0 .01z M8.2 8.4a5.4 5.4 0 0 0 0 7.2 M15.8 8.4a5.4 5.4 0 0 1 0 7.2 M5 5.4a9.6 9.6 0 0 0 0 13.2 M19 5.4a9.6 9.6 0 0 1 0 13.2"
                            tint: popup.ambientWarm
                            active: controller.connected && controller.noiseControlMode === "ambient"
                            enabled: controller.connected && !controller.busy
                            onClicked: controller.setAmbient(controller.effectiveAmbientLevel, controller.focusOnVoice)

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.RightButton
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    if (controller.connected) {
                                        popup.ambientDrawerOpen = !popup.ambientDrawerOpen
                                    }
                                }
                            }
                        }

                        IconModeCircle {
                            tipText: popup.tr("noise_control_off")
                            glyphPath: "M12 3.5v8 M6.6 6.6a7.6 7.6 0 1 0 10.8 0"
                            tint: popup.offTint
                            active: controller.connected && controller.noiseControlMode === "off"
                            enabled: controller.connected && !controller.busy
                            onClicked: controller.setNoiseControlOff()
                        }
                    }
                }

                Text {
                    visible: controller.connected && controller.hasAmbient
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    text: popup.tr("tray_ambient_hint")
                    color: popup.txtFaint
                    font.pixelSize: 10
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
            }

            // Inline Ambient Sound Controls (toggled on right-click of Ambient Sound)
            Rectangle {
                visible: popup.ambientDrawerOpen && controller.connected && controller.hasAmbient
                Layout.fillWidth: true
                implicitHeight: ambientDrawerCol.implicitHeight + 20
                radius: 12
                color: popup.surfaceSunk
                border.width: 1
                border.color: Qt.rgba(popup.ambientWarm.r, popup.ambientWarm.g, popup.ambientWarm.b, 0.45)

                ColumnLayout {
                    id: ambientDrawerCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            textFormat: Text.PlainText
                            text: popup.tr("ambient_level")
                            color: popup.txtDim
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            textFormat: Text.PlainText
                            text: Math.round(ambientSlider.value) + " / 20"
                            color: popup.ambientWarm
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }

                    Slider {
                        id: ambientSlider
                        Layout.fillWidth: true
                        implicitHeight: 24
                        from: 1
                        to: 20
                        stepSize: 1
                        snapMode: Slider.SnapAlways
                        hoverEnabled: true
                        enabled: controller.connected && !controller.busy
                        value: controller.effectiveAmbientLevel

                        onPressedChanged: {
                            if (!pressed) {
                                controller.setAmbient(Math.round(value), controller.focusOnVoice)
                            }
                        }

                        Connections {
                            target: controller
                            function onStateChanged() {
                                if (!ambientSlider.pressed) {
                                    ambientSlider.value = controller.effectiveAmbientLevel
                                }
                            }
                        }

                        background: Rectangle {
                            x: ambientSlider.leftPadding
                            y: ambientSlider.topPadding + ambientSlider.availableHeight / 2 - height / 2
                            width: ambientSlider.availableWidth
                            height: 10
                            radius: 5
                            color: popup.line

                            Rectangle {
                                width: Math.max(height, ambientSlider.visualPosition * parent.width)
                                height: parent.height
                                radius: 5
                                color: popup.ambientWarm
                            }
                        }

                        handle: Rectangle {
                            x: ambientSlider.leftPadding + ambientSlider.visualPosition * (ambientSlider.availableWidth - width)
                            y: ambientSlider.topPadding + ambientSlider.availableHeight / 2 - height / 2
                            width: 8
                            height: 22
                            radius: 4
                            color: popup.ambientWarm
                            border.width: 2
                            border.color: popup.primaryInk
                        }
                    }

                    RowLayout {
                        visible: controller.hasFocusOnVoice
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: popup.tr("focus_on_voice")
                            color: popup.txt
                            font.pixelSize: 12
                            font.weight: Font.Medium
                        }

                        Switch {
                            id: voiceToggle
                            implicitWidth: 44
                            implicitHeight: 24
                            hoverEnabled: true
                            enabled: controller.connected && !controller.busy
                            checked: controller.focusOnVoice
                            onToggled: controller.setAmbient(Math.round(ambientSlider.value), checked)

                            Connections {
                                target: controller
                                function onStateChanged() {
                                    voiceToggle.checked = Qt.binding(function() { return controller.focusOnVoice })
                                }
                            }

                            indicator: Rectangle {
                                implicitWidth: 46
                                implicitHeight: 28
                                radius: 14
                                color: voiceToggle.checked ? popup.ambientWarm : popup.surfaceHi
                                border.width: 2
                                border.color: voiceToggle.checked ? popup.ambientWarm : popup.lineHi

                                Rectangle {
                                    width: voiceToggle.checked ? 20 : 14
                                    height: voiceToggle.checked ? 20 : 14
                                    radius: width / 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: voiceToggle.checked ? parent.width - width - 4 : 5
                                    color: voiceToggle.checked ? popup.primaryInk : popup.txtDim
                                }
                            }
                            contentItem: Item {}
                        }
                    }
                }
            }

            // Circular ULT Quick Control in Tray Popup (when ULT WEAR is connected)
            Rectangle {
                visible: controller.connected && controller.hasUltMode
                Layout.fillWidth: true
                implicitHeight: 58
                radius: 18
                color: popup.surfaceSunk
                border.width: 1
                border.color: controller.ultMode !== "off"
                    ? Qt.rgba(popup.tertiary.r, popup.tertiary.g, popup.tertiary.b, 0.55)
                    : popup.line

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 10

                    Rectangle {
                        Layout.preferredWidth: 38
                        Layout.preferredHeight: 38
                        radius: 19
                        color: popup.surface
                        border.width: 1
                        border.color: controller.ultMode !== "off" ? popup.tertiary : popup.line
                        clip: true

                        Image {
                            anchors.fill: parent
                            source: "qrc:/resources/brand/ult-logo.svg"
                            sourceSize.width: 76
                            sourceSize.height: 76
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                        }
                    }

                    Item { Layout.fillWidth: true }

                    PopupUltCircle {
                        diameter: 40
                        text: popup.tr("ult_off")
                        tint: popup.txtDim
                        active: controller.ultMode === "off"
                        enabled: !controller.busy
                        onClicked: controller.setUltMode("off")
                    }

                    PopupUltCircle {
                        diameter: 40
                        topText: "ULT"
                        bottomText: "1"
                        tint: popup.accent
                        active: controller.ultMode === "ult1"
                        enabled: !controller.busy
                        onClicked: controller.setUltMode("ult1")
                    }

                    PopupUltCircle {
                        diameter: 40
                        topText: "ULT"
                        bottomText: "2"
                        tint: popup.tertiary
                        active: controller.ultMode === "ult2"
                        enabled: !controller.busy
                        onClicked: controller.setUltMode("ult2")
                    }
                }
            }

            // EXTRA BASS Quick Control in Tray Popup (when compatible XB headphone is connected)
            Rectangle {
                visible: controller.connected && controller.hasExtraBass && !controller.hasUltMode
                Layout.fillWidth: true
                implicitHeight: 58
                radius: 18
                color: popup.surfaceSunk
                border.width: 1
                border.color: controller.extraBass
                    ? Qt.rgba(popup.tertiary.r, popup.tertiary.g, popup.tertiary.b, 0.55)
                    : popup.line

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 8

                    Rectangle {
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                        radius: 18
                        color: controller.extraBass
                            ? Qt.rgba(popup.tertiary.r, popup.tertiary.g, popup.tertiary.b, systemTheme.darkMode ? 0.28 : 0.18)
                            : popup.surface
                        border.width: 1.5
                        border.color: controller.extraBass ? popup.tertiary : popup.line

                        Text {
                            anchors.centerIn: parent
                            textFormat: Text.PlainText
                            text: "XB"
                            color: controller.extraBass ? popup.tertiary : popup.txtDim
                            font.family: popup.roundedFont
                            font.pixelSize: 12
                            font.weight: Font.Black
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1

                        Text {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: popup.tr("extra_bass_title")
                            color: popup.txt
                            font.family: popup.roundedFont
                            font.pixelSize: 12
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: controller.extraBass
                                ? (popup.tr("extra_bass_on") + " · " + (controller.extraBassLevel > 0 ? "+" : "") + controller.extraBassLevel)
                                : popup.tr("extra_bass_off")
                            color: controller.extraBass ? popup.tertiary : popup.txtFaint
                            font.family: popup.roundedFont
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                    }

                    PopupUltCircle {
                        diameter: 32
                        text: "−"
                        tint: popup.tertiary
                        active: false
                        enabled: !controller.busy && controller.extraBassLevel > -10
                        onClicked: controller.setExtraBassLevel(Math.max(-10, controller.extraBassLevel - 1))
                    }

                    PopupUltCircle {
                        diameter: 36
                        text: controller.extraBass ? popup.tr("extra_bass_on") : popup.tr("extra_bass_off")
                        tint: popup.tertiary
                        active: controller.extraBass
                        enabled: !controller.busy
                        onClicked: controller.setExtraBass(!controller.extraBass)
                    }

                    PopupUltCircle {
                        diameter: 32
                        text: "+"
                        tint: popup.tertiary
                        active: false
                        enabled: !controller.busy && controller.extraBassLevel < 10
                        onClicked: controller.setExtraBassLevel(Math.min(10, controller.extraBassLevel + 1))
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: popup.line
            }

            // Footer Actions
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Button {
                    id: openBtn
                    Layout.fillWidth: true
                    implicitHeight: 36
                    hoverEnabled: true
                    onClicked: {
                        popup.closeAnimated()
                        popup.openMainWindow()
                    }
                    background: Rectangle {
                        radius: 18
                        color: openBtn.hovered ? popup.surfaceHi : popup.surfaceSunk
                        border.width: 1
                        border.color: openBtn.hovered ? popup.lineHi : popup.line
                    }
                    contentItem: Text {
                        textFormat: Text.PlainText
                        text: popup.tr("tray_open_app")
                        color: popup.txt
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Button {
                    id: quitBtn
                    implicitWidth: 84
                    implicitHeight: 36
                    hoverEnabled: true
                    onClicked: {
                        popup.hideImmediate()
                        trayManager.quitApp()
                    }
                    background: Rectangle {
                        radius: 18
                        color: quitBtn.hovered ? Qt.rgba(popup.danger.r, popup.danger.g, popup.danger.b, 0.16) : popup.surfaceSunk
                        border.width: 1
                        border.color: quitBtn.hovered ? Qt.rgba(popup.danger.r, popup.danger.g, popup.danger.b, 0.55) : popup.line
                    }
                    contentItem: Text {
                        textFormat: Text.PlainText
                        text: popup.tr("tray_quit")
                        color: quitBtn.hovered ? popup.danger : popup.txtDim
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
