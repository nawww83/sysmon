#include "PopupHelper.h"

#include <QGuiApplication>
#include <QWindow>

#include <algorithm>

#ifdef Q_OS_WIN
#  include <windows.h>
#else
#  include <QDebug>
#endif

namespace {

QWindow *windowFromObject(QObject *object)
{
    return qobject_cast<QWindow *>(object);
}

// Возвращает глубину попапа в цепочке виджета: 1 для основного меню, 2 для
// подменю и т. д.; 0, если окно не принадлежит виджету. Более глубокие попапы
// поднимаются последними, чтобы подменю всегда оставалось выше родителя.
int widgetPopupDepth(const QWindow *window, const QWindow *target)
{
    if (!window || !target || window == target || window->type() != Qt::Popup)
        return 0;

    int depth = 1;
    for (const QWindow *parent = window->transientParent(); parent;
         parent = parent->transientParent()) {
        if (parent == target)
            return depth;
        if (parent->type() != Qt::Popup)
            break;
        ++depth;
    }
    return 0;
}

#ifdef Q_OS_WIN
bool isTopmost(const QWindow *window)
{
    return (GetWindowLongPtr(reinterpret_cast<HWND>(window->winId()), GWL_EXSTYLE)
            & WS_EX_TOPMOST) != 0;
}

void setTopmost(QWindow *window, bool on)
{
    if (!window->handle())
        return;

    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (on) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else if ((GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) {
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void raiseWindow(QWindow *window, bool topmost)
{
    if (!window->handle())
        return;

    setTopmost(window, topmost);
    if (topmost)
        return;

    // HWND_NOTOPMOST only removes WS_EX_TOPMOST and is a no-op for a normal
    // window, so explicitly lift the popup to the top of the normal layer.
    SetWindowPos(reinterpret_cast<HWND>(window->winId()), HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
#endif

} // namespace

void PopupHelper::raiseOnTop(QObject *windowObject) const
{
    QWindow *target = windowFromObject(windowObject);
    if (!target)
        return;

#ifdef Q_OS_WIN
    const bool topmost = isTopmost(target);
#endif

    struct OwnedPopup {
        QWindow *window = nullptr;
        int depth = 0;
    };
    QList<OwnedPopup> popups;
    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        if (!window->isVisible())
            continue;
        const int depth = widgetPopupDepth(window, target);
        if (depth > 0)
            popups.append({window, depth});
    }
    std::stable_sort(popups.begin(), popups.end(), [](const OwnedPopup &lhs, const OwnedPopup &rhs) {
        return lhs.depth < rhs.depth;
    });

    for (const OwnedPopup &popup : popups) {
        QWindow *window = popup.window;
#ifdef Q_OS_WIN
        // Переносит попап в слой виджета и поднимает его выше виджета.
        raiseWindow(window, topmost);
#else
        // В X11 окно Qt::Popup создаётся с override-redirect, то есть и так
        // лежит выше всех управляемых окон и виджета в частности. Явный raise
        // держит попап выше соседних попапов (например, подменю, которое ещё
        // закрывается) и на других платформах ничего не ломает.
        window->raise();
#endif
    }
}

bool PopupHelper::isAlwaysOnTopSupported() const
{
#ifdef Q_OS_WIN
    return true;
#else
    if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland")))
        return true;

    // В протоколе Wayland нет состояния «поверх всех»: порядок окон
    // определяет только композитор.
    static bool warned = false;
    if (!warned) {
        warned = true;
        qWarning("SysMon: режим «поверх всех окон» не поддерживается в Wayland");
    }
    return false;
#endif
}

void PopupHelper::setAlwaysOnTop(QObject *windowObject, bool on) const
{
    QWindow *target = windowFromObject(windowObject);
    if (!target || !isAlwaysOnTopSupported())
        return;

#ifdef Q_OS_WIN
    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        const bool isTarget = (window == target);
        if (!isTarget && widgetPopupDepth(window, target) == 0)
            continue;

        if (isTarget) {
            if (window->isVisible())
                setTopmost(window, on);
            continue;
        }

        // Скрытый QQuickPopupWindow переиспользуется при следующем открытии
        // меню, поэтому снимать WS_EX_TOPMOST нужно и с него.
        if (!on || window->isVisible())
            setTopmost(window, on);
    }
#else
    const Qt::WindowFlags flags =
            on ? (target->flags() | Qt::WindowStaysOnTopHint)
               : (target->flags() & ~Qt::WindowStaysOnTopHint);
    if (flags == target->flags() || !target->isVisible())
        return;

    // В X11 QXcbWindow превращает смену флага в клиентское сообщение
    // _NET_WM_STATE, и оконный менеджер переносит уже отображённое окно
    // между обычным слоем и слоем _NET_WM_STATE_ABOVE на месте. Цикл
    // hide()/show() не нужен: он дал бы мигание и отобрал фокус. Смена
    // флага из QML, пока окно скрыто, здесь тоже не работает — поэтому
    // в Main.qml вызов отложен на проход цикла событий.
    target->setFlags(flags);
#endif
}
