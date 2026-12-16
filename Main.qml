import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Shapes
import QtCore
import SysMon

Window {
    id: win

    visible: false
    width: 216
    // Высота подстраивается под список процессов: строка — 14 px плюс 2 px
    // зазора. Панель центрируется по содержимому, поэтому при увеличении
    // числа процессов окно растёт вниз, а содержимое остаётся по центру.
    readonly property int baseHeight: 194
    height: baseHeight + Math.max(0, monitor.processCount - monitor.processCountMin) * 16
    title: "SysMon"
    color: "transparent"

    // «Поверх всех» переключается из контекстного меню. Само окно создаётся
    // без этого флага: сохранённое состояние применяется уже после показа окна
    // (см. applyTopmost), потому что смену флага до первого показа
    // QQuickWindow игнорирует.
    property bool onTop: true
    flags: Qt.FramelessWindowHint | Qt.Tool

    property real panelOpacity: 0.70
    property bool ready: false
    readonly property bool topmostSupported: PopupHelper.isAlwaysOnTopSupported()

    // Segoe UI есть только в Windows; в Linux берётся системный шрифт из
    // Qt.application.font, чтобы не зависеть от запасного сопоставления шрифтов.
    readonly property string uiFont: Qt.platform.os === "windows" ? "Segoe UI"
                                                                  : Qt.application.font.family

    SystemMonitor {
        id: monitor
        updateInterval: 1000

        onCpuFrequencyCeilingChanged: cfg.confirmedClockCeiling = monitor.cpuFrequencyCeilingMhz
        onProcessCountChanged: {
            if (win.ready)
                cfg.processCount = monitor.processCount
        }
    }

    Settings {
        id: cfg
        category: "widget"
        property bool hasPosition: false
        property int winX: 0
        property int winY: 0
        property real opacity: 0.70
        // Старый clockCeiling мог сохранить одиночный всплеск; учим потолок заново.
        property real confirmedClockCeiling: 0
        // Стоит ли виджет поверх остальных окон.
        property bool onTop: true
        // Сколько процессов показывать в списке (SystemMonitor ограничивает
        // значение диапазоном 4…16).
        property int processCount: 4
    }

    Shortcut {
        sequence: "Ctrl+Q"
        onActivated: win.quit()
    }

    // -------------------------------------------------------------- помощники

    function isOnAnyScreen(px, py) {
        // Проверяем верхний левый угол: размер окна мог вырасти из-за
        // сохранённого processCount, и тогда keepOnScreen() подвинет окно
        // внутрь экрана вместо сброса позиции в угол.
        const g = ScreenHelper.availableGeometryFor(px, py, 1, 1)
        return px >= g.x - 24 && px <= g.x + g.width + 24
                && py >= g.y - 24 && py <= g.y + g.height + 24
    }

    function moveToDefault() {
        const g = ScreenHelper.primaryAvailableGeometry()
        win.x = g.x + g.width - win.width - 24
        win.y = g.y + 24
    }

    // Не даёт окну выйти за рабочую область экрана, на котором оно находится.
    // Нужно при увеличении числа процессов: окно растёт вниз и у нижнего края
    // экрана иначе уехало бы под панель задач.
    function keepOnScreen() {
        const g = ScreenHelper.availableGeometryFor(win.x, win.y, win.width, win.height)
        const maxX = Math.max(g.x, g.x + g.width - win.width)
        const maxY = Math.max(g.y, g.y + g.height - win.height)
        win.x = Math.max(g.x, Math.min(win.x, maxX))
        win.y = Math.max(g.y, Math.min(win.y, maxY))
    }

    function opacityMark(value) {
        return Math.abs(win.panelOpacity - value) < 0.005 ? "\u2022  " : "    "
    }

    // Тот же стиль маркера для простых пунктов меню вкл/выкл.
    function toggleMark(on) {
        return on ? "\u2022  " : "    "
    }

    // Применяется через PopupHelper, а не через свойство Window.flags: Win32
    // SetWindowPos в Windows, Qt::WindowStaysOnTopHint -> _NET_WM_STATE_ABOVE
    // в X11.
    // Отложено на один проход цикла событий: сразу после переключения
    // `visible` нативное окно ещё не считается видимым, и помощник бы его
    // пропустил.
    function applyTopmost() {
        topmostTimer.restart()
    }

    function formatFrequency(mhz) {
        if (!(mhz > 0))
            return ""
        return mhz >= 1000 ? (mhz / 1000).toFixed(2) + " GHz"
                           : Math.round(mhz) + " MHz"
    }

    // Возвращает координаты попапа (относительно виджета), при которых меню
    // целиком остаётся на том же экране, что и виджет.
    function menuPosition(mx, my) {
        const g = ScreenHelper.availableGeometryFor(win.x, win.y, win.width, win.height)
        const menuWidth = ctxMenu.implicitWidth
        const menuHeight = ctxMenu.implicitHeight

        let px = win.x + mx
        let py = win.y + my
        if (px + menuWidth > g.x + g.width)
            px = g.x + g.width - menuWidth - 4
        if (py + menuHeight > g.y + g.height)
            py = g.y + g.height - menuHeight - 4
        px = Math.max(g.x + 4, px)
        py = Math.max(g.y + 4, py)

        return Qt.point(px - win.x, py - win.y)
    }

    Component.onCompleted: {
        win.panelOpacity = Math.min(1.0, Math.max(0.2, cfg.opacity))
        win.onTop = cfg.onTop && win.topmostSupported

        // Восстанавливаем потолок частоты, изученный в прошлых запусках, чтобы
        // шкале не приходилось заново искать турбо-частоту после каждого старта.
        if (cfg.confirmedClockCeiling > 0)
            monitor.seedFrequencyCeiling(cfg.confirmedClockCeiling)

        // C++ сам зажимает значение в 4…16: в настройках может оказаться
        // что угодно после ручного редактирования реестра или конфига.
        monitor.processCount = cfg.processCount

        if (cfg.hasPosition && win.isOnAnyScreen(cfg.winX, cfg.winY)) {
            win.x = cfg.winX
            win.y = cfg.winY
            win.ready = true
            win.keepOnScreen()
        } else {
            win.moveToDefault()
            win.ready = true
        }

        win.visible = true
    }

    onXChanged: if (win.ready) positionSaveTimer.restart()
    onYChanged: if (win.ready) positionSaveTimer.restart()
    onClosing: {
        win.savePendingPosition()
        cfg.sync()
    }
    // При смене числа процессов меняется высота окна: у нижнего края экрана
    // окно поднимается, чтобы новые строки не ушли за рабочую область.
    onHeightChanged: if (win.ready) win.keepOnScreen()
    onPanelOpacityChanged: if (win.ready) cfg.opacity = win.panelOpacity
    onOnTopChanged: {
        if (win.ready) {
            cfg.onTop = win.onTop
            win.applyTopmost()
        }
    }
    onVisibleChanged: if (visible) win.applyTopmost()

    function savePosition() {
        cfg.winX = win.x
        cfg.winY = win.y
        cfg.hasPosition = true
        cfg.sync()
    }

    function savePendingPosition() {
        if (!positionSaveTimer.running)
            return
        positionSaveTimer.stop()
        win.savePosition()
    }

    function quit() {
        win.savePendingPosition()
        cfg.sync()
        Qt.quit()
    }

    Timer {
        id: positionSaveTimer
        interval: 200
        onTriggered: win.savePosition()
    }

    Timer {
        id: topmostTimer
        interval: 0
        repeat: false
        onTriggered: PopupHelper.setAlwaysOnTop(win, win.onTop)
    }

    // ------------------------------------------------------------------- вид

    Rectangle {
        id: panel
        anchors.fill: parent
        radius: 18
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.10)
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(0.16, 0.18, 0.24, win.panelOpacity) }
            GradientStop { position: 1.0; color: Qt.rgba(0.05, 0.06, 0.09, win.panelOpacity) }
        }

        HoverHandler {
            id: hover
        }

        MouseArea {
            id: dragArea
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor

            onPressed: (mouse) => {
                if (mouse.button === Qt.LeftButton) {
                    win.startSystemMove()
                    mouse.accepted = true
                }
            }

            onClicked: (mouse) => {
                if (mouse.button === Qt.RightButton) {
                    const pos = win.menuPosition(mouse.x, mouse.y)
                    ctxMenu.popup(pos.x, pos.y)
                }
            }
        }

        Column {
            anchors.centerIn: parent
            spacing: 7

            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8

                // Вертикальная шкала частоты ЦП. Шкала логарифмическая: на
                // линейной всё от простоя (~0,8 ГГц) до базовой частоты
                // уместилось бы в нижнюю пятую часть полосы, и интересный
                // турбо-диапазон стал бы неразличим. Потолок — самая высокая
                // частота, реально достигнутая на этой машине, поэтому полоса
                // заполняется, только когда процессор действительно разгоняется.
                Item {
                    id: clockBar

                    readonly property real floorMhz: 400
                    readonly property real ceilingMhz: Math.max(monitor.cpuFrequencyCeilingMhz,
                                                                monitor.cpuFrequencyMhz * 1.02,
                                                                1000)
                    readonly property real fraction: {
                        const mhz = monitor.cpuFrequencyMhz
                        if (!(mhz > clockBar.floorMhz))
                            return 0
                        const lo = Math.log(clockBar.floorMhz)
                        const hi = Math.log(clockBar.ceilingMhz)
                        return Math.max(0, Math.min(1, (Math.log(mhz) - lo) / (hi - lo)))
                    }

                    // Элемент шире самой полосы, чтобы подпись «GHz» под ним
                    // помещалась внутри строки, а не свисала за границу панели.
                    width: 22
                    height: 72

                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 10
                        height: parent.height
                        radius: width / 2
                        color: Qt.rgba(1, 1, 1, 0.10)
                    }

                    Rectangle {
                        id: clockFill
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 10
                        // Заметная «пилюля» даже на минимальной частоте, иначе
                        // полоса выглядит сломанной, когда ЦП простаивает.
                        height: Math.max(clockBar.fraction > 0 ? 12 : 0,
                                         clockBar.fraction * parent.height)
                        radius: width / 2
                        gradient: Gradient {
                            GradientStop { position: 0.0; color: "#5B9BFF" }
                            GradientStop { position: 1.0; color: "#A6C8FF" }
                        }
                    }

                    // Задаёт единицу измерения: без неё полоса рядом с кольцом
                    // ЦП читается как второй индикатор загрузки.
                    Text {
                        anchors.top: parent.bottom
                        anchors.topMargin: 7
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: "GHz"
                        color: "#B4BCCB"
                        font.family: win.uiFont
                        font.pixelSize: 9
                        font.letterSpacing: 0.4
                        font.weight: Font.DemiBold
                    }
                }

                Gauge {
                    value: monitor.cpuLoad
                    caption: "CPU"
                    detail: win.formatFrequency(monitor.cpuFrequencyMhz)
                }

                Gauge {
                    value: monitor.memoryLoad
                    caption: "RAM"
                    detail: monitor.memoryUsedGb.toFixed(1) + " / "
                            + Math.round(monitor.memoryTotalGb) + " GB"
                }
            }

            Column {
                spacing: 2
                // Та же ширина, что у строки «шкала + кольцо» выше, чтобы
                // строки процессов начинались под полосой, а не с отступом.
                width: 198

                Repeater {
                    model: monitor.processModel

                    Item {
                        required property string name
                        required property string cpu
                        required property string memory

                        width: parent.width
                        height: 14

                        Text {
                            id: processName
                            anchors.left: parent.left
                            anchors.right: processPercent.left
                            anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            text: name
                            elide: Text.ElideRight
                            color: "#D2DAE7"
                            font.family: win.uiFont
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }

                        // Числа в колонках фиксированной ширины: короткое
                        // значение памяти («4 KB») не должно сдвигать процент
                        // вправо, иначе строки перестают выравниваться.
                        Text {
                            id: processMemory
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: 48
                            horizontalAlignment: Text.AlignRight
                            text: memory
                            color: "#BCC8DB"
                            font.family: win.uiFont
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }

                        Text {
                            id: processPercent
                            anchors.right: processMemory.left
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            // Шире, чем «82%»: в Linux шкала в ядрах, и у
                            // многопоточного процесса может быть «1600%».
                            width: 46
                            horizontalAlignment: Text.AlignRight
                            text: cpu
                            color: "#BCC8DB"
                            font.family: win.uiFont
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }
                    }
                }
            }
        }

        Rectangle {
            id: closeButton
            width: 18
            height: 18
            radius: width / 2
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 7
            color: closeArea.containsMouse ? "#E5484D" : Qt.rgba(1, 1, 1, 0.10)
            opacity: hover.hovered ? 1.0 : 0.0

            Behavior on opacity {
                NumberAnimation { duration: 150 }
            }

            Text {
                anchors.centerIn: parent
                text: "\u00D7"
                color: "#EDEFF5"
                font.family: win.uiFont
                font.pixelSize: 13
            }

            MouseArea {
                id: closeArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: win.quit()
            }
        }
    }

    // ---------------------------------------------------------------- кольцо

    component Gauge: Item {
        id: gauge

        property real value: 0
        property string caption: ""
        property string detail: ""

        readonly property real ringSize: 72
        readonly property color levelColor: value < 0.6 ? "#4ADE80"
                                               : value < 0.85 ? "#FBBF24" : "#F87171"

        implicitWidth: 80
        implicitHeight: ringSize + 40

        Shape {
            id: ring
            width: gauge.ringSize
            height: gauge.ringSize
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            antialiasing: true

            ShapePath {
                strokeWidth: 7
                strokeColor: Qt.rgba(1, 1, 1, 0.12)
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap

                PathAngleArc {
                    centerX: ring.width / 2
                    centerY: ring.height / 2
                    radiusX: ring.width / 2 - 5
                    radiusY: ring.height / 2 - 5
                    startAngle: -90
                    sweepAngle: 359.9
                }
            }

            ShapePath {
                strokeWidth: 7
                strokeColor: gauge.levelColor
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap

                PathAngleArc {
                    centerX: ring.width / 2
                    centerY: ring.height / 2
                    radiusX: ring.width / 2 - 5
                    radiusY: ring.height / 2 - 5
                    startAngle: -90
                    sweepAngle: 359.9 * Math.max(0.0, Math.min(1.0, gauge.value))
                }
            }
        }

        Text {
            anchors.centerIn: ring
            text: Math.round(gauge.value * 100) + "%"
            color: "#F4F6FB"
            font.family: win.uiFont
            font.pixelSize: 17
            font.weight: Font.DemiBold
        }

        Text {
            anchors.top: ring.bottom
            anchors.topMargin: 7
            anchors.horizontalCenter: parent.horizontalCenter
            text: gauge.caption
            color: "#B4BCCB"
            font.family: win.uiFont
            font.pixelSize: 10
            font.letterSpacing: 1.8
            font.weight: Font.DemiBold
        }

        Text {
            anchors.top: ring.bottom
            anchors.topMargin: 24
            anchors.horizontalCenter: parent.horizontalCenter
            text: gauge.detail
            color: "#CDD5E4"
            font.family: win.uiFont
            font.pixelSize: 10
            font.weight: Font.Medium
        }
    }

    // ------------------------------------------------------- контекстное меню

    // Стиль Basic рисует подсвеченный пункт меню цветом palette.light, а текст
    // оставляет в palette.windowText, поэтому на светлой палитре получался
    // почти белый текст на белой подсветке. Здесь цвет подсветки задаётся
    // явно, а не через эту роль палитры. Меню, у которого пункты заданы как
    // дочерние элементы (а не моделью), не использует Menu.delegate — отсюда
    // компонент, который пункты создают сами.
    component MenuEntry: MenuItem {
        id: menuEntry

        background: Rectangle {
            x: 4
            y: 2
            width: menuEntry.width - 8
            height: menuEntry.height - 4
            radius: 7
            color: menuEntry.down ? "#1F4FA8"
                   : menuEntry.highlighted ? "#2F6FEB" : "transparent"
        }
    }

    // Фон выпадающего окна меню (основного и подменю). Намеренно непрозрачный:
    // полупрозрачное меню поверх полупрозрачного виджета выглядело
    // нарисованным под ним.
    component MenuSurface: Rectangle {
        implicitWidth: 204
        color: "#10141C"
        radius: 10
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.10)
    }

    Menu {
        id: ctxMenu
        popupType: Popup.Window
        font.family: win.uiFont
        font.pixelSize: 12

        // И виджет, и этот попап живут в верхнем слое, но порядок внутри слоя
        // не гарантирован: попап может оказаться под виджетом, и тогда первые
        // пункты меню скрыты за ним. Поэтому после показа попап ещё раз
        // поднимается на верх слоя (и ещё раз — после того, как клик, открывший
        // меню, будет полностью обработан).
        onOpened: {
            PopupHelper.raiseOnTop(win)
            popupRaiseTimer.restart()
        }
        onClosed: popupRaiseTimer.stop()

        palette.windowText: "#E8EBF2"
        palette.text: "#E8EBF2"
        palette.buttonText: "#E8EBF2"
        palette.highlight: "#3B82F6"
        palette.highlightedText: "#FFFFFF"

        // Стиль Basic рисует подсвеченный пункт цветом palette.light, а текст
        // оставляет в palette.windowText, поэтому на светлой палитре получался
        // почти белый текст на белой подсветке. MenuEntry задаёт цвет подсветки
        // явно, а не через эту роль палитры.
        background: MenuSurface {}

        // Объявленные ниже MenuEntry рисуются сами, а строка подменю — нет:
        // Menu это Popup, а не Item, поэтому в списке родительского меню её
        // рисует делегат. Без своего делегата пункт «Процессов в списке»
        // выбивался бы из стиля остальных строк (подсветка Basic).
        delegate: Component { MenuEntry {} }

        MenuEntry {
            text: win.opacityMark(1.0) + "Без прозрачности"
            onTriggered: win.panelOpacity = 1.0
        }
        MenuEntry {
            text: win.opacityMark(0.85) + "Лёгкая прозрачность"
            onTriggered: win.panelOpacity = 0.85
        }
        MenuEntry {
            text: win.opacityMark(0.70) + "Средняя прозрачность"
            onTriggered: win.panelOpacity = 0.70
        }
        MenuEntry {
            text: win.opacityMark(0.50) + "Сильная прозрачность"
            onTriggered: win.panelOpacity = 0.50
        }

        MenuSeparator {}

        MenuEntry {
            enabled: win.topmostSupported
            text: win.toggleMark(win.onTop) + "Поверх всех окон"
            onTriggered: win.onTop = !win.onTop
        }

        MenuSeparator {}

        // Длина списка процессов: 4…16. Пункты создаются Instantiator-ом и
        // добавляются в меню через insertItem — Repeater внутри Menu не
        // наполняет contentModel, это работает только для Items.
        Menu {
            id: processCountMenu
            title: "Процессов в списке: " + monitor.processCount

            font.family: win.uiFont
            font.pixelSize: 12
            palette.windowText: "#E8EBF2"
            palette.text: "#E8EBF2"
            palette.highlight: "#3B82F6"
            palette.highlightedText: "#FFFFFF"

            background: MenuSurface {}

            // Подменю — отдельный попап, и виджет с основным меню могут
            // оказаться выше него в верхнем слое; поднимаем так же, как
            // основное меню.
            onOpened: {
                PopupHelper.raiseOnTop(win)
                popupRaiseTimer.restart()
            }
            onClosed: popupRaiseTimer.stop()

            Instantiator {
                model: monitor.processCountMax - monitor.processCountMin + 1

                delegate: MenuEntry {
                    required property int index
                    readonly property int value: monitor.processCountMin + index

                    text: win.toggleMark(monitor.processCount === value) + value
                    onTriggered: monitor.processCount = value
                }

                onObjectAdded: (index, object) => processCountMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => processCountMenu.removeItem(object)
            }
        }

        MenuSeparator {}

        MenuEntry {
            text: "Сбросить положение"
            onTriggered: win.moveToDefault()
        }

        MenuEntry {
            text: "Выход"
            onTriggered: win.quit()
        }
    }

    Timer {
        id: popupRaiseTimer
        interval: 120
        repeat: false
        onTriggered: PopupHelper.raiseOnTop(win)
    }
}
